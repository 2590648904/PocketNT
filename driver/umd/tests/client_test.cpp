// Standalone Windows regression source for the real UMD client allocator.
// From driver/umd with a Windows SDK/MinGW toolchain:
// c++ -std=c++17 -O2 tests/client_test.cpp -lntdll -o client_test.exe
// Only the escape callback is replaced; no graphics device is created.
#define NOMINMAX
#include <windows.h>
#include <cassert>
#include <cstddef>
#include <cstdarg>

#ifdef NDEBUG
#error This test requires assertions.
#endif

static FARPROC WINAPI test_get_proc_address(HMODULE, LPCSTR);
#define GetProcAddress test_get_proc_address
#include "../client.cpp"
#undef GetProcAddress

namespace {
using namespace gpu;
constexpr u32 MiB = 1u << 20, kRequest = 65536;
struct Shared {
    Header h;
    u8 gap[kHeader - sizeof(Header)];
    u8 ring[kRingSize];
} shared;
static_assert(offsetof(Shared, ring) == kHeader);
Header& hdr = shared.h;
u32 arenas, rejected, waits;
bool reject_arenas, reject_wait, lose_on_wait;
u8 arena_address;  // tests inspect ranges without reading/writing their storage

LONG WINAPI fake_escape(const KmtEscape* k) {
    auto& e = *static_cast<Escape*>(k->data);
    switch (e.op) {
    case Escape::Connect: e.p = uintptr_t(&shared); e.b = 1; break;
    case Escape::AddArena:
        if (reject_arenas) {
            ++rejected;
            return -1;
        }
        e.b = ++arenas;
        e.p = uintptr_t(&arena_address);
        break;
    case Escape::Wake: hdr.tail = hdr.head; break;
    case Escape::Wait:
        ++waits;
        assert(int(e.a - hdr.completed) > 0 && int(hdr.submitted - e.a) >= 0);
        if (lose_on_wait) hdr.lost = 1, hdr.completed = e.a;
        if (reject_wait || lose_on_wait) return -1;
        hdr.completed = e.a;
        break;
    default: assert(false);
    }
    return 0;
}

Slice exhaust_pool(Client& c, ArenaKind kind, u32 bytes) {
    const Slice donor = c.take(bytes, kind);
    assert(donor && !donor.offset && donor.size == bytes && donor.kind == kind);
    if (bytes == 32 * MiB) {
        const Slice live = c.take(32 * MiB - kArenaTail, kind);
        assert(live.arena == donor.arena && live.offset == bytes && live.size == 32 * MiB - kArenaTail);
    } else {
        assert(bytes == 4 * MiB);
        for (u32 i = 1; i < 15; ++i) {
            const Slice live = c.take(bytes, kind);
            assert(live.arena == donor.arena && live.offset == i * bytes);
        }
        u32 offset = 60 * MiB;
        for (u32 size = 2 * MiB; size >= kArenaTail; size /= 2) {
            const Slice live = c.take(size, kind);
            assert(live.arena == donor.arena && live.offset == offset && live.size == size);
            offset += size;
        }
        assert(offset == 64 * MiB - kArenaTail);
    }
    assert(arenas == 1 && !waits);
    return donor;
}

void test_reuse(Client c, ArenaKind kind, u32 bytes) {
    const Slice donor = exhaust_pool(c, kind, bytes);
    c.give(donor);
    reject_arenas = true;
    // A give in the open submission must not enter the free lists.
    assert(!c.take(kRequest, kind) && rejected == 1 && !waits);
    const u32 serial = c.flush();
    // An unfinished donor is not reusable, even in the right pool.
    assert(!c.take(kRequest, kind) && rejected == 2 && !waits);
    hdr.completed = serial;
    const auto other = kind == Upload ? Readback : Upload;
    assert(!c.take(kRequest, other) && rejected == 3);
    // Every byte of the retired block must be returned once, including all
    // split buddies or the remainder left in the big-range list.
    for (u32 offset = 0; offset < bytes; offset += kRequest) {
        const Slice s = c.take(kRequest, kind);
        assert(s && s.arena == donor.arena && s.kind == kind);
        assert(s.offset == donor.offset + offset && s.size == kRequest);
        assert(arenas == 1 && rejected == 3 && !waits && hdr.completed == serial);
    }
    assert(!c.take(kRequest, kind) && rejected == 4);
}

void test_mixed(Client c, ArenaKind kind) {
    const Slice donor = exhaust_pool(c, kind, 32 * MiB);
    c.give(donor);
    hdr.completed = c.flush();
    reject_arenas = true;
    u32 offset = 0;
    auto take = [&](u32 size) {
        const Slice s = c.take(size, kind);
        assert(s && s.arena == donor.arena && s.kind == kind);
        assert(s.offset == offset && s.size == size);
        offset += size;
        assert(offset <= donor.size && !(s.offset & 255));
    };
    take(256);
    take(8 * MiB);
    for (u32 size = 16 * MiB; size >= 256; size /= 2)
        if (size <= donor.size - offset) take(size);
    assert(offset == donor.size && arenas == 1 && !rejected && !waits);
    assert(!c.take(256, kind) && rejected == 1);
}

void test_after_wait(Client c, ArenaKind kind, u32 bytes, bool fail) {
    const Slice donor = exhaust_pool(c, kind, bytes);
    c.give(donor);
    const u32 serial = c.flush();
    const Slice pressure = c.take(257 * MiB, kind == Upload ? Readback : Upload);
    assert(pressure);
    c.give(pressure);
    reject_arenas = true;
    reject_wait = fail;
    hdr.sleeping = 1;
    const Slice s = c.take(kRequest, kind);
    assert(waits == 1 && arenas == 2 && !rejected);
    if (fail) {
        assert(!s && !hdr.lost && hdr.completed != serial);
        reject_wait = false;
        hdr.completed = serial;
        const Slice again = c.take(kRequest, kind);
        assert(again && again.arena == donor.arena && again.offset == donor.offset);
    } else {
        assert(s && s.arena == donor.arena && s.offset == donor.offset && s.size == kRequest);
        assert(s.kind == kind && hdr.completed == serial && hdr.submitted == serial);
    }
}

void test_bump(Client c, ArenaKind kind) {
    const Slice donor = c.take(4 * MiB, kind);
    c.give(donor);
    hdr.completed = c.flush();
    const Slice next = c.take(kRequest, kind);
    assert(next.arena == donor.arena && next.offset == 4 * MiB);
    assert(arenas == 1 && !waits);  // keep the existing bump preference
}

void test_big_after_wait(Client c, ArenaKind kind, bool fail, bool retired) {
    const Slice donor = exhaust_pool(c, kind, 32 * MiB);
    c.give(donor);
    const u32 serial = c.flush();
    const Slice pressure = c.take(257 * MiB, kind == Upload ? Readback : Upload);
    assert(pressure);
    c.give(pressure);
    if (retired) hdr.completed = serial;
    reject_arenas = true;
    reject_wait = fail;
    hdr.sleeping = 1;
    const Slice s = c.take(8 * MiB, kind);
    assert(arenas == 2 && !rejected && waits == unsigned(!retired));
    if (fail) {
        assert(!s && !hdr.lost && hdr.completed != serial);
    } else {
        assert(s && s.arena == donor.arena && s.offset == donor.offset && s.size == 8 * MiB);
        assert(s.kind == kind && hdr.completed == serial && hdr.submitted == serial);
    }
}

void test_lost(Client c, ArenaKind kind, u32 bytes) {
    const Slice donor = exhaust_pool(c, kind, bytes);
    c.give(donor);
    hdr.completed = c.flush();
    assert(c.take(kRequest, kind));  // leave reclaimed buckets/a big range
    hdr.lost = 1;
    hdr.completed = c.serial();
    reject_arenas = true;
    assert(!c.take(kRequest, kind) && !c.take(8 * MiB, kind));
    assert(!c.take(kRequest, kind == Upload ? Readback : Upload));
    assert(!c.wait(hdr.completed) && arenas == 1 && !rejected && !waits);
}

void test_wait_loss(Client c) {
    const u32 serial = c.flush();
    lose_on_wait = true;
    hdr.sleeping = 1;
    assert(!c.wait(serial) && waits == 1 && hdr.completed == serial && hdr.lost);
    assert(!c.wait(serial) && waits == 1);
}
}  // namespace

static FARPROC WINAPI test_get_proc_address(HMODULE, LPCSTR) {
    return reinterpret_cast<FARPROC>(fake_escape);
}

int main() {
    Client* connected = Client::get();
    assert(connected);
    const Client empty = *connected;
    const Header initial = hdr;
    auto reset = [&] {
        hdr = initial;
        arenas = rejected = waits = 0;
        reject_arenas = reject_wait = lose_on_wait = false;
    };
    for (ArenaKind kind : {Upload, Readback}) {
        for (u32 bytes : {4 * MiB, 32 * MiB}) {
            test_reuse(empty, kind, bytes);
            reset();
            test_after_wait(empty, kind, bytes, false);
            reset();
            test_after_wait(empty, kind, bytes, true);
            reset();
            test_lost(empty, kind, bytes);
            reset();
        }
        test_mixed(empty, kind);
        reset();
        test_bump(empty, kind);
        reset();
        test_big_after_wait(empty, kind, false, false);
        reset();
        test_big_after_wait(empty, kind, true, false);
        reset();
        test_big_after_wait(empty, kind, false, true);
        reset();
    }
    test_wait_loss(empty);
}
