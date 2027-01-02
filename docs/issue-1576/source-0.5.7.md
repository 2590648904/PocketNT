# Relevant source from the modified 0.5.7 build

These are excerpts for review. Line numbers refer to the working 0.5.7 snapshot. They depend on other parts of that snapshot. See [the investigation](README.md) for v0.6.5 and earlier public equivalents. The constant-window tests below were added after the version in PR #1000.

## `driver/gpu/server.cpp` · 423–427

```cpp
    // Keep advertised bounds checks. Out-of-range D3D loads must not
    // terminate the GPU queue, even for missing vertices and edge groups.
    if (tell) log("[gpu] robust buffers %u/%u, images %u/%u", f.features.robustBufferAccess,
                  robust.robustBufferAccess2, v13.robustImageAccess, robust.robustImageAccess2);
    f.features.pipelineStatisticsQuery = VK_FALSE;
```

## `driver/gpu/server.cpp` · 488–488

```cpp
    dxbc::robust_images(new_api && v13.robustImageAccess, robust.robustImageAccess2, g_no_4444);
```

## `driver/gpu/dxbc.cpp` · 1785–1797

```cpp
    // An out-of-view read returns zero and a write has no effect. A select after the access
    // would still issue it. The body may itself end in a merge (e.g. a split buffer view).
    template<class Emit>
    u32 guarded(u32 in, u32 result_type, Emit emit) {
        const u32 before = m_.current_label(), yes = m_.id(), merge = m_.id();
        m_.put(OpSelectionMerge, {merge, 0});
        m_.put(OpBranchConditional, {in, yes, merge});
        m_.label(yes);
        u32 value = emit(), after = m_.current_label();
        m_.put(OpBranch, {merge});
        m_.label(merge);
        return result_type ? m_.op(OpPhi, result_type, {value, after, m_.null(result_type), before}) : 0;
    }
```

## `driver/gpu/dxbc.cpp` · 1871–1893

```cpp
    u32 valid_mip(Resource& r, u32 img, u32 lod) {
        return m_.op(OpULessThan, m_.bool_(), {lod, image_levels(r, img)});
    }
    static u32 size_components(Dim d) { return d == Cube ? 2 : d == CubeArray ? 3 : coords(d); }
    u32 image_size(Resource& r, u32 img, u32 lod = 0) {
        auto& q = r.queries;
        if (q.size && q.lod == lod) return q.size;  // SPIR-V id, not the source register
        m_.cap(50);
        u32 t = m_.sint(size_components(r.dim));
        q.lod = lod;
        if (!lod) return q.size = m_.op(OpImageQuerySize, t, {img});
        // OpImageQuerySizeLod itself needs a valid level even with robustImageAccess2.
        auto query = [&] { return m_.op(OpImageQuerySizeLod, t, {img, lod}); };
        return q.size = lod == m_.ci(0) ? query() : guarded(valid_mip(r, img, lod), t, query);
    }
    // Integer loads and UAV accesses include the array layer. Unsigned comparisons also reject
    // negative coordinates. Filtered samples use the sampler's addressing modes instead.
    u32 in_image(Resource& r, u32 img, u32 xy, u32 lod = 0) {
        u32 n = coords(r.dim);
        u32 size = image_size(r, img, lod);
        u32 in = m_.op(OpULessThan, m_.bool_(n), {xy, size});
        return n > 1 ? m_.op(OpAll, m_.bool_(), {in}) : in;
    }
```

## `driver/gpu/dxbc.cpp` · 1909–1938

```cpp
    u32 load_image(Resource& r, const Operand& to, const Operand& res, u32 img, u32 xy, u32 lod = 0, u32 sample = 0) {
        u32 t = type(r.t, 4), in = 0;
        bool uav = res.type == UNORDERED_ACCESS_VIEW;
        // A robust read may return one in alpha. The 4444 fallback can map it to blue.
        const u32 may_be_one = !uav && r.t == F && g_alpha_to_blue ? 0xC : 0x8;
        // Vulkan allows a read to forward an earlier out-of-bounds write in this invocation.
        // SRVs cannot overlap a writable view. Keep UAV reads guarded across slots and calls
        // when typed stores are possible. Image atomics always have their own guard.
        if (!robust_image(r) || (read_mask(to, res) & may_be_one) || (uav && typed_stores_)) {
            in = in_image(r, img, xy, lod);
        } else if (lod && !g_robust_mips && lod != m_.ci(0)) {
            in = valid_mip(r, img, lod);
        }
        // An invalid sample alone can give undefined results even with robust coordinates.
        if (sample && sample != m_.ci(0)) {
            u32 samples = image_samples(r, img);
            u32 valid = m_.op(OpULessThan, m_.bool_(), {sample, samples});
            in = in ? m_.op(OpLogicalAnd, m_.bool_(), {in, valid}) : valid;
        }
        auto load = [&] {
            if (uav) return m_.op(OpImageRead, t, {img, xy});
            return m_.op(OpImageFetch, t, {img, xy, sample ? 64u : 2u, sample ? sample : lod});
        };
        // With coordinate robustness and a known valid mip the fetch is safe
        // for every lane. Mask the entire result, including a synthesized alpha,
        // without splitting the block shared with later texture samples.
        if (in && !uav && !sample && lod == m_.ci(0) && robust_image(r))
            return m_.op(OpSelect, t, {select_condition(in, 4), load(), m_.null(t)});
        return in ? guarded(in, t, load) : load();
    }
```

## `driver/gpu/dxbc.cpp` · 2033–2049

```cpp
            if (r.dim == Buffer) {
                u32 t = type(r.t, 4);
                u32 prefix = prefix_of(res, r), end = texel_count(r, prefix);
                u32 in = m_.op(OpULessThan, m_.bool_(), {as(xy, I, U, 1), end});
                v = guarded(in, t, [&] {
                    u32 at = prefix ? m_.op(OpIAdd, m_.sint(), {xy, m_.ci(prefix)}) : xy;
                    return r.parts > 1 ? fetch_part(r, at) : m_.op(OpImageFetch, t, {image(r), at});
                });
            } else {
                u32 img = image(r), lod = 0, sample = 0;
                if (op == LD) {
                    // Use the same integer constant (and bounds checks) as a literal LOD.
                    auto bits = immediate(at, 3);
                    lod = bits ? number(*bits, I) : src(at, 8, I);
                } else sample = scalar(operand(), I);
                v = load_image(r, to, res, img, xy, lod, sample);
            }
```

## `driver/gpu/dxbc.cpp` · 2161–2205

```cpp
    // Whole structures, or words for a raw buffer. The descriptor length stays
    // fixed even when a store or an atomic changes the data in the buffer.
    u32 buffer_count(Resource& r) {
        if (r.queries.count) return r.queries.count;
        u32 n = r.shared_words ? m_.cu(r.shared_words) : m_.op(OpArrayLength, m_.uint(), {r.var, 0});
        u32 step = r.stride / 4;
        if (step > 1) {
            if (step & (step - 1)) n = m_.op(OpUDiv, m_.uint(), {n, m_.cu(step)});
            else n = m_.op(OpShiftRightLogical, m_.uint(), {n, m_.cu(__builtin_ctz(step))});
        }
        return r.queries.count = n;
    }

    // Raw accesses may straddle the end of the view, so test each addressed word. For a
    // structure, test the element before multiplying (a large index could wrap to zero)
    // and the largest field offset once for the whole instruction.
    template<class Emit>
    u32 access_words(Resource& r, u32 element, u32 offset, const std::vector<u32>& lanes, bool read, Emit emit) {
        if (lanes.empty() || bool(element) != bool(r.stride) || r.stride % 4) fail("invalid buffer access");
        u32 n = buffer_count(r);
        u32 field = m_.op(OpShiftRightLogical, m_.uint(), {offset, m_.cu(2)});
        auto access = [&](u32 first) {
            std::vector<u32> values;
            for (u32 i = 0; i < lanes.size(); ++i) {
                u32 at = plus(first, lanes[i]);
                auto one = [&] {
                    u32 p = r.shared_words ? m_.op(OpAccessChain, m_.pointer(Workgroup, m_.uint()), {r.var, at})
                                           : m_.op(OpAccessChain, m_.pointer(StorageBuffer, m_.uint()), {r.var, m_.cu(0), at});
                    return emit(p, i);
                };
                u32 v = r.stride ? one() : guarded(m_.op(OpULessThan, m_.bool_(), {at, n}), read ? m_.uint() : 0, one);
                if (read) values.push_back(v);
            }
            return read ? vec(values, U) : 0u;
        };
        if (!r.stride) return access(field);
        u32 step = m_.cu(r.stride / 4);
        u32 last = plus(field, *std::max_element(lanes.begin(), lanes.end()));
        u32 valid = m_.op(OpULessThan, m_.bool_(), {element, n});
        u32 fits = m_.op(OpULessThan, m_.bool_(), {last, step});
        return guarded(m_.op(OpLogicalAnd, m_.bool_(), {valid, fits}), read ? m_.uint(u32(lanes.size())) : 0, [&] {
            u32 base = m_.op(OpIMul, m_.uint(), {element, step});
            return access(m_.op(OpIAdd, m_.uint(), {base, field}));
        });
    }
```

## `driver/gpu/dxbc.cpp` · 2210–2237

```cpp
        case LD_RAW: case LD_STRUCTURED: {
            Operand to = operand(), at = operand(), off;
            if (op == LD_STRUCTURED) off = operand();
            Operand res = operand();
            Resource& r = resource(res);
            std::vector<u32> lanes;
            for (u32 i = 0; i < 4; ++i)
                if (to.mask >> i & 1) lanes.push_back(res.swizzle[i]);
            u32 element = op == LD_STRUCTURED ? scalar(at, U) : 0, offset = scalar(element ? off : at, U);
            u32 v = access_words(r, element, offset, lanes, true, [&](u32 p, u32) { return m_.op(OpLoad, m_.uint(), {p}); });
            store(to, v, U);
            return true;
        }
        case STORE_RAW: case STORE_STRUCTURED: {
            Operand res = operand(), at = operand(), off;
            if (op == STORE_STRUCTURED) off = operand();
            Operand v = operand();
            Resource& r = resource(res);
            std::vector<u32> lanes, components;
            for (u32 i = 0; i < 4; ++i)
                if (res.mask >> i & 1) lanes.push_back(u32(lanes.size())), components.push_back(i);
            u32 element = op == STORE_STRUCTURED ? scalar(at, U) : 0, offset = scalar(element ? off : at, U);
            access_words(r, element, offset, lanes, false, [&](u32 p, u32 i) {
                m_.put(OpStore, {p, src(v, 1u << components[i], U)});
                return 0u;
            });
            return true;
        }
```

## `driver/umd/main.cpp` · 1028–1067

```cpp
template <StageNumber S>
void set_constants_range(Handle h, UINT start, UINT n, const Handle* o, const UINT* first, const UINT* count) {
    if (!n) return;
    Use u(h);
    if (u.binding_lost()) return;
    if (!o || !fits(start, n, 16)) return u.d.error(E_INVALIDARG);
    const bool ranged = first || count;
    auto* slots = u.d.bound.constants[S] + start;
    u32 ids[16], offsets[16], lengths[16];
    for (UINT i = 0; i < n; ++i) {
        auto* r = static_cast<Resource*>(o[i].p);
        const u64 at = r && first ? u64(first[i]) * 16 : 0;
        if (!r || !r->id || (ranged && (at >= r->bytes || (count && !count[i])))) {
            ids[i] = offsets[i] = lengths[i] = 0;
            continue;
        }
        const u32 constants = count ? min_u(count[i], 4096) : 4096;
        ids[i] = r->id;
        offsets[i] = u32(at);
        lengths[i] = ranged ? min_u(r->bytes - u32(at), constants * 16) : 65536;
    }
    // A length-only change affects what the shader can read. Both DDI versions
    // share this cache, including the implicit 64 KiB window of a plain binding.
    const UINT lo = trim_slots(n, [&](UINT i) {
        const auto& slot = slots[i];
        return slot.valid && slot.id == ids[i] && slot.offset == offsets[i] && slot.length == lengths[i];
    });
    if (!n) return;
    auto* k = u.c.command<BindCmd>(Op::Constants, n * (ranged ? 3 : 1) * sizeof(u32));
    if (!k) return u.d.error(E_OUTOFMEMORY);
    k->stage = S, k->start = start + lo, k->count = n, k->parts = ranged ? 2 : 0;
    auto* p = reinterpret_cast<u32*>(k + 1);
    memcpy(p, ids + lo, n * sizeof(u32));
    if (ranged) {
        memcpy(p + n, offsets + lo, n * sizeof(u32));
        memcpy(p + 2 * n, lengths + lo, n * sizeof(u32));
    }
    u.c.push();
    if (u.binding_lost()) return;
    for (UINT i = lo; i < lo + n; ++i) slots[i] = {ids[i], offsets[i], lengths[i], true};
```

## `driver/common/protocol.hpp` · 160–163

```cpp
// Each array holds count u32s. IDs always come first (parts = 0). Constants can add
// offsets in bytes (parts = 1) or both offsets and visible lengths in bytes (parts = 2).
// Only the end of the command is padded. An empty range has zero ID, offset and length.
struct BindCmd : Command { u32 stage, start, count, parts; };
```

## `driver/gpu/server.cpp` · 3055–3104

```cpp
// Only short or unaligned windows need a copy. Pad on the GPU, before the pass,
// so even a just-written buffer reads zero past the D3D window on devices without
// robustBufferAccess2. Keep one page per submission and retire overflow at its fence.
void prepare_uniforms(const Stage& s, const Variant& v, UniformBindings& out, bool& copying) {
    constexpr u32 page = 256 << 10;
    const u32 mask = u32(g_props.limits.minUniformBufferOffsetAlignment) - 1;
    for (size_t n = 0; n < v.constants.size(); ++n) {
        const auto& c = v.constants[n];
        const Buffer* b = g_buffers.get(s.constants[c.slot]);
        u32 first = s.constants_at[c.slot];
        out.buffers[n] = {};
        out.offsets[n] = 0;
        if (!b || first >= b->size || !b->at.arena || b->at.arena >= std::size(g_arenas)) continue;
        const auto& a = g_arenas[b->at.arena];
        u64 at = u64(b->at.offset) + first;
        if (!a.buffer || at >= a.size || at > ~0u || (at & 3)) continue;
        u32 bytes = std::min({c.bytes, s.constants_size[c.slot], b->size - first, u32(std::min<u64>(65536, a.size - at))}) & ~3u;
        if (!bytes) continue;
        track({b->at.arena, u32(at)}, bytes);
        if (bytes == c.bytes && !(at & mask)) {
            out.buffers[n] = a.buffer;
            out.offsets[n] = u32(at);
            continue;
        }
        auto& cached = g_now->padded[u32(v.info.stage)][c.slot];
        if (cached.epoch == g_now->uniform_epoch && cached.arena == b->at.arena && cached.offset == at &&
            cached.bytes == bytes && cached.declared == c.bytes) {
            out.buffers[n] = cached.buffer;
            out.offsets[n] = cached.pos;
            continue;
        }
        if (!copying) buffer_transfer();
        copying = true;
        auto& dest = g_now->uniform_current;
        u32 pos = (g_now->uniform_used + mask) & ~mask;
        if (!dest || pos + c.bytes > page) {
            dest = scratch(page, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, !g_now->uniform_page).first;
            if (!g_now->uniform_page) g_now->uniform_page = dest;
            pos = 0;
        }
        VkBufferCopy copy{at, pos, bytes};
        vkCmdCopyBuffer(g_cmd, a.buffer, dest, 1, &copy);
        if (bytes < c.bytes) vkCmdFillBuffer(g_cmd, dest, pos + bytes, c.bytes - bytes, 0);
        g_now->uniform_used = pos + c.bytes;
        cached = {g_now->uniform_epoch, b->at.arena, u32(at), bytes, c.bytes, dest, pos};
        out.buffers[n] = dest;
        out.offsets[n] = pos;
        g_dirty = true;
    }
}
```

## `kernel/src/win32k/gpu.cpp` · 419–421

```cpp
bool gpu_direct_read(const DirectFrame& f) {
    if (!gpu_wait(f.serial)) return false;
    static std::mutex one;  // the single request mailbox, never used by the GPU process
```

## `driver/umd/tests/bindings_test.cpp` · 243–326

```cpp
void test_constant_windows() {
    Fixture f;
    Resource r{};
    r.buffer = true, r.id = 5, r.bytes = 131072;
    Handle buffer{&r};
    UINT first = 2, count = 3;
    auto bind = [&] { set_constants<PS>(f.h, 7, 1, &buffer, &first, &count); };
    auto expect = [&](auto send, u32 id, u32 offset, u32 length) {
        const auto& k = once<BindCmd>(f, Op::Constants, 12, send);
        assert(k.stage == PS && k.start == 7 && k.count == 1 && k.parts == 2);
        const auto* p = reinterpret_cast<const u32*>(&k + 1);
        assert(p[0] == id && p[1] == offset && p[2] == length);
    };
    expect(bind, r.id, 32, 48);
    // A length-only change must invalidate an otherwise identical binding.
    count = 2;
    expect(bind, r.id, 32, 32);
    first = 8191, count = 16;
    expect(bind, r.id, 131056, 16);  // Clip the visible window at the resource end.
    first = 8192;
    expect(bind, 0, 0, 0);
    // Multiplying this first constant by 16 in 32 bits would wrap to zero.
    first = 0x10000000;
    const u32 empty = f.head();
    bind();
    assert(reported == S_OK && f.head() == empty);
    first = 0, count = 0;
    bind();
    assert(reported == S_OK && f.head() == empty);

    auto plain = [&] { set_constants0<PS>(f.h, 7, 1, &buffer); };
    const auto& legacy = once<BindCmd>(f, Op::Constants, 4, plain);
    assert(legacy.stage == PS && legacy.start == 7 && legacy.count == 1 && !legacy.parts);
    assert(*reinterpret_cast<const u32*>(&legacy + 1) == r.id);
    // Both DDI versions share the same effective 64 KiB window and cache.
    count = 4096;
    const u32 full = f.head();
    bind();
    assert(reported == S_OK && f.head() == full);
    count = ~0u;
    bind();
    assert(reported == S_OK && f.head() == full);
    count = 1;
    expect(bind, r.id, 0, 16);
    first = 1;
    expect([&] { set_constants<PS>(f.h, 7, 1, &buffer, &first, nullptr); }, r.id, 16, 65536);
    count = 2;
    expect([&] { set_constants<PS>(f.h, 7, 1, &buffer, nullptr, &count); }, r.id, 0, 32);
    buffer = {};
    expect(bind, 0, 0, 0);

    const u32 at = f.head();
    set_constants<PS>(f.h, 16, 0, nullptr, nullptr, nullptr);
    assert(reported == S_OK && f.head() == at);
    set_constants<PS>(f.h, 16, 1, &buffer, &first, &count);
    assert(reported == E_INVALIDARG && f.head() == at);
}

void test_constant_window_trimming_and_reuse() {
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
    once<BindCmd>(f, Op::Constants, 36, bind);
    count[1] = 8;
    const auto& middle = once<BindCmd>(f, Op::Constants, 12, bind);
    assert(middle.stage == VS && middle.start == 5 && middle.count == 1 && middle.parts == 2);
    const auto* p = reinterpret_cast<const u32*>(&middle + 1);
    assert(p[0] == resources[1].id && p[1] == 16 && p[2] == 128);
    const u32 id = resources[1].id;
    destroy_resource(f.h, buffers[1]);
    resources[1].id = f.c.new_id(Buffers);
    assert(resources[1].id == id);
    const auto& reused = once<BindCmd>(f, Op::Constants, 12, bind);
    assert(reused.stage == VS && reused.start == 5 && reused.count == 1 && reused.parts == 2);
    const auto* q = reinterpret_cast<const u32*>(&reused + 1);
    assert(q[0] == id && q[1] == 16 && q[2] == 128);
}
```

## File inventory

All 81 changed paths relative to upstream 0.5.7. Most are outside this GPU investigation. A means added, M means modified.

```text
M  app/src/com/pocketnt/app/Kernel.java
M  app/src/com/pocketnt/app/Link.java
M  app/src/com/pocketnt/app/UsbOptical.java
M  docs/usb-optical.md
M  driver/common/protocol.hpp
A  driver/common/video.hpp
M  driver/gpu/bptc.cpp
M  driver/gpu/bptc.hpp
M  driver/gpu/dxbc.cpp
M  driver/gpu/dxbc.hpp
M  driver/gpu/server.cpp
M  driver/gpu/spirv.hpp
M  driver/umd/client.cpp
M  driver/umd/client.hpp
M  driver/umd/d3d9.cpp
M  driver/umd/main.cpp
M  driver/umd/shared.hpp
A  driver/umd/tests/bindings_test.cpp
A  driver/umd/tests/client_test.cpp
A  driver/umd/tests/device_loss_test.cpp
A  driver/umd/tests/surface_test.cpp
A  driver/umd/tests/windows.h
A  driver/video/aac.hpp
A  driver/video/client.cpp
A  driver/video/client.hpp
A  driver/video/decoder.cpp
A  driver/video/layout.hpp
A  driver/video/main.cpp
A  driver/video/pntvideo.def
A  driver/video/sps.hpp
A  driver/video/transform.cpp
M  kernel/CMakeLists.txt
M  kernel/src/boot.cpp
M  kernel/src/boot.hpp
M  kernel/src/fs.cpp
A  kernel/src/id_alert.hpp
M  kernel/src/image.cpp
A  kernel/src/media_path.hpp
M  kernel/src/nt/file.cpp
M  kernel/src/nt/registry.cpp
M  kernel/src/nt/sync.cpp
M  kernel/src/nt/system.cpp
M  kernel/src/nt/vm.cpp
M  kernel/src/object.cpp
M  kernel/src/object.hpp
M  kernel/src/spawn.cpp
M  kernel/src/spawn.hpp
M  kernel/src/thread.hpp
M  kernel/src/trap.cpp
M  kernel/src/vm.cpp
M  kernel/src/win32k/dcomp.cpp
M  kernel/src/win32k/draw.cpp
M  kernel/src/win32k/draw.hpp
M  kernel/src/win32k/drawncaret.cpp
M  kernel/src/win32k/dxgk.cpp
M  kernel/src/win32k/dxgk.hpp
A  kernel/src/win32k/frame_pixels.hpp
M  kernel/src/win32k/gpu.cpp
M  kernel/src/win32k/gpu.hpp
A  kernel/src/win32k/gpu_progress.hpp
M  kernel/src/win32k/host.cpp
A  kernel/src/win32k/video.cpp
A  kernel/src/win32k/video.hpp
M  scripts/build_apk.sh
M  scripts/build_driver.sh
A  tests/android/audio_codec.cpp
A  tests/android/dcomp_overlay.cpp
A  tests/android/frame_pixels.cpp
A  tests/android/gpu_progress.cpp
A  tests/android/gpu_socket.cpp
A  tests/android/gpu_upload.cpp
A  tests/android/id_alert.cpp
A  tests/android/media_paths.cpp
A  tests/android/video_codec.cpp
A  tests/android/video_layout.cpp
A  tests/android/video_packets.cpp
A  tests/android/video_sps.cpp
A  tests/bptc.cpp
A  tests/guest/keyedsync.cmd
A  tests/guest/keyedsync.expected
A  tests/guest/src/keyedsync.cpp
```
