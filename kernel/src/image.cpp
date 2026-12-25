#include "image.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>

#include "file.hpp"
#include "log.hpp"
#include "vm.hpp"

namespace pn {

Section::~Section() {
    if (fd >= 0) ::close(fd);
}

int reopen_file(int fd) {
    char path[32];
    std::snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
    int mode = fcntl(fd, F_GETFL);
    int own = mode < 0 ? -1 : ::open(path, (mode & O_ACCMODE) | O_CLOEXEC);
    return own >= 0 ? own : dup(fd);
}

void Section::use_file(int file) {
    fd = file;
    if (fd >= 0) section_open(fd, image);
}

template <typename T>
static T rd(const u8* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}

NTSTATUS read_image_info(int fd, ImageInfo& out) {
    u8 hdr[4096];
    ssize_t n = pread(fd, hdr, sizeof(hdr), 0);
    if (n < 0x40 || hdr[0] != 'M' || hdr[1] != 'Z') return 0xC000012F;  // STATUS_INVALID_IMAGE_NOT_MZ: a script, say
    u32 lfanew = rd<u32>(hdr + 0x3C);
    if (lfanew + 0x18 + 0x70 > static_cast<u32>(n) || rd<u32>(hdr + lfanew) != 0x4550) return st::INVALID_IMAGE_FORMAT;
    const u8* fh = hdr + lfanew + 4;
    const u8* oh = fh + 20;
    out.machine = rd<u16>(fh + 0);
    u16 nsec = rd<u16>(fh + 2);
    u16 opt_size = rd<u16>(fh + 16);
    out.characteristics = rd<u16>(fh + 18);
    if (rd<u16>(oh) != 0x20B) return st::INVALID_IMAGE_FORMAT;  // PE32+ only
    out.entry_rva = rd<u32>(oh + 0x10);
    out.image_base = rd<u64>(oh + 0x18);
    out.os_major = rd<u16>(oh + 0x28);
    out.os_minor = rd<u16>(oh + 0x2A);
    out.subsystem_major = rd<u16>(oh + 0x30);
    out.subsystem_minor = rd<u16>(oh + 0x32);
    out.size_of_image = rd<u32>(oh + 0x38);
    out.size_of_headers = rd<u32>(oh + 0x3C);
    out.checksum = rd<u32>(oh + 0x40);
    out.subsystem = rd<u16>(oh + 0x44);
    out.dll_characteristics = rd<u16>(oh + 0x46);
    out.stack_reserve = rd<u64>(oh + 0x48);
    out.stack_commit = rd<u64>(oh + 0x50);
    out.loader_flags = rd<u32>(oh + 0x68);
    u32 ndirs = rd<u32>(oh + 0x6C);
    if (ndirs > 5) {
        out.reloc_rva = rd<u32>(oh + 0x70 + 5 * 8);
        out.reloc_size = rd<u32>(oh + 0x70 + 5 * 8 + 4);
    }
    const u8* sh = oh + opt_size;
    if (sh + nsec * 40 > hdr + n) return st::INVALID_IMAGE_FORMAT;
    out.sections.clear();
    for (u16 i = 0; i < nsec; ++i, sh += 40) {
        ImageInfo::Sec s{};
        std::memcpy(s.name, sh, 8);
        s.vsize = rd<u32>(sh + 8);
        s.va = rd<u32>(sh + 12);
        s.raw_size = rd<u32>(sh + 16);
        s.raw_off = rd<u32>(sh + 20);
        s.chars = rd<u32>(sh + 36);
        if (s.chars & 0x20) out.contains_code = true;  // IMAGE_SCN_CNT_CODE
        out.sections.push_back(s);
    }
    struct stat sb;
    out.file_size = fstat(fd, &sb) == 0 ? static_cast<u32>(sb.st_size) : 0;
    if (!out.size_of_image || out.size_of_headers > out.size_of_image) return st::INVALID_IMAGE_FORMAT;
    return st::SUCCESS;
}

static u32 section_protection(u32 chars) {
    bool x = chars & 0x20000000, r = chars & 0x40000000, w = chars & 0x80000000;
    if (x) return w ? PAGE_EXECUTE_WRITECOPY : PAGE_EXECUTE_READ;
    if (w) return PAGE_WRITECOPY;
    (void)r;
    return PAGE_READONLY;
}

static bool full_pread(int fd, void* dst, size_t len, off_t off) {
    auto* p = static_cast<u8*>(dst);
    while (len) {
        ssize_t n = pread(fd, p, len, off);
        if (n <= 0) return false;
        p += n;
        len -= n;
        off += n;
    }
    return true;
}

static void relocate(u64 base, const ImageInfo& img, u64 delta) {
    if (!img.reloc_rva || !img.reloc_size) return;
    u64 p = base + img.reloc_rva, end = p + img.reloc_size;
    while (p + 8 <= end) {
        u32 page = *gp<u32>(p), block = *gp<u32>(p + 4);
        if (block < 8) break;
        for (u64 e = p + 8; e + 2 <= p + block; e += 2) {
            u16 v = *gp<u16>(e);
            u64 at = base + page + (v & 0xFFF);
            switch (v >> 12) {
                case 0: break;  // IMAGE_REL_BASED_ABSOLUTE
                case 3: *gp<u32>(at) += static_cast<u32>(delta); break;  // HIGHLOW
                case 10: *gp<u64>(at) += delta; break;                    // DIR64
                default: logf("[image] unsupported relocation type %u", v >> 12);
            }
        }
        p += block;
    }
}

NTSTATUS map_image(const std::shared_ptr<Section>& sec, u64& base) {
    const ImageInfo& img = sec->img;
    auto& as = AddressSpace::get();
    u64 want = base ? base : img.image_base;
    u64 at = want;
    NTSTATUS s = as.map_view(at, img.size_of_image, MEM_IMAGE, PAGE_READWRITE, -1, 0, false, sec);
    if (!nt_success(s)) {
        if (base) return s;  // caller asked for a fixed address
        if (!img.reloc_rva && !(img.dll_characteristics & 0x40)) return st::CONFLICTING_ADDRESSES;
        at = 0;
        s = as.map_view(at, img.size_of_image, MEM_IMAGE, PAGE_READWRITE, -1, 0, false, sec);
        if (!nt_success(s)) return s;
    }
    if (!full_pread(sec->fd, gp<void>(at), std::min<u32>(img.size_of_headers, img.file_size), 0)) {
        as.unmap_view(at);
        return st::INVALID_IMAGE_FORMAT;
    }
    for (auto& sc : img.sections) {
        u32 raw = std::min<u32>(sc.raw_size, sc.vsize ? static_cast<u32>(align_up(sc.vsize, 0x200)) : sc.raw_size);
        raw = std::min<u32>(raw, img.size_of_image - std::min(sc.va, img.size_of_image));
        if (raw && sc.raw_off && !full_pread(sec->fd, gp<void>(at + sc.va), raw, sc.raw_off)) {
            as.unmap_view(at);
            return st::INVALID_IMAGE_FORMAT;
        }
    }
    if (at != img.image_base) {
        relocate(at, img, at - img.image_base);
        // The mapped headers carry the actual base, as the Windows memory manager does.
        u32 lfanew = *gp<u32>(at + 0x3C);
        *gp<u64>(at + lfanew + 24 + 0x18) = at;
    }
    // Page protections: headers read-only, then each section.
    u64 hb = at, hs = align_up(img.size_of_headers, kPage);
    u32 old;
    as.protect(hb, hs, PAGE_READONLY, old);
    for (auto& sc : img.sections) {
        u64 sb = at + align_down(sc.va, kPage);
        u64 ss = align_up(at + sc.va + std::max(sc.vsize, sc.raw_size), kPage) - sb;
        if (sb + ss > at + img.size_of_image) ss = at + img.size_of_image - sb;
        if (ss) as.protect(sb, ss, section_protection(sc.chars), old);
    }
    base = at;
    return st::SUCCESS;
}

SectionImageInformation image_information(const ImageInfo& img) {
    SectionImageInformation i{};
    i.TransferAddress = img.image_base + img.entry_rva;
    i.MaximumStackSize = img.stack_reserve;
    i.CommittedStackSize = img.stack_commit;
    i.SubSystemType = img.subsystem;
    i.SubSystemMinorVersion = img.subsystem_minor;
    i.SubSystemMajorVersion = img.subsystem_major;
    i.MinorOperatingSystemVersion = img.os_minor;
    i.MajorOperatingSystemVersion = img.os_major;
    i.ImageCharacteristics = img.characteristics;
    i.DllCharacteristics = img.dll_characteristics;
    i.Machine = img.machine;
    i.ImageContainsCode = img.contains_code;
    i.LoaderFlags = img.loader_flags;
    i.ImageFileSize = img.file_size;
    i.CheckSum = img.checksum;
    return i;
}

void pe_exports(u64 base, const std::function<void(const char*, u64)>& fn) {
    u32 lfanew = *gp<u32>(base + 0x3C);
    u64 oh = base + lfanew + 24;
    u32 rva = *gp<u32>(oh + 0x70), size = *gp<u32>(oh + 0x74);
    if (!rva || !size) return;
    u64 ed = base + rva;
    u32 nnames = *gp<u32>(ed + 0x18);
    u64 funcs = base + *gp<u32>(ed + 0x1C);
    u64 names = base + *gp<u32>(ed + 0x20);
    u64 ords = base + *gp<u32>(ed + 0x24);
    for (u32 i = 0; i < nnames; ++i) {
        const char* name = gp<const char>(base + *gp<u32>(names + 4 * i));
        u16 ord = *gp<u16>(ords + 2 * i);
        u32 frva = *gp<u32>(funcs + 4 * ord);
        if (frva >= rva && frva < rva + size) continue;  // forwarder
        fn(name, base + frva);
    }
}

u64 pe_export(u64 base, const char* want) {
    u64 found = 0;
    pe_exports(base, [&](const char* name, u64 va) {
        if (!found && std::strcmp(name, want) == 0) found = va;
    });
    return found;
}

std::vector<u8> pe_section_bytes(const std::string& host_path, const char* name) {
    int fd = ::open(host_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    ImageInfo img;
    std::vector<u8> out;
    if (nt_success(read_image_info(fd, img))) {
        for (auto& s : img.sections) {
            if (std::strncmp(s.name, name, 8) == 0) {
                out.resize(std::max(s.vsize, s.raw_size));
                full_pread(fd, out.data(), std::min<u32>(s.raw_size, out.size()), s.raw_off);
                break;
            }
        }
    }
    ::close(fd);
    return out;
}

}  // namespace pn
