// Standalone regression source using the real kernel wait/escape/futex code.
// Build separately with C++20, -pthread -ffunction-sections -fdata-sections
// and -Wl,--gc-sections; no Windows session or GPU process is started.
#include <atomic>
#include <cassert>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <thread>

#ifdef NDEBUG
#error This test requires assertions.
#endif

#include "../../kernel/src/win32k/gpu.cpp"

// Escape branches other than Wait must never use the session in these cases.
namespace pn {
int g_verbose = 0;
void logf(const char*, ...) {}
bool log_details() { return false; }
int log_fd() { std::abort(); }
int spawn_gpu(const std::vector<int>&) { std::abort(); }
const HostGpuInfo& host_gpu_info() { std::abort(); }
ssize_t recv_fds(int, void*, size_t, std::vector<int>&) { std::abort(); }
u64 interrupt_time_100ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 100;
}
AddressSpace& AddressSpace::get() { std::abort(); }
NTSTATUS AddressSpace::map_view(u64&, u64, u32, u32, int, u64, bool, std::shared_ptr<Section>, u64, u64, u64) { std::abort(); }
namespace win32k {
u32 current_pid() { return 1; }
u32 frames_shown(u32) { std::abort(); }
void gpu_stats_add_memory(u32, u64, u64, u64) { std::abort(); }
void gpu_stats_add_time(u32, u32, u64) {}
namespace dxgk {
bool shared_known(u32) { std::abort(); }
u64 crossing_of(u32) { std::abort(); }
}
}
}

using namespace pn;
using namespace pn::win32k;
using namespace std::chrono_literals;

static void await_test(const auto& ready) {
    const auto until = std::chrono::steady_clock::now() + 2s;
    while (!ready()) {
        assert(std::chrono::steady_clock::now() < until);
        std::this_thread::sleep_for(1ms);
    }
}

static void check_wait_state() {
    assert(!g_header && !gpu_wait(5));
    Header h{.completed = 5, .submitted = 5};
    g_header = &h;
    assert(gpu_wait(5));
    h.lost = 1;
    // The completed counter can advance on loss; this is still a failed wait.
    assert(gpu_done(5) && !gpu_wait(5));
    const DirectFrame frame{5, 7, 1, {2, 64}, 16, 4, 4};
    g_direct_last = frame.swap_id;
    assert(!gpu_direct_read(frame));
    assert(!h.direct_want && !h.direct_read.serial);
    g_header = nullptr;
}

static void check_direct_read(bool fail, bool advance_on_loss, bool replaced) {
    Header h{.completed = 3, .submitted = 5};
    g_header = &h;
    const DirectFrame frame{5, 7, 1, {2, 64}, 16, 4, 4};
    g_direct_last = frame.swap_id + unsigned(replaced);
    std::atomic<bool> finished{false};
    bool result = false;
    std::thread reader([&] {
        result = gpu_direct_read(frame);
        finished.store(true, std::memory_order_release);
    });
    await_test([&] {
        return __atomic_load_n(&h.waiting, __ATOMIC_ACQUIRE) ||
               __atomic_load_n(&h.direct_want, __ATOMIC_ACQUIRE) || finished.load(std::memory_order_acquire);
    });
    assert(__atomic_load_n(&h.waiting, __ATOMIC_ACQUIRE));
    // Also cross one 1000 ms Escape::Wait timeout in the success case: a
    // STATUS_TIMEOUT is NT_SUCCESS and must retry without publishing early.
    const auto delay = std::chrono::steady_clock::now() + (!fail && !replaced ? 1100ms : 25ms);
    do {
        assert(!__atomic_load_n(&h.direct_want, __ATOMIC_ACQUIRE));
        assert(!finished.load(std::memory_order_acquire));
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < delay);
    assert(!h.direct_read.serial && !h.direct_read.swap_id);

    if (fail) __atomic_store_n(&h.lost, 1, __ATOMIC_RELEASE);
    if (!fail || advance_on_loss) __atomic_store_n(&h.completed, frame.serial, __ATOMIC_RELEASE);
    syscall(SYS_futex, &h.completed, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
    if (!fail && !replaced) {
        await_test([&] {
            return __atomic_load_n(&h.direct_want, __ATOMIC_ACQUIRE) || finished.load(std::memory_order_acquire);
        });
        const u32 want = __atomic_load_n(&h.direct_want, __ATOMIC_ACQUIRE);
        assert(want == 1 && !finished.load(std::memory_order_acquire));
        assert(__atomic_load_n(&h.completed, __ATOMIC_ACQUIRE) == frame.serial);
        assert(std::memcmp(&h.direct_read, &frame, sizeof frame) == 0);
        __atomic_store_n(&h.direct_have, want, __ATOMIC_RELEASE);
        syscall(SYS_futex, &h.direct_have, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
    }
    await_test([&] { return finished.load(std::memory_order_acquire); });
    reader.join();
    assert(result == (!fail && !replaced));
    assert(!__atomic_load_n(&h.waiting, __ATOMIC_ACQUIRE));
    if (fail || replaced) {
        assert(!h.direct_want && !h.direct_have && !h.direct_read.serial);
        assert(!gpu_direct_read(frame) && !h.direct_want);
    }
    g_header = nullptr;
}

int main() {
    assert(!remote());
    assert(nt_success(st::TIMEOUT));
    check_wait_state();
    check_direct_read(false, false, false);
    check_direct_read(true, false, false);
    check_direct_read(true, true, false);
    check_direct_read(false, false, true);
}
