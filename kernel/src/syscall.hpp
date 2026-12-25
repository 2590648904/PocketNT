// System call registration and dispatch.
//
// Handlers register by their exported Nt* name. At startup the kernel reads the `svc`
// immediate of each Nt* stub exported by ntdll.dll (and later win32u.dll) to learn the
// service numbers of the Windows build it runs, so no build-specific number is hardcoded.
#pragma once
#include "thread.hpp"

namespace pn {

// The result goes to x0 whole: win32k services return 64-bit values (LRESULTs, handles).
using Handler = u64 (*)(Call&);

struct SyscallRegistration {
    SyscallRegistration(const char* name, Handler h);
};

// Binds every Nt* export of a loaded image that is a system call stub.
void bind_syscalls(u64 image_base, const char* image_name);
void dispatch_syscall(u32 ssn, Call& c);
void log_recent_syscalls(u32 count);  // the last ones, kept at -v and above
const char* syscall_name(u32 ssn);

#define NTSYS(Name)                                                     \
    static ::pn::u64 sys_##Name(::pn::Call& c);                         \
    static ::pn::SyscallRegistration reg_##Name(#Name, sys_##Name);     \
    static ::pn::u64 sys_##Name([[maybe_unused]] ::pn::Call& c)

// Guest pointer helpers used by handlers.
template <typename T>
inline T* out_ptr(u64 p) { return p ? reinterpret_cast<T*>(p) : nullptr; }
inline void put_iosb(u64 iosb, NTSTATUS s, u64 info) {
    if (!iosb) return;
    auto* io = reinterpret_cast<IoStatusBlock*>(iosb);
    io->Status = s;
    io->Information = info;
}
// The full NT path named by an OBJECT_ATTRIBUTES, with RootDirectory resolved.
NTSTATUS object_path(u64 attrs, std::u16string& out);
void ensure_namespace();  // the kernel's own directories and objects (nt/system.cpp)
// Looks at objects as NtWaitForMultipleObjects does, without waiting: st::TIMEOUT when not signaled.
NTSTATUS poll_objects(Call& c, const u64* handles, u32 n, bool all, bool alertable);
// Creates the CSR shared section and API port in the object namespace.
void csr_init();

}  // namespace pn
