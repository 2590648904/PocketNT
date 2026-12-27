// Between a Windows Vulkan ICD (driver/vulkan) and the Android Vulkan daemon (pntvk):
// spawns the daemon, maps the shared memfd command ring, forwards dma_buf/memory file descriptors
// into guest memory, and provides futex wake/wait synchronization.
#include "vulkan.hpp"

#include <fcntl.h>
#include <linux/futex.h>
#include <linux/memfd.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <ctime>
#include <mutex>
#include <vector>

#include "../log.hpp"
#include "../spawn.hpp"
#include "../vm.hpp"

namespace pn::win32k {

using namespace ::pntvk;

namespace {

std::mutex g_vk_mu;
int g_vk_sock = -1;
Header* g_vk_header = nullptr;
u64 g_vk_ring_at = 0;

bool wait_vk_word(volatile u32* word, u32 seen, u32 ms) {
    timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += long(ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) {
        until.tv_nsec -= 1000000000;
        ++until.tv_sec;
    }
    while (*word == seen) {
        long r = syscall(SYS_futex, word, FUTEX_WAIT_BITSET, seen, &until, nullptr, FUTEX_BITSET_MATCH_ANY);
        if (r < 0 && errno == ETIMEDOUT) return *word != seen;
    }
    return true;
}

NTSTATUS vk_connect(Escape& e) {
    std::lock_guard lk(g_vk_mu);
    if (!g_vk_header) {
        if (!vulkan_available()) return st::NOT_SUPPORTED;
        int mem = static_cast<int>(syscall(SYS_memfd_create, "pntvk", MFD_CLOEXEC));
        if (mem < 0 || ftruncate(mem, kHeaderBytes + kRingSize) != 0) {
            if (mem >= 0) ::close(mem);
            return st::NO_MEMORY;
        }
        u64 base = 0;
        NTSTATUS s = AddressSpace::get().map_view(base, kHeaderBytes + kRingSize, MEM_MAPPED, PAGE_READWRITE, mem, 0, true, nullptr);
        if (!nt_success(s)) {
            ::close(mem);
            return s;
        }
        int sv[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) {
            ::close(mem);
            return st::INSUFFICIENT_RESOURCES;
        }
        int pid = spawn_vulkan({sv[1], mem, log_fd()});
        ::close(sv[1]);
        ::close(mem);
        if (pid < 0) {
            ::close(sv[0]);
            return st::UNSUCCESSFUL;
        }
        PN_INFO("[vulkan] daemon started, process %d", pid);
        g_vk_sock = sv[0];
        g_vk_ring_at = base;
        g_vk_header = reinterpret_cast<Header*>(base);
    }
    if (!wait_vk_word(&g_vk_header->ready, 0, 5000) || g_vk_header->lost) {
        logf("[vulkan] daemon did not start");
        return st::UNSUCCESSFUL;
    }
    e.p = g_vk_ring_at;
    return st::SUCCESS;
}

NTSTATUS vk_map_memory_fd(Escape& e) {
    std::lock_guard lk(g_vk_mu);
    struct MemRequest {
        u32 op;
        u32 flags;
        u64 size;
    } req{e.a, e.b, e.p};
    if (g_vk_sock < 0 || !req.size || send(g_vk_sock, &req, sizeof req, MSG_NOSIGNAL) != sizeof req) return st::UNSUCCESSFUL;
    u32 id = 0;
    std::vector<int> fds;
    if (recv_fds(g_vk_sock, &id, sizeof id, fds) != sizeof id || !id || fds.size() != 1) {
        for (int fd : fds) ::close(fd);
        return st::NO_MEMORY;
    }
    u64 base = 0;
    NTSTATUS s = AddressSpace::get().map_view(base, req.size, MEM_MAPPED, PAGE_READWRITE, fds[0], 0, true, nullptr);
    ::close(fds[0]);
    if (!nt_success(s)) return s;
    e.b = id;
    e.p = base;
    return st::SUCCESS;
}

}  // namespace

NTSTATUS vulkan_escape(Escape& e) {
    if (e.op == Escape::Connect) return vk_connect(e);
    if (!g_vk_header) return st::INVALID_PARAMETER;
    switch (e.op) {
    case Escape::MapMemoryFd: return vk_map_memory_fd(e);
    case Escape::Wake:
        syscall(SYS_futex, &g_vk_header->sleeping, FUTEX_WAKE, 1, nullptr, nullptr, 0);
        return st::SUCCESS;
    case Escape::Wait: {
        __atomic_fetch_add(&g_vk_header->waiting, 1, __ATOMIC_SEQ_CST);
        NTSTATUS s = st::SUCCESS;
        for (;;) {
            u32 seen = g_vk_header->completed;
            if (g_vk_header->lost) s = st::UNSUCCESSFUL;
            if (g_vk_header->lost || static_cast<i32>(seen - e.a) >= 0) break;
            if (!wait_vk_word(&g_vk_header->completed, seen, e.b)) {
                pollfd p{g_vk_sock, 0, 0};
                if (poll(&p, 1, 0) > 0 && (p.revents & (POLLHUP | POLLERR))) {
                    logf("[vulkan] daemon has ended");
                    g_vk_header->lost = 1;
                    continue;
                }
                s = st::TIMEOUT;
                break;
            }
        }
        __atomic_fetch_sub(&g_vk_header->waiting, 1, __ATOMIC_SEQ_CST);
        return s;
    }
    default:
        return st::INVALID_PARAMETER;
    }
}

}  // namespace pn::win32k
