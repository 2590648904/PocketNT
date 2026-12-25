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

static bool read_rva(int fd, const ImageInfo& img, u32 rva, void* dst, u32 len) {
    for (auto& s : img.sections)
        if (rva >= s.va && u64{rva} + len <= u64{s.va} + s.raw_size) return full_pread(fd, dst, len, s.raw_off + (rva - s.va));
    return false;
}

// The ARM64 view of an ARM64X file: the load configuration leads to the dynamic relocation table, where
// the entries with symbol 6 say what differs from the view on disk.
static void read_arm64x(int fd, ImageInfo& img, u32 config_rva) {
    u8 cfg[0xE6];
    if (!config_rva || !read_rva(fd, img, config_rva, cfg, sizeof cfg) || rd<u32>(cfg) < sizeof cfg) return;
    u32 off = rd<u32>(cfg + 0xE0);
    u16 section = rd<u16>(cfg + 0xE4);
    if (!section || section > img.sections.size()) return;
    const u32 table = img.sections[section - 1].va + off;
    u8 head[8];
    if (!read_rva(fd, img, table, head, 8) || rd<u32>(head) != 1) return;
    const u32 size = rd<u32>(head + 4);
    if (size > (16u << 20)) return;
    std::vector<u8> t(size);
    if (!read_rva(fd, img, table + 8, t.data(), size)) return;
    for (size_t at = 0; at + 12 <= t.size();) {
        const u64 symbol = rd<u64>(&t[at]);
        const size_t end = at + 12 + rd<u32>(&t[at + 8]);
        at += 12;
        if (end > t.size()) return;
        if (symbol != 6) {
            at = end;
            continue;
        }
        while (at + 8 <= end) {
            const u32 page = rd<u32>(&t[at]), block = rd<u32>(&t[at + 4]);
            if (block < 8 || at + block > end) return;
            for (size_t e = at + 8; e + 2 <= at + block;) {
                const u16 v = rd<u16>(&t[e]);
                e += 2;
                if (!v) break;  // padding
                ImageInfo::Change c{page + (v & 0xFFFu), 0, false, 0};
                const u32 kind = (v >> 12) & 3, arg = v >> 14;
                if (kind == 2) {  // add or subtract a multiple of 4 or 8
                    if (e + 2 > at + block) return;
                    const i64 d = i64{rd<u16>(&t[e])} * ((arg & 2) ? 8 : 4);
                    e += 2;
                    c.size = 4, c.add = true, c.value = static_cast<u64>((arg & 1) ? -d : d);
                } else {  // zeros, or a value that follows
                    c.size = static_cast<u8>(1u << arg);
                    if (kind == 1) {
                        if (e + c.size > at + block) return;
                        std::memcpy(&c.value, &t[e], c.size);
                        e += c.size;
                    }
                }
                img.changes.push_back(c);
            }
            at += block;
        }
        at = end;
    }
}

static void make_changes(u8* image, u64 size, const std::vector<ImageInfo::Change>& changes) {
    for (auto& c : changes) {
        if (u64{c.rva} + c.size > size) continue;
        u64 v = c.value;
        if (c.add) v += rd<u32>(image + c.rva);
        std::memcpy(image + c.rva, &v, c.size);
    }
}

static NTSTATUS parse_headers(int fd, const u8* hdr, ssize_t n, ImageInfo& out, u32& config_rva) {
    if (n < 0x40 || hdr[0] != 'M' || hdr[1] != 'Z') return 0xC000012F;  // STATUS_INVALID_IMAGE_NOT_MZ: a script, say
    u32 lfanew = rd<u32>(hdr + 0x3C);
    if (lfanew + 0x18 + 0x70 > static_cast<u32>(n) || rd<u32>(hdr + lfanew) != 0x4550) return st::INVALID_IMAGE_FORMAT;
    const u8* fh = hdr + lfanew + 4;
    const u8* oh = fh + 20;
    out.machine = rd<u16>(fh + 0);
    u16 nsec = rd<u16>(fh + 2);
    u16 opt_size = rd<u16>(fh + 16);
    out.characteristics = rd<u16>(fh + 18);
    const u16 magic = rd<u16>(oh);
    if (magic != 0x20B && magic != 0x10B) return st::INVALID_IMAGE_FORMAT;
    const bool wide = magic == 0x20B;  // PE32+
    out.entry_rva = rd<u32>(oh + 0x10);
    out.image_base = wide ? rd<u64>(oh + 0x18) : rd<u32>(oh + 0x1C);
    out.os_major = rd<u16>(oh + 0x28);
    out.os_minor = rd<u16>(oh + 0x2A);
    out.subsystem_major = rd<u16>(oh + 0x30);
    out.subsystem_minor = rd<u16>(oh + 0x32);
    out.size_of_image = rd<u32>(oh + 0x38);
    out.size_of_headers = rd<u32>(oh + 0x3C);
    out.checksum = rd<u32>(oh + 0x40);
    out.subsystem = rd<u16>(oh + 0x44);
    out.dll_characteristics = rd<u16>(oh + 0x46);
    out.stack_reserve = wide ? rd<u64>(oh + 0x48) : rd<u32>(oh + 0x48);
    out.stack_commit = wide ? rd<u64>(oh + 0x50) : rd<u32>(oh + 0x4C);
    out.loader_flags = rd<u32>(oh + (wide ? 0x68 : 0x58));
    const u8* dirs = oh + (wide ? 0x70 : 0x60);
    const u32 ndirs = rd<u32>(dirs - 4);
    auto dir = [&](u32 i) { return i < ndirs && dirs + 8 * i + 8 <= hdr + n ? rd<u32>(dirs + 8 * i) : 0u; };
    out.reloc_rva = dir(5);
    out.reloc_size = out.reloc_rva ? rd<u32>(dirs + 5 * 8 + 4) : 0;
    config_rva = dir(10);
    const u8* sh = oh + opt_size;
    if (sh + nsec * 40 > hdr + n) return st::INVALID_IMAGE_FORMAT;
    out.sections.clear();
    out.contains_code = false;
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
    if (!wide) {
        // Only .NET code that is not for 32-bit processes alone: COMIMAGE_FLAGS_ILONLY 1, 32BITREQUIRED 2,
        // which together with 32BITPREFERRED 0x20000 is a wish.
        u32 flags = 0;
        if (!dir(14) || !read_rva(fd, out, dir(14) + 16, &flags, 4) || !(flags & 1) || ((flags & 2) && !(flags & 0x20000)))
            return st::INVALID_IMAGE_FORMAT;
        out.il_only = true;
    }
    if (!out.size_of_image || out.size_of_headers > out.size_of_image) return st::INVALID_IMAGE_FORMAT;
    return st::SUCCESS;
}

NTSTATUS read_image_info(int fd, ImageInfo& out) {
    u8 hdr[4096];
    ssize_t n = pread(fd, hdr, sizeof(hdr), 0);
    u32 config_rva = 0;
    NTSTATUS s = parse_headers(fd, hdr, n, out, config_rva);
    if (!nt_success(s)) return s;
    if (out.machine == IMAGE_FILE_MACHINE_AMD64) {
        read_arm64x(fd, out, config_rva);
        if (!out.changes.empty()) {
            make_changes(hdr, static_cast<u64>(n), out.changes);
            s = parse_headers(fd, hdr, n, out, config_rva);
            if (!nt_success(s)) return s;
        }
    }
    struct stat sb;
    out.file_size = fstat(fd, &sb) == 0 ? static_cast<u32>(sb.st_size) : 0;
    return st::SUCCESS;
}

static u32 section_protection(u32 chars) {
    bool x = chars & 0x20000000, r = chars & 0x40000000, w = chars & 0x80000000;
    if (x) return w ? PAGE_EXECUTE_WRITECOPY : PAGE_EXECUTE_READ;
    if (w) return PAGE_WRITECOPY;
    (void)r;
    return PAGE_READONLY;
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
        s = as.map_view(at, img.size_of_image, MEM_IMAGE, PAGE_READWRITE, -1, 0, false, sec, img.il_only ? 0xFFFFFFFF : 0);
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
    make_changes(gp<u8>(at), img.size_of_image, img.changes);
    if (at != img.image_base) {
        relocate(at, img, at - img.image_base);
        // The mapped headers carry the actual base, as the Windows memory manager does.
        u32 lfanew = *gp<u32>(at + 0x3C);
        if (img.il_only) *gp<u32>(at + lfanew + 24 + 0x1C) = static_cast<u32>(at);
        else *gp<u64>(at + lfanew + 24 + 0x18) = at;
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
    i.ImageFlags = img.il_only ? 2 : 0;  // ComPlusILOnly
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
