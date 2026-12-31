#define PNT_VK_LOADER_IMPLEMENTATION
#include "vk_loader.hpp"

#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/dlext.h>
#endif

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace pnt_vk_loader {

namespace fn {
PFN_vkGetInstanceProcAddr p_vkGetInstanceProcAddr = nullptr;
#define PNT_VK_DEF(name) PFN_##name p_##name = nullptr;
PNT_VK_GLOBAL_FUNCS(PNT_VK_DEF)
PNT_VK_INSTANCE_FUNCS(PNT_VK_DEF)
PNT_VK_DEVICE_FUNCS(PNT_VK_DEF)
#undef PNT_VK_DEF
}  // namespace fn

namespace {

// Public AOSP hardware/hardware.h + hardware/hwvulkan.h ABI (64-bit).
constexpr uint32_t kHwModuleTag = 0x48574D54u;  // 'HWMT'
constexpr uint32_t kHwDeviceTag = 0x48574454u;  // 'HWDT'

struct HwModule;
struct HwDevice;

struct HwModuleMethods {
    int (*open)(const HwModule* module, const char* id, HwDevice** device);
};

struct HwModule {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char* id;
    const char* name;
    const char* author;
    HwModuleMethods* methods;
    void* dso;
    uint64_t reserved[32 - 7];
};

struct HwDevice {
    uint32_t tag;
    uint32_t version;
    HwModule* module;
    uint64_t reserved[12];
    int (*close)(HwDevice* device);
};

struct HwVulkanDevice {
    HwDevice common;
    PFN_vkEnumerateInstanceExtensionProperties EnumerateInstanceExtensionProperties;
    PFN_vkCreateInstance CreateInstance;
    PFN_vkGetInstanceProcAddr GetInstanceProcAddr;
};

using PFN_vk_icdNegotiateLoaderICDInterfaceVersion = VkResult(VKAPI_PTR*)(uint32_t* pSupportedVersion);

std::mutex g_mu;
bool g_initialized = false;
bool g_verbose = false;
bool g_is_custom = false;
void* g_handle = nullptr;
HwVulkanDevice* g_hal_dev = nullptr;
VkInstance g_last_instance = VK_NULL_HANDLE;
std::string g_driver_path;
std::string g_driver_source = "none";
std::string g_driver_abi = "none";
std::string g_last_error;

void log_msg(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void log_msg(const char* fmt, ...) {
    char buf[768];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (n > static_cast<int>(sizeof(buf) - 2)) n = static_cast<int>(sizeof(buf) - 2);
    buf[n++] = '\n';
    (void)!write(2, buf, static_cast<size_t>(n));
}

bool is_regular_file(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool is_directory(const std::string& p) {
    struct stat st{};
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string dirname_of(const std::string& p) {
    const size_t slash = p.rfind('/');
    if (slash == std::string::npos) return ".";
    if (slash == 0) return "/";
    return p.substr(0, slash);
}

std::string basename_of(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ends_with(const std::string& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool is_system_override(const char* v) {
    if (!v || !*v) return false;
    const std::string lo = to_lower(v);
    return lo == "system" || lo == "stock" || lo == "default" || lo == "0" || lo == "off" || lo == "none";
}

bool is_strict_mode() {
    const char* s = std::getenv("POCKETNT_VULKAN_STRICT");
    return s && *s && std::strcmp(s, "0") != 0;
}

bool allow_sdcard_discovery() {
    const char* s = std::getenv("POCKETNT_VULKAN_ALLOW_SDCARD");
    return s && *s && std::strcmp(s, "0") != 0;
}

bool is_noexec_path(const std::string& p) {
    return p.rfind("/sdcard/", 0) == 0 || p.rfind("/storage/", 0) == 0 || p.rfind("/mnt/sdcard/", 0) == 0 ||
           p == "/sdcard" || p == "/storage/emulated/0";
}

std::string exe_dir() {
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return {};
    buf[n] = '\0';
    return dirname_of(buf);
}

bool mkdir_p(const std::string& dir) {
    if (dir.empty()) return false;
    if (is_directory(dir)) return true;
    size_t pos = 1;
    while ((pos = dir.find('/', pos)) != std::string::npos) {
        const std::string sub = dir.substr(0, pos);
        if (!sub.empty() && !is_directory(sub)) (void)mkdir(sub.c_str(), 0755);
        ++pos;
    }
    return mkdir(dir.c_str(), 0755) == 0 || errno == EEXIST;
}

std::string find_private_driver_dir(bool create) {
    std::vector<std::string> candidates;
    if (const char* d = std::getenv("POCKETNT_DATA_DIR"); d && *d) {
        candidates.push_back(std::string(d) + "/driver");
    }
    if (const char* c = std::getenv("POCKETNT_GPU_CACHE"); c && *c) {
        const std::string parent = dirname_of(c);
        if (!parent.empty() && parent != "." && parent != "/") {
            candidates.push_back(parent + "/driver");
        }
    }
    candidates.push_back("/data/data/com.pocketnt.app/files/driver");
    candidates.push_back("/data/user/0/com.pocketnt.app/files/driver");
    if (const char* t = std::getenv("TMPDIR"); t && *t) {
        candidates.push_back(std::string(t) + "/pnt_driver");
    }
    for (const auto& dir : candidates) {
        if (is_directory(dir)) {
            if (!create || access(dir.c_str(), W_OK | X_OK) == 0) return dir;
        }
        if (create) {
            const std::string parent = dirname_of(dir);
            if (is_directory(parent) && access(parent.c_str(), W_OK | X_OK) == 0) {
                if (mkdir_p(dir)) return dir;
            }
        }
    }
    return {};
}

// Reads "libraryName" from an AdrenoTools meta.json file if present.
std::string read_meta_library_name(const std::string& dir) {
    const std::string meta_path = dir + "/meta.json";
    FILE* f = std::fopen(meta_path.c_str(), "rb");
    if (!f) return {};
    char buf[4096];
    const size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
    std::fclose(f);
    buf[n] = '\0';
    const std::string text(buf, n);
    size_t key = text.find("\"libraryName\"");
    if (key == std::string::npos) return {};
    size_t colon = text.find(':', key + 13);
    if (colon == std::string::npos) return {};
    size_t q1 = text.find('"', colon + 1);
    if (q1 == std::string::npos) return {};
    size_t q2 = text.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1) return {};
    const std::string name = text.substr(q1 + 1, q2 - q1 - 1);
    if (name.find('/') != std::string::npos || name.find("..") != std::string::npos) return {};
    return name;
}

bool dir_has_disable_flag(const std::string& dir) {
    if (dir.empty()) return false;
    return is_regular_file(dir + "/disable") || is_regular_file(dir + "/use_system");
}

bool is_companion_lib_name(const std::string& lower_name) {
    return lower_name.rfind("libc++", 0) == 0 || lower_name.rfind("libdrm", 0) == 0 ||
           lower_name.rfind("libzstd", 0) == 0 || lower_name.rfind("libexpat", 0) == 0 ||
           lower_name.rfind("libllvm", 0) == 0 || lower_name.rfind("libgsl", 0) == 0;
}

std::string find_driver_in_dir(const std::string& dir) {
    if (dir.empty() || !is_directory(dir) || dir_has_disable_flag(dir)) return {};

    // 1. AdrenoTools meta.json libraryName
    if (const std::string meta_lib = read_meta_library_name(dir); !meta_lib.empty()) {
        const std::string full = dir + "/" + meta_lib;
        if (is_regular_file(full)) return full;
    }

    // 2. Well-known Turnip / Adreno custom driver filenames
    static constexpr const char* kKnown[] = {
        "libvulkan_freedreno.so",
        "vulkan.adreno.so",
        "libvulkan_turnip.so",
        "libvulkan_custom.so",
    };
    for (const char* name : kKnown) {
        const std::string full = dir + "/" + name;
        if (is_regular_file(full)) return full;
    }

    // 3. Scan directory for any *.so, preferring vulkan/turnip/freedreno/adreno names.
    DIR* dp = opendir(dir.c_str());
    if (!dp) return {};
    std::vector<std::string> preferred;
    std::vector<std::string> fallback;
    while (dirent* de = readdir(dp)) {
        const std::string name = de->d_name;
        if (name == "." || name == ".." || !ends_with(name, ".so")) continue;
        const std::string full = dir + "/" + name;
        if (!is_regular_file(full)) continue;
        const std::string lo = to_lower(name);
        if (lo.find("vulkan") != std::string::npos || lo.find("turnip") != std::string::npos ||
            lo.find("freedreno") != std::string::npos || lo.find("adreno") != std::string::npos) {
            preferred.push_back(full);
        } else if (!is_companion_lib_name(lo)) {
            fallback.push_back(full);
        }
    }
    closedir(dp);
    std::sort(preferred.begin(), preferred.end());
    std::sort(fallback.begin(), fallback.end());
    if (!preferred.empty()) return preferred.front();
    if (!fallback.empty()) return fallback.front();
    return {};
}

bool copy_file_if_changed(const std::string& src, const std::string& dst) {
    struct stat sst{}, dst_st{};
    if (stat(src.c_str(), &sst) != 0 || !S_ISREG(sst.st_mode)) return false;
    if (stat(dst.c_str(), &dst_st) == 0 && S_ISREG(dst_st.st_mode) &&
        dst_st.st_size == sst.st_size && dst_st.st_mtime >= sst.st_mtime) {
        return true;
    }
    const int in_fd = open(src.c_str(), O_RDONLY | O_CLOEXEC);
    if (in_fd < 0) return false;
    const std::string tmp = dst + ".tmp." + std::to_string(getpid());
    const int out_fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
    if (out_fd < 0) {
        close(in_fd);
        return false;
    }
    char buf[65536];
    bool ok = true;
    for (;;) {
        const ssize_t r = read(in_fd, buf, sizeof(buf));
        if (r < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        if (r == 0) break;
        ssize_t off = 0;
        while (off < r) {
            const ssize_t w = write(out_fd, buf + off, static_cast<size_t>(r - off));
            if (w < 0) {
                if (errno == EINTR) continue;
                ok = false;
                break;
            }
            off += w;
        }
        if (!ok) break;
    }
    close(in_fd);
    if (ok) (void)fchmod(out_fd, 0755);
    close(out_fd);
    if (!ok || rename(tmp.c_str(), dst.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

// Stages a driver .so (and any sibling .so companion libraries) from noexec
// storage (such as /sdcard/PocketNT/driver) into app-private storage so dlopen
// can map executable segments.
std::string stage_from_noexec(const std::string& src_driver) {
    const std::string priv = find_private_driver_dir(true);
    if (priv.empty()) {
        g_last_error = "no writable private driver directory to stage " + src_driver;
        return {};
    }
    const std::string staged_dir = priv + "/staged";
    if (!mkdir_p(staged_dir)) {
        g_last_error = "cannot create staging directory " + staged_dir;
        return {};
    }
    const std::string src_dir = dirname_of(src_driver);
    const std::string main_name = basename_of(src_driver);
    const std::string staged_main = staged_dir + "/" + main_name;

    // Copy main driver and any sibling .so files in the same directory.
    if (!copy_file_if_changed(src_driver, staged_main)) {
        g_last_error = "failed to stage driver " + src_driver + " -> " + staged_main;
        return {};
    }
    if (DIR* dp = opendir(src_dir.c_str())) {
        while (dirent* de = readdir(dp)) {
            const std::string name = de->d_name;
            if (name == main_name || !ends_with(name, ".so")) continue;
            const std::string src_sib = src_dir + "/" + name;
            if (is_regular_file(src_sib)) {
                (void)copy_file_if_changed(src_sib, staged_dir + "/" + name);
            }
        }
        closedir(dp);
    }
    return staged_main;
}

bool has_sibling_so(const std::string& dir, const std::string& main_name) {
    DIR* dp = opendir(dir.c_str());
    if (!dp) return false;
    bool found = false;
    while (dirent* de = readdir(dp)) {
        const std::string name = de->d_name;
        if (name != main_name && ends_with(name, ".so")) {
            found = true;
            break;
        }
    }
    closedir(dp);
    return found;
}

void* open_shared_lib(const std::string& path, bool custom) {
#ifdef __ANDROID__
    if (custom) {
        const std::string dir = dirname_of(path);
        const std::string main_name = basename_of(path);
        const bool need_ns = has_sibling_so(dir, main_name) || dir.rfind("/vendor/", 0) == 0;
        if (need_ns) {
            using CreateNsFn = struct android_namespace_t* (*)(const char* name, const char* ld_library_path,
                                                               const char* default_library_path, uint64_t type,
                                                               const char* permitted_when_isolated_path,
                                                               struct android_namespace_t* parent);
            void* dl_android = dlopen("libdl_android.so", RTLD_LAZY | RTLD_LOCAL);
            auto create_ns = reinterpret_cast<CreateNsFn>(
                dl_android ? dlsym(dl_android, "android_create_namespace")
                           : dlsym(RTLD_DEFAULT, "android_create_namespace"));
            if (create_ns) {
                std::string search = dir;
                if (dir.rfind("/vendor/", 0) == 0) search += ":/vendor/lib64:/vendor/lib64/hw";
                // ANDROID_NAMESPACE_TYPE_SHARED (2): inherits caller namespace while searching driver dir first.
                auto* ns = create_ns("pocketnt_vk_driver", search.c_str(), search.c_str(), 2 /* SHARED */,
                                     nullptr, nullptr);
                if (ns) {
                    android_dlextinfo ext{};
                    ext.flags = ANDROID_DLEXT_USE_NAMESPACE;
                    ext.library_namespace = ns;
                    void* h = android_dlopen_ext(path.c_str(), RTLD_NOW | RTLD_LOCAL, &ext);
                    if (h) return h;
                }
            }
            // Fallback when android_create_namespace is unavailable: preload companion .so files in driver dir.
            if (DIR* dp = opendir(dir.c_str())) {
                while (dirent* de = readdir(dp)) {
                    const std::string name = de->d_name;
                    if (name == main_name || !ends_with(name, ".so")) continue;
                    const std::string sib = dir + "/" + name;
                    if (is_regular_file(sib)) (void)dlopen(sib.c_str(), RTLD_NOW | RTLD_GLOBAL);
                }
                closedir(dp);
            }
        }
    }
#endif
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
}

void clear_procs() {
    fn::p_vkGetInstanceProcAddr = nullptr;
#define PNT_VK_ZERO(name) fn::p_##name = nullptr;
    PNT_VK_GLOBAL_FUNCS(PNT_VK_ZERO)
    PNT_VK_INSTANCE_FUNCS(PNT_VK_ZERO)
    PNT_VK_DEVICE_FUNCS(PNT_VK_ZERO)
#undef PNT_VK_ZERO
    g_last_instance = VK_NULL_HANDLE;
}

bool try_load_driver(const std::string& path, const char* source, bool custom) {
    clear_procs();
    std::string load_path = path;
    if (custom && is_noexec_path(load_path)) {
        load_path = stage_from_noexec(load_path);
        if (load_path.empty()) return false;
    }

    void* h = open_shared_lib(load_path, custom);
    if (!h) {
        const char* err = dlerror();
        g_last_error = std::string("dlopen(") + load_path + ") failed: " + (err ? err : "unknown error");
        return false;
    }

    PFN_vkGetInstanceProcAddr gipa = nullptr;
    PFN_vkCreateInstance hal_create_inst = nullptr;
    PFN_vkEnumerateInstanceExtensionProperties hal_enum_exts = nullptr;
    HwVulkanDevice* hal_dev = nullptr;
    const char* abi = "none";

    // 1. Mesa Turnip / Khronos ICD convention
    if (auto icd_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(h, "vk_icdGetInstanceProcAddr"))) {
        if (auto negotiate = reinterpret_cast<PFN_vk_icdNegotiateLoaderICDInterfaceVersion>(
                dlsym(h, "vk_icdNegotiateLoaderICDInterfaceVersion"))) {
            uint32_t ver = 5;
            (void)negotiate(&ver);
        }
        gipa = icd_gipa;
        abi = "icd";
    }
    // 2. Standard Vulkan loader / wrapper convention
    else if (auto std_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(h, "vkGetInstanceProcAddr"))) {
        gipa = std_gipa;
        abi = "loader";
    }
    // 3. Android Vulkan HAL convention (HMI / hwvulkan_module_t)
    else if (auto* hmi = static_cast<HwModule*>(dlsym(h, "HMI"))) {
        if (hmi->tag == kHwModuleTag && hmi->methods && hmi->methods->open) {
            HwDevice* dev = nullptr;
            if (hmi->methods->open(hmi, "vk0", &dev) == 0 && dev && dev->tag == kHwDeviceTag) {
                hal_dev = reinterpret_cast<HwVulkanDevice*>(dev);
                gipa = hal_dev->GetInstanceProcAddr;
                hal_create_inst = hal_dev->CreateInstance;
                hal_enum_exts = hal_dev->EnumerateInstanceExtensionProperties;
                abi = "hal";
            }
        }
    }

    if (!gipa) {
        g_last_error = "no vk_icdGetInstanceProcAddr, vkGetInstanceProcAddr, or HMI in " + load_path;
        dlclose(h);
        return false;
    }

    fn::p_vkGetInstanceProcAddr = gipa;
    fn::p_vkEnumerateInstanceVersion =
        reinterpret_cast<PFN_vkEnumerateInstanceVersion>(gipa(nullptr, "vkEnumerateInstanceVersion"));
    fn::p_vkEnumerateInstanceExtensionProperties = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
        gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
    if (!fn::p_vkEnumerateInstanceExtensionProperties) {
        fn::p_vkEnumerateInstanceExtensionProperties = hal_enum_exts;
    }
    fn::p_vkCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!fn::p_vkCreateInstance) {
        fn::p_vkCreateInstance = hal_create_inst;
    }
    if (!fn::p_vkCreateInstance) {
        g_last_error = "vkCreateInstance not found in " + load_path;
        clear_procs();
        if (hal_dev && hal_dev->common.close) hal_dev->common.close(&hal_dev->common);
        dlclose(h);
        return false;
    }

    g_handle = h;
    g_hal_dev = hal_dev;
    g_is_custom = custom;
    g_driver_path = load_path;
    g_driver_source = source;
    g_driver_abi = abi;
    g_last_error.clear();
    return true;
}

bool load_system_vulkan() {
#ifdef __ANDROID__
    if (try_load_driver("libvulkan.so", "system", false)) return true;
    return try_load_driver("/system/lib64/libvulkan.so", "system", false);
#else
    if (try_load_driver("libvulkan.so.1", "system", false)) return true;
    return try_load_driver("libvulkan.so", "system", false);
#endif
}

struct Candidate {
    std::string path;
    const char* source;
};

std::vector<Candidate> discover_custom_candidates() {
    std::vector<Candidate> out;

    // 1. Explicit environment variable POCKETNT_VULKAN_DRIVER
    if (const char* env = std::getenv("POCKETNT_VULKAN_DRIVER"); env && *env) {
        if (is_system_override(env)) return out;  // Explicitly forced to system driver
        std::string p(env);
        if (is_directory(p)) p = find_driver_in_dir(p);
        if (!p.empty()) out.push_back({p, "env"});
        return out;
    }

    const std::string priv_dir = find_private_driver_dir(false);
    if (dir_has_disable_flag(priv_dir)) {
        return out;
    }

    // 2. App-private driver directory (only writable by this app's UID; never exposed as D: in Windows)
    if (!priv_dir.empty()) {
        if (const std::string found = find_driver_in_dir(priv_dir); !found.empty()) {
            out.push_back({found, "private"});
        }
    }

    // 3. Optional opt-in discovery from shared storage (disabled by default because /sdcard is
    //    world-writable and exposed as D:\ inside Windows; prefer importing via the app UI).
    if (allow_sdcard_discovery()) {
        if (!dir_has_disable_flag("/sdcard/PocketNT/driver") &&
            !dir_has_disable_flag("/storage/emulated/0/PocketNT/driver")) {
            for (const char* sd : {"/sdcard/PocketNT/driver", "/storage/emulated/0/PocketNT/driver"}) {
                if (const std::string found = find_driver_in_dir(sd); !found.empty()) {
                    out.push_back({found, "sdcard"});
                    break;
                }
            }
        }
    }

    // 4. App native library directory next to libpntgpu.so / libpntvk.so (always executable apk_data_file)
    if (const std::string ed = exe_dir(); !ed.empty()) {
        static constexpr const char* kAppLibNames[] = {
            "libvulkan_turnip.so",
            "libvulkan_freedreno.so",
            "libvulkan_custom.so",
            "vulkan.adreno.so",
        };
        for (const char* name : kAppLibNames) {
            const std::string full = ed + "/" + name;
            if (is_regular_file(full)) {
                out.push_back({full, "app-lib"});
                break;
            }
        }
    }

    return out;
}

}  // namespace

bool init(bool verbose) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_initialized) return fn::p_vkCreateInstance != nullptr;
    g_verbose = verbose || (std::getenv("POCKETNT_GPU_LOG") != nullptr);

    const auto candidates = discover_custom_candidates();
    for (const auto& cand : candidates) {
        if (try_load_driver(cand.path, cand.source, true)) {
            g_initialized = true;
            if (g_verbose) {
                log_msg("[vk-loader] loaded custom Vulkan driver: %s (source=%s, abi=%s)", g_driver_path.c_str(),
                        g_driver_source.c_str(), g_driver_abi.c_str());
            }
            return true;
        }
        log_msg("[vk-loader] custom driver '%s' failed (%s)", cand.path.c_str(), g_last_error.c_str());
    }

    if (is_strict_mode() && !candidates.empty()) {
        log_msg("[vk-loader] POCKETNT_VULKAN_STRICT=1 set; not falling back to system libvulkan.so");
        g_initialized = true;
        return false;
    }

    if (load_system_vulkan()) {
        g_initialized = true;
        if (g_verbose || !candidates.empty()) {
            log_msg("[vk-loader] using system Vulkan driver: %s", g_driver_path.c_str());
        }
        return true;
    }

    log_msg("[vk-loader] failed to load system libvulkan.so: %s", g_last_error.c_str());
    g_initialized = true;
    return false;
}

bool fallback_to_system(const char* reason) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_is_custom || is_strict_mode()) return false;
    log_msg("[vk-loader] custom driver '%s' failed%s%s; falling back to system libvulkan.so", g_driver_path.c_str(),
            reason ? ": " : "", reason ? reason : "");
    clear_procs();
    if (g_hal_dev && g_hal_dev->common.close) {
        g_hal_dev->common.close(&g_hal_dev->common);
        g_hal_dev = nullptr;
    }
    // Intentionally avoid dlclose() on a partially initialized GPU driver (some ICDs register atexit handlers).
    g_handle = nullptr;
    g_is_custom = false;
    g_driver_path.clear();
    g_driver_source = "none";
    g_driver_abi = "none";
    return load_system_vulkan();
}

bool load_instance(VkInstance instance) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!instance || !fn::p_vkGetInstanceProcAddr) return false;
    g_last_instance = instance;
    auto gipa = fn::p_vkGetInstanceProcAddr;

#define PNT_VK_LOAD_INST(name) \
    fn::p_##name = reinterpret_cast<PFN_##name>(gipa(instance, #name));
    PNT_VK_INSTANCE_FUNCS(PNT_VK_LOAD_INST)
#undef PNT_VK_LOAD_INST

    // Fallbacks for Vulkan 1.1 promoted entry points on 1.0 drivers/HALs.
    if (!fn::p_vkGetPhysicalDeviceProperties2) {
        fn::p_vkGetPhysicalDeviceProperties2 =
            reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(gipa(instance, "vkGetPhysicalDeviceProperties2KHR"));
    }
    if (!fn::p_vkGetPhysicalDeviceFeatures2) {
        fn::p_vkGetPhysicalDeviceFeatures2 =
            reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(instance, "vkGetPhysicalDeviceFeatures2KHR"));
    }
    if (!fn::p_vkGetPhysicalDeviceMemoryProperties2) {
        fn::p_vkGetPhysicalDeviceMemoryProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
            gipa(instance, "vkGetPhysicalDeviceMemoryProperties2KHR"));
    }
    if (!fn::p_vkGetPhysicalDeviceExternalBufferProperties) {
        fn::p_vkGetPhysicalDeviceExternalBufferProperties =
            reinterpret_cast<PFN_vkGetPhysicalDeviceExternalBufferProperties>(
                gipa(instance, "vkGetPhysicalDeviceExternalBufferPropertiesKHR"));
    }

    return fn::p_vkEnumeratePhysicalDevices != nullptr && fn::p_vkCreateDevice != nullptr;
}

bool load_device(VkDevice device) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!device) return false;
    auto gdpa = fn::p_vkGetDeviceProcAddr;
    auto gipa = fn::p_vkGetInstanceProcAddr;
    if (!gdpa && !gipa) return false;

    auto resolve = [&](const char* name) -> PFN_vkVoidFunction {
        PFN_vkVoidFunction p = gdpa ? gdpa(device, name) : nullptr;
        if (!p && gipa && g_last_instance) p = gipa(g_last_instance, name);
        return p;
    };

#define PNT_VK_LOAD_DEV(name) \
    fn::p_##name = reinterpret_cast<PFN_##name>(resolve(#name));
    PNT_VK_DEVICE_FUNCS(PNT_VK_LOAD_DEV)
#undef PNT_VK_LOAD_DEV

    return fn::p_vkGetDeviceQueue != nullptr && fn::p_vkQueueSubmit != nullptr;
}

const char* driver_path() { return g_driver_path.empty() ? "none" : g_driver_path.c_str(); }
const char* driver_source() { return g_driver_source.c_str(); }
const char* driver_abi() { return g_driver_abi.c_str(); }
bool is_custom() { return g_is_custom; }
const char* last_error() { return g_last_error.c_str(); }

}  // namespace pnt_vk_loader
