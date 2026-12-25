// The mount point manager: which drive letter and volume name belong to a device, and back.
#include <cstring>
#include <string>
#include <vector>

#include "../file.hpp"
#include "../log.hpp"
#include "../syscall.hpp"
#include "mount.hpp"

namespace pn {

namespace {

struct Volume {
    const char16_t* device;
    const char16_t* letter;
    const char16_t* name;
    u32 id;  // what stands for the disk's signature
};
constexpr Volume kVolumes[] = {
    {u"\\Device\\HarddiskVolume3", u"C:", u"\\??\\Volume{504e5400-0000-0000-0000-000000000003}", 3},
    {u"\\Device\\HarddiskVolume9", u"Z:", u"\\??\\Volume{504e5400-0000-0000-0000-000000000009}", 9},
};

const Volume* find(const std::u16string& s) {
    for (auto& v : kVolumes)
        if (s == v.device || s == v.name || s == std::u16string(u"\\DosDevices\\") + v.letter ||
            s == std::u16string(u"\\??\\") + v.letter)
            return &v;
    return nullptr;
}

}  // namespace

NTSTATUS mount_ioctl(u32 code, u64 in, u32 in_len, u64 out, u32 out_len, u64& info) {
    switch (code) {
    case 0x6D0030:    // IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATH: {u16 bytes, name} -> {u32 bytes, names}
    case 0x6D0034: {  // ..._PATHS: all the places it is mounted at
        if (in_len < 2 || in_len < 2u + *gp<u16>(in)) return st::INVALID_PARAMETER;
        const Volume* v = find(std::u16string(gp<char16_t>(in + 2), *gp<u16>(in) / 2));
        if (!v) return st::OBJECT_NAME_NOT_FOUND;
        u32 bytes = 2 * 4;  // "C:", its end, and the list's end
        if (out_len < 4) return st::INVALID_PARAMETER;
        *gp<u32>(out) = bytes;
        info = 4;
        if (out_len < 4 + bytes) return st::BUFFER_OVERFLOW;
        std::memset(gp<void>(out + 4), 0, bytes);
        std::memcpy(gp<void>(out + 4), v->letter, 4);
        info = 4 + bytes;
        return st::SUCCESS;
    }
    case 0x6D0008: {  // IOCTL_MOUNTMGR_QUERY_POINTS: what matches a link name, a disk id or a device name
        if (in_len < 24) return st::INVALID_PARAMETER;
        auto text = [&](u32 field) {
            u32 at = *gp<u32>(in + field), n = *gp<u16>(in + field + 4);
            return n && at + n <= in_len ? std::u16string(gp<char16_t>(in + at), n / 2) : std::u16string();
        };
        std::u16string link = text(0), device = text(16);
        struct Point { const Volume* v; std::u16string link; };
        std::vector<Point> points;
        for (auto& v : kVolumes)
            for (const std::u16string& l : {std::u16string(u"\\DosDevices\\") + v.letter, std::u16string(v.name)})
                if ((link.empty() || find(link) == &v) && (device.empty() || device == v.device)) points.push_back({&v, l});
        if (points.empty()) return st::OBJECT_NAME_NOT_FOUND;
        u32 need = 8 + 24 * static_cast<u32>(points.size());
        for (auto& p : points) need += static_cast<u32>(p.link.size() * 2 + 4 + std::u16string(p.v->device).size() * 2);
        if (out_len < 8) return st::INVALID_PARAMETER;
        gp<u32>(out)[0] = need;
        gp<u32>(out)[1] = static_cast<u32>(points.size());
        info = 8;
        if (out_len < need) return st::BUFFER_OVERFLOW;
        u32 at = 8 + 24 * static_cast<u32>(points.size());
        for (size_t i = 0; i < points.size(); ++i) {
            u64 e = out + 8 + 24 * i;
            auto put = [&](u32 field, const void* data, size_t n) {
                *gp<u32>(e + field) = at;
                *gp<u16>(e + field + 4) = static_cast<u16>(n);
                std::memcpy(gp<void>(out + at), data, n);
                at += static_cast<u32>(n);
            };
            std::u16string dev = points[i].v->device;
            put(0, points[i].link.data(), points[i].link.size() * 2);
            put(8, &points[i].v->id, 4);
            put(16, dev.data(), dev.size() * 2);
        }
        info = need;
        return st::SUCCESS;
    }
    }
    PN_INFO("[file] mount manager request 0x%x not supported", code);
    return st::INVALID_DEVICE_REQUEST;
}

}  // namespace pn
