#include "hostgpu.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../driver/common/protocol.hpp"
#include "hostinfo.hpp"
#include "log.hpp"
#include "spawn.hpp"

namespace pn {

namespace {

std::string file_text(const char* path) {
    int fd = ::open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    char buf[128];
    ssize_t n = ::read(fd, buf, sizeof buf - 1);
    ::close(fd);
    if (n <= 0) return {};
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) buf[--n] = 0;
    return buf;
}

bool percentage(const std::string& s, int& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str() || v < 0 || v > 100) return false;
    out = static_cast<int>(v);
    return true;
}

HostGpuInfo probe() {
    HostGpuInfo out;
    if (!gpu_available()) return out;
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) return out;
    int null = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    if (null < 0) {
        ::close(sv[0]);
        ::close(sv[1]);
        return out;
    }
    const std::vector<int> fds{null, sv[1], log_fd()};
    const int pid = spawn_gpu_info(fds);
    ::close(null);
    ::close(sv[1]);
    if (pid < 0) {
        ::close(sv[0]);
        return out;
    }
    pollfd p{sv[0], POLLIN, 0};
    const int ready = poll(&p, 1, 5000);
    ::gpu::DeviceInfo info;
    ssize_t got = -1;
    if (ready > 0) {
        do got = recv(sv[0], &info, sizeof info, 0);
        while (got < 0 && errno == EINTR);
    }
    ::close(sv[0]);
    if (got != static_cast<ssize_t>(sizeof info) || info.magic != ::gpu::DeviceInfo::kMagic ||
        info.version != ::gpu::DeviceInfo::kVersion || !info.valid) {
        if (ready <= 0) PN_INFO("[gpu] pntgpu --info did not answer");
        return out;
    }
    out.valid = true;
    out.name.assign(info.deviceName, strnlen(info.deviceName, sizeof info.deviceName));
    out.driver_name.assign(info.driverName, strnlen(info.driverName, sizeof info.driverName));
    out.driver_info.assign(info.driverInfo, strnlen(info.driverInfo, sizeof info.driverInfo));
    out.vendor_id = info.vendorId;
    out.device_id = info.deviceId;
    out.device_type = info.deviceType;
    out.api_version = info.apiVersion;
    out.driver_version = info.driverVersion;
    out.driver_id = info.driverId;
    out.feature_flags = info.featureFlags;
    out.max_image_dimension_2d = info.maxImageDimension2D;
    out.max_compute_invocations = info.maxComputeWorkGroupInvocations;
    out.max_vertex_bindings = info.maxVertexInputBindings;
    std::memcpy(out.device_uuid, info.deviceUuid, 16);
    std::memcpy(out.driver_uuid, info.driverUuid, 16);
    out.has_memory_budget = info.hasMemoryBudget != 0;
    const u32 n = info.heapCount < ::gpu::DeviceInfo::kMaxHeaps ? info.heapCount : ::gpu::DeviceInfo::kMaxHeaps;
    for (u32 i = 0; i < n; ++i) {
        const auto& h = info.heaps[i];
        if (!h.size) continue;
        out.heaps.push_back({h.size, h.budget, h.usage, h.flags});
    }
    PN_INFO("[gpu] %s, vendor %04x device %04x, Vulkan %u.%u.%u, driver 0x%x%s", out.name.c_str(), out.vendor_id,
            out.device_id, out.api_version >> 22, (out.api_version >> 12) & 0x3FF, out.api_version & 0xFFF, out.driver_version,
            out.has_memory_budget ? ", memory budget" : "");
    return out;
}

}  // namespace

const HostGpuInfo& host_gpu_info() {
    static const HostGpuInfo info = probe();
    return info;
}

HostGpuMemory host_gpu_memory() {
    HostGpuMemory m;
    const HostGpuInfo& g = host_gpu_info();
    if (!g.valid || g.heaps.empty()) return m;
    m.valid = true;
    for (const HostGpuHeap& h : g.heaps) {
        const bool local = h.flags & ::gpu::DeviceInfo::kHeapDeviceLocal;
        const bool host_visible = h.flags & ::gpu::DeviceInfo::kHeapHostVisible;
        const u64 budget = g.has_memory_budget && h.budget ? h.budget : h.size;
        if (local && !host_visible) {
            m.dedicated += h.size;
            m.dedicated_budget += budget;
        } else {
            m.shared += h.size;
            m.shared_budget += budget;
        }
    }
    return m;
}

std::u16string host_gpu_name() {
    const HostGpuInfo& g = host_gpu_info();
    return g.valid ? widen(g.name) : std::u16string();
}

// Android exposes GPU load in a few places, or not at all: Adreno through kgsl, Mali and
// MediaTek through their own platform files. A file that is missing or not a percentage is unknown.
int host_gpu_utilization() {
    static const char* const kFiles[] = {
        "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage",
        "/sys/class/kgsl/kgsl-3d0/gpu_utilization",
        "/sys/kernel/gpu/gpu_busy",
        "/sys/class/misc/mali0/device/utilisation",
        "/sys/kernel/debug/mali0/gpu_utilisation",
    };
    int value = -1;
    for (const char* path : kFiles)
        if (percentage(file_text(path), value)) return value;
    if (DIR* d = opendir("/sys/devices/platform")) {
        while (dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.find("mali") == std::string::npos && name.find("gpu") == std::string::npos) continue;
            for (const char* leaf : {"/utilisation", "/gpu_busy_percentage", "/gpu_utilization"}) {
                const std::string path = "/sys/devices/platform/" + name + leaf;
                if (percentage(file_text(path.c_str()), value)) {
                    closedir(d);
                    return value;
                }
            }
        }
        closedir(d);
    }
    return -1;
}

}  // namespace pn
