// Byte-range locks on files. The host's open-file-description locks do the work, so they hold
// between processes; they are advisory, unlike Windows': reads and writes do not check them.
#include <errno.h>
#include <fcntl.h>
#include <time.h>

#include "../file.hpp"
#include "../ke.hpp"
#include "../syscall.hpp"

namespace pn {

namespace {

constexpr NTSTATUS kNotGranted = 0xC0000055, kNotLocked = 0xC000007E, kInvalidRange = 0xC00001A1;

// Host offsets are signed: programs do lock ranges near 2^64, which all end up at the last bytes.
bool host_range(u64 at, u64 len, struct flock& l) {
    constexpr u64 kMax = 0x7FFFFFFFFFFFFFFEull;
    if (len && at + (len - 1) < at) return false;
    l.l_whence = SEEK_SET;
    l.l_start = static_cast<off_t>(std::min(at, kMax));
    l.l_len = static_cast<off_t>(std::min(len, kMax - static_cast<u64>(l.l_start) + 1));
    return true;
}

int set_lock(int fd, struct flock l) {
    int r;
    do r = fcntl(fd, F_OFD_SETLK, &l); while (r < 0 && errno == EINTR);
    if (r < 0 && errno == EBADF && l.l_type == F_WRLCK) {  // opened for reading only
        l.l_type = F_RDLCK;
        r = fcntl(fd, F_OFD_SETLK, &l);
    }
    return r;
}

}  // namespace

// NtLockFile(file, event, apc, context, IOSB*, offset*, length*, key, failImmediately, exclusive)
NTSYS(NtLockFile) {
    NTSTATUS s;
    auto f = ref_as<File>(c.arg(0), ObjType::File, s);
    if (!f) return s;
    if (f->dev != Device::Disk || f->directory || !c.arg(5) || !c.arg(6)) return st::INVALID_PARAMETER;
    u64 at = *gp<u64>(c.arg(5)), len = *gp<u64>(c.arg(6));
    bool at_once = c.flag(8), exclusive = c.flag(9);
    struct flock l = {};
    if (!host_range(at, len, l)) return kInvalidRange;
    l.l_type = exclusive ? F_WRLCK : F_RDLCK;
    for (u32 wait_ms = 1;; wait_ms = std::min(wait_ms * 2, 20u)) {
        {
            std::lock_guard lk(f->mu);
            bool clash = false;  // the host lets one handle lock over its own locks, Windows does not
            for (auto& r : f->locks)
                if (len && r.len && (exclusive || r.exclusive) && at <= r.at + (r.len - 1) && r.at <= at + (len - 1))
                    clash = true;
            if (!clash && (!len || set_lock(f->fd, l) == 0)) {
                f->locks.push_back({at, len, exclusive});
                break;
            }
            if (!clash && errno != EAGAIN && errno != EACCES) return errno_status(errno);
        }
        if (at_once) return kNotGranted;
        timespec ts{0, long(wait_ms) * 1000000};
        nanosleep(&ts, nullptr);
    }
    complete_io(c, c.arg(1), c.arg(4), st::SUCCESS, 0);
    return st::SUCCESS;
}

// NtUnlockFile(file, IOSB*, offset*, length*, key)
NTSYS(NtUnlockFile) {
    NTSTATUS s;
    auto f = ref_as<File>(c.arg(0), ObjType::File, s);
    if (!f) return s;
    if (!c.arg(2) || !c.arg(3)) return st::INVALID_PARAMETER;
    u64 at = *gp<u64>(c.arg(2)), len = *gp<u64>(c.arg(3));
    std::lock_guard lk(f->mu);
    auto it = std::find_if(f->locks.begin(), f->locks.end(), [&](auto& r) { return r.at == at && r.len == len; });
    if (it == f->locks.end()) return kNotLocked;
    f->locks.erase(it);
    struct flock l = {};
    if (len && host_range(at, len, l)) {
        l.l_type = F_UNLCK;
        set_lock(f->fd, l);
        // Shared locks of this handle that overlap the range still hold.
        for (auto& r : f->locks) {
            if (!r.len || at > r.at + (r.len - 1) || r.at > at + (len - 1)) continue;
            host_range(r.at, r.len, l);
            l.l_type = r.exclusive ? F_WRLCK : F_RDLCK;
            set_lock(f->fd, l);
        }
    }
    put_iosb(c.arg(1), st::SUCCESS, 0);
    return st::SUCCESS;
}

}  // namespace pn
