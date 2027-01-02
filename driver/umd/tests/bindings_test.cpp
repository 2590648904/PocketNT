// Windows-only unit test of the real UMD setters, with an in-memory transport.
// Build from driver/umd: x86_64-w64-mingw32-g++ -std=c++17 -O2 tests/bindings_test.cpp -o bindings_test.exe
// Run bindings_test.exe on Windows. No GPU process or display device is used.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cassert>
#include <cstdlib>

#ifdef NDEBUG
#error This test requires assertions.
#endif

#include "../main.cpp"

namespace {
Header test_header{};
alignas(8) u8 ring[kRingSize];
HRESULT reported = S_OK;

void WINAPI on_error(Handle, HRESULT e) { reported = e; }

struct Fixture {
    Client c = *Client::get();
    void* callbacks[1] = {fn(on_error)};
    Device d{};
    Handle h{&d};
    Fixture() {
        test_header = {};
        reported = S_OK;
        d.client = &c;
        d.callbacks = callbacks;
    }
    u32 head() { c.wake(); return test_header.head; }
};

// Check complete packet sizes and suppress only identical effective windows.
template <typename F>
const BindCmd& once(Fixture& f, u32 extra, F bind) {
    const u32 at = f.head(), bytes = (sizeof(BindCmd) + extra + 7) & ~7u;
    bind();
    assert(reported == S_OK && f.head() == at + bytes);
    const auto& k = *reinterpret_cast<const BindCmd*>(ring + at);
    assert(k.op == Op::Constants && k.size == bytes);
    const u32 end = f.head();
    bind();
    assert(reported == S_OK && f.head() == end);
    return k;
}

template <typename F>
void window(Fixture& f, F bind, u32 id, u32 offset, u32 length) {
    const auto& k = once(f, 12, bind);
    assert(k.stage == PS && k.start == 7 && k.count == 1 && k.parts == 2);
    const auto* p = reinterpret_cast<const u32*>(&k + 1);
    assert(p[0] == id && p[1] == offset && p[2] == length);
}

void test_constant_windows() {
    Fixture f;
    Resource r{};
    r.buffer = true, r.id = 5, r.bytes = 131072;
    Handle buffer{&r};
    UINT first = 2, count = 3;
    auto bind = [&] { set_constants<PS>(f.h, 7, 1, &buffer, &first, &count); };
    window(f, bind, r.id, 32, 48);
    count = 2;  // A length-only change must rebind.
    window(f, bind, r.id, 32, 32);
    first = 8191, count = 16;
    window(f, bind, r.id, 131056, 16);
    first = 8192;
    window(f, bind, 0, 0, 0);
    const u32 empty = f.head();
    first = 0x10000000;  // first * 16 must not wrap in 32 bits.
    bind();
    assert(f.head() == empty);
    first = 0, count = 0;
    bind();
    assert(f.head() == empty);

    auto plain = [&] { set_constants0<PS>(f.h, 7, 1, &buffer); };
    const auto& legacy = once(f, 4, plain);
    assert(legacy.stage == PS && legacy.start == 7 && legacy.count == 1 && !legacy.parts);
    assert(*reinterpret_cast<const u32*>(&legacy + 1) == r.id);
    count = 4096;
    const u32 full = f.head();
    bind();
    count = ~0u;
    bind();
    assert(f.head() == full);  // The legacy and ranged full windows share a cache.
    count = 1;
    window(f, bind, r.id, 0, 16);
    // Returning to the legacy DDI restores the full window.
    once(f, 4, plain);
    count = 0;
    window(f, bind, 0, 0, 0);
    count = 1;
    window(f, bind, r.id, 0, 16);
    first = 1;
    window(f, [&] { set_constants<PS>(f.h, 7, 1, &buffer, &first, nullptr); }, r.id, 16, 65536);
    count = 2;
    window(f, [&] { set_constants<PS>(f.h, 7, 1, &buffer, nullptr, &count); }, r.id, 0, 32);
    buffer = {};
    window(f, bind, 0, 0, 0);
    const u32 null_at = f.head();
    plain();
    assert(f.head() == null_at);  // Null bindings have the same zero window in both DDIs.
}

void test_first_null_and_resource_end() {
    Fixture f;
    Handle buffer{};
    auto plain = [&] { set_constants0<PS>(f.h, 7, 1, &buffer); };
    const auto& null = once(f, 4, plain);
    assert(!*reinterpret_cast<const u32*>(&null + 1));
    f.d.reset_cached_state();
    UINT first = 0, count = 1;
    auto bind = [&] { set_constants<PS>(f.h, 7, 1, &buffer, &first, &count); };
    window(f, bind, 0, 0, 0);
    Resource r{};
    r.buffer = true, r.id = 9, r.bytes = 64;
    buffer = {&r};
    count = 4096;
    window(f, bind, r.id, 0, 64);
    first = 3;
    window(f, bind, r.id, 48, 16);
    first = 4;
    window(f, bind, 0, 0, 0);
    first = 0, r.bytes = 0;
    const u32 at = f.head();
    bind();
    assert(f.head() == at);
    r.bytes = 64, r.id = 0;
    bind();
    assert(f.head() == at);
}

void test_trimming_and_reuse() {
    Fixture f;
    Resource resources[3]{};
    Handle buffers[3];
    UINT first[] = {0, 1, 2}, count[] = {16, 16, 16};
    for (UINT i = 0; i < 3; ++i) {
        resources[i].buffer = true, resources[i].bytes = 4096;
        resources[i].id = f.c.new_id(Buffers);
        buffers[i] = {resources + i};
    }
    auto bind = [&] { set_constants<VS>(f.h, 4, 3, buffers, first, count); };
    once(f, 36, bind);
    count[1] = 8;
    const auto& middle = once(f, 12, bind);
    assert(middle.stage == VS && middle.start == 5 && middle.count == 1 && middle.parts == 2);
    const auto* p = reinterpret_cast<const u32*>(&middle + 1);
    assert(p[0] == resources[1].id && p[1] == 16 && p[2] == 128);
    const u32 id = resources[1].id;
    destroy_resource(f.h, buffers[1]);
    resources[1].id = f.c.new_id(Buffers);
    assert(resources[1].id == id);
    const auto& reused = once(f, 12, bind);
    assert(reused.start == 5 && reused.count == 1 && reused.parts == 2);
    const auto* q = reinterpret_cast<const u32*>(&reused + 1);
    assert(q[0] == id && q[1] == 16 && q[2] == 128);
    // The same slot of another stage has independent validity.
    const auto& ps = once(f, 36, [&] { set_constants<PS>(f.h, 4, 3, buffers, first, count); });
    assert(ps.stage == PS && ps.start == 4 && ps.count == 3);
}

void test_slot_bounds() {
    Fixture f;
    const u32 at = f.head();
    set_constants<PS>(f.h, 16, 0, nullptr, nullptr, nullptr);
    set_constants<PS>(f.h, 16, 1, nullptr, nullptr, nullptr);
    assert(reported == S_OK && f.head() == at);
    // Preserve 0.6.5's clipping at slot 16 without reading a second input.
    Resource r{};
    r.id = 6, r.bytes = 64;
    Handle buffer{&r};
    UINT first = 0, count = 1;
    const auto& last = once(f, 12, [&] { set_constants<PS>(f.h, 15, 2, &buffer, &first, &count); });
    assert(last.start == 15 && last.count == 1);
    const u32 before = f.head();
    set_constants<PS>(f.h, 0, 1, nullptr, nullptr, nullptr);
    assert(reported == E_INVALIDARG && f.head() == before);
}

void test_context_rebind() {
    Fixture f;
    Resource r{};
    r.id = 1, r.bytes = 256;
    Handle buffer{&r};
    UINT first = 0, count = 2;
    auto bind = [&](Handle h) { set_constants<CS>(h, 1, 1, &buffer, &first, &count); };
    f.d.context = 1;
    bind(f.h);
    const u32 at = f.head();
    bind(f.h);
    assert(f.head() == at);
    Device other{};
    other.client = &f.c, other.context = 2, other.callbacks = f.callbacks;
    bind({&other});
    const u32 back = f.head();
    bind(f.h);
    const auto& context = *reinterpret_cast<const ContextCmd*>(ring + back);
    const auto& k = *reinterpret_cast<const BindCmd*>(ring + back + sizeof(ContextCmd));
    assert(context.op == Op::Context && context.id == 1);
    assert(k.op == Op::Constants && k.stage == CS && k.parts == 2);
    assert(f.head() == back + sizeof(ContextCmd) + ((sizeof(BindCmd) + 12 + 7) & ~7u));
}
}  // namespace

// Only the transport and allocator are replaced. The setters, cache invalidation,
// packet layouts, context switching and resource destruction come from main.cpp.
Client* Client::get() {
    static Client c;
    c.header_ = &test_header;
    c.ring_ = ring;
    return &c;
}
void* Client::reserve(u32 size) {
    assert(size && !(size & 7) && head_ + size <= kRingSize);
    pending_ = size;
    return ring_ + head_;
}
void Client::push() { head_ += pending_; pending_ = 0; }
void Client::wake() { header_->head = head_; }
u32 Client::new_id(int table) {
    auto& t = ids_[table];
    if (t.free.empty()) return t.next++;
    const u32 id = t.free.back();
    t.free.pop_back();
    return id;
}
void Client::give(const Slice& s) { assert(!s); }
Slice Client::take(u32, gpu::ArenaKind) { std::abort(); }
u32 Client::flush(bool) { std::abort(); }
bool Client::wait(u32) { std::abort(); }
bool Client::escape(u32, u32, u32&, u64&) { std::abort(); }
void say(const char*, ...) { std::abort(); }

int main() {
    test_constant_windows();
    test_first_null_and_resource_end();
    test_trimming_and_reuse();
    test_slot_bounds();
    test_context_rebind();
}
