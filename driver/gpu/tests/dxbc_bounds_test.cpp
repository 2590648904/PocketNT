// Standalone regression source; no production build integration.
// c++ -std=c++20 driver/gpu/tests/dxbc_bounds_test.cpp -o /tmp/dxbc-bounds
// /tmp/dxbc-bounds [older13|older14] [emit] > /tmp/dxbc-bounds.spv
// spirv-val --target-env vulkan1.2 /tmp/dxbc-bounds.spv
// Include the translator for its internal DXBC opcode names, in this executable only.
#include "../dxbc.cpp"
#include <cstdio>
#include <set>

namespace {
using namespace dxbc;
using namespace spv;
bool require(bool ok, const char* why) {
    if (!ok) std::fprintf(stderr, "%s\n", why);
    return ok;
}

// Verify true-edge dominance, not simply the presence of a nearby branch.
// In particular, split typed-buffer switches must stay inside the bounds guard.
bool check_accesses(const std::vector<u32>& out) {
    struct Block {
        std::set<u32> predecessors, successors, dominators;
        std::vector<size_t> instructions;
        u32 yes = 0, no = 0;
    };
    std::map<u32, Block> blocks;
    std::map<u32, u32> pointers;
    std::set<u32> entries, nulls;
    u32 label = 0;
    bool entry = false;
    for (size_t i = 5; i < out.size();) {
        u32 n = out[i] >> 16, op = out[i] & 0xffff;
        if (!require(n && n <= out.size() - i, "malformed SPIR-V instruction")) return false;
        if (op == OpTypePointer) pointers[out[i + 1]] = out[i + 2];
        if (op == OpConstantNull) nulls.insert(out[i + 2]);
        if (op == OpFunction) entry = true;
        if (op == OpFunctionEnd) label = 0;
        if (op == OpLabel) {
            label = out[i + 1];
            blocks[label];
            if (entry) entries.insert(label), entry = false;
        }
        if (label) {
            Block& b = blocks[label];
            b.instructions.push_back(i);
            if (op == OpBranch) b.successors.insert(out[i + 1]);
            if (op == OpBranchConditional) {
                b.yes = out[i + 2];
                b.no = out[i + 3];
                b.successors.insert(b.yes);
                b.successors.insert(b.no);
            }
            if (op == OpSwitch) {
                b.successors.insert(out[i + 2]);
                for (u32 k = 4; k < n; k += 2) b.successors.insert(out[i + k]);
            }
        }
        i += n;
    }
    std::set<u32> all;
    for (const auto& [id, b] : blocks) all.insert(id);
    for (auto& [id, b] : blocks) {
        b.dominators = entries.count(id) ? std::set<u32>{id} : all;
        for (u32 to : b.successors) {
            if (!require(blocks.count(to), "missing branch target")) return false;
            blocks[to].predecessors.insert(id);
        }
    }
    bool changed;
    do {
        changed = false;
        for (auto& [id, b] : blocks) {
            if (entries.count(id)) continue;
            std::set<u32> d = all;
            for (u32 from : b.predecessors) {
                std::set<u32> next;
                for (u32 x : d) if (blocks[from].dominators.count(x)) next.insert(x);
                d = std::move(next);
            }
            d.insert(id);
            if (d != b.dominators) b.dominators = std::move(d), changed = true;
        }
    } while (changed);
    u32 fetches = 0, queries = 0, reads = 0, writes = 0, atomics = 0, words = 0, phis = 0;
    for (const auto& [id, b] : blocks) {
        bool guarded = false;
        for (const auto& [from, branch] : blocks)
            if (branch.yes && b.dominators.count(from) && b.dominators.count(branch.yes) &&
                !b.dominators.count(branch.no)) guarded = true;
        for (size_t i : b.instructions) {
            u32 op = out[i] & 0xffff, n = out[i] >> 16;
            bool memory = false;
            if (op == OpImageFetch) ++fetches, memory = true;
            if (op == OpImageQuerySizeLod) ++queries, memory = true;
            if (op == OpImageRead) ++reads, memory = true;
            if (op == OpImageWrite) ++writes, memory = true;
            if (op == OpImageTexelPointer || op == OpAtomicIAdd || op == OpAtomicCompareExchange)
                ++atomics, memory = true;
            if (op == OpAccessChain && (pointers[out[i + 1]] == StorageBuffer || pointers[out[i + 1]] == Workgroup))
                ++words, memory = true;
            if (memory && !require(guarded, "resource access precedes its guard")) return false;
            if (op == OpPhi) {
                ++phis;
                std::set<u32> from;
                bool zero = false;
                for (u32 k = 3; k < n; k += 2) {
                    zero |= nulls.count(out[i + k]) != 0;
                    from.insert(out[i + k + 1]);
                }
                if (!require(from == b.predecessors, "Phi labels differ from actual predecessors") ||
                    !require(zero, "invalid read does not merge zero")) return false;
            }
        }
    }
    return require(fetches >= 5 && queries >= 3 && reads >= 2 && writes >= 2 && atomics >= 4 && words >= 7 && phis >= 10,
                   "fixture did not exercise all access families");
}
}  // namespace

static bool check_constant_buffers() {
    using namespace dxbc;
    constexpr u32 dcl = 4u << 24 | DCL_CONSTANT_BUFFER, cb = 0x208e46, ret = 1u << 24 | RET, extended = 1u << 31;
    std::vector<u32> code{
        0x50, 0, dcl, cb, 0, 1, dcl, cb, 15, 4096,
        dcl | 1u << 11, cb, 2, 0,  // dynamic access, unspecified size
        6u << 24 | DCL_CONSTANT_BUFFER | extended, 0, cb | extended, 0, 3, 8,
        3u << 24 | DCL_SAMPLER, 0x106000, 0, ret,
    };
    code[1] = u32(code.size());
    Info info;
    std::vector<u32> out;
    std::string error;
    if (!translate(code.data(), code[1], {}, 0, out, info, error)) return std::fprintf(stderr, "%s\n", error.c_str()), false;
    auto matches = [&](u32 index, u32 slot, u32 bytes) {
        const Slot& s = info.slots[index];
        return s.kind == Kind::Constants && s.slot == slot && s.binding == kConstants + slot && s.count == 1 && s.bytes == bytes;
    };
    if (info.slots.size() != 5 || !matches(0, 0, 16) || !matches(1, 15, 65536) || !matches(2, 2, 65536) ||
        !matches(3, 3, 128) || info.slots[4].bytes != 0) return false;

    auto rejects = [&](std::vector<u32> bad) {
        bad[1] = u32(bad.size());
        error.clear();
        return !translate(bad.data(), bad[1], {}, 0, out, info, error) && !error.empty();
    };
    return rejects({0x50, 0, dcl, cb, 0, 4097, ret}) && rejects({0x50, 0, dcl, cb, 0, ~0u, ret}) &&
           rejects({0x50, 0, dcl, cb, 16, 1, ret}) && rejects({0x50, 0, dcl, cb, 256, 1, ret}) &&
           rejects({0x50, 0, dcl, cb, 0, 1, dcl, cb, 0, 2, ret}) &&
           rejects({0x50, 0, dcl, 0x207e46, 0, 1, ret}) && rejects({0x50, 0, dcl, 0x108e46, 0, 1, ret}) &&
           rejects({0x50, 0, dcl, cb | 2u << 25, 0, 1, ret}) && rejects({0x50, 0, dcl, cb | extended, 0, 1, ret}) &&
           rejects({0x50, 0, 3u << 24 | DCL_CONSTANT_BUFFER, cb, 0, ret}) && rejects({0x50, 0, dcl, cb, 0});
}

int main(int argc, char** argv) {
    using namespace dxbc;
    if (!check_constant_buffers()) return 4;
    if (argc > 1 && std::string(argv[1]) == "older13") write_older(false);
    if (argc > 1 && std::string(argv[1]) == "older14") write_older(true);
    any_image();
    // No check_buffers() call: these protections must be enabled by default.
    constexpr u32 dst = 0x1000f2, srv = 0x107e46, uav = 0x11e000, imm = 0x4001, xyzw = 0x4002;
    constexpr u32 dst_x = 0x100012, dst_w = 0x100082, srv_x = 0x107006, srv_w = 0x107ff6;
    std::vector<u32> code{
        0x50050, 0, 4u << 24 | DCL_THREAD_GROUP, 1, 1, 1, 2u << 24 | DCL_TEMPS, 1,
        4u << 24 | DCL_RESOURCE | Buffer << 11, 0x107000, 0, 0x4444,
        4u << 24 | DCL_RESOURCE | Tex2DArray << 11, 0x107000, 1, 0x4444,
        4u << 24 | DCL_RESOURCE | Tex2DMSArray << 11 | 4u << 16, 0x107000, 2, 0x4444,
        4u << 24 | DCL_UAV_STRUCTURED, uav, 0, 16,
        3u << 24 | DCL_UAV_RAW, uav, 1,
        4u << 24 | DCL_UAV_TYPED | Tex2D << 11, uav, 2, 0x4444,
        4u << 24 | DCL_UAV_TYPED | Buffer << 11, uav, 3, 0x4444,
        4u << 24 | DCL_TGSM_RAW, 0x11f000, 0, 16,
        5u << 24 | DCL_TGSM_STRUCTURED, 0x11f000, 1, 16, 4,
        7u << 24 | LD, dst, 0, imm, ~0u, srv, 0,  // adding the prefix first would wrap
        10u << 24 | LD, dst, 0, xyzw, 0, 0, 1, ~0u, srv, 1,
        12u << 24 | LD_MS, dst, 0, xyzw, 0, 0, 1, 0, srv, 2, imm, 4,
        10u << 24 | LD, dst_x, 0, xyzw, ~0u, 0, 0, 0, srv_w, 1,  // visible alpha
        10u << 24 | LD, dst_w, 0, xyzw, 0, 0, ~0u, 0, srv_x, 1,  // only red, invalid layer
        7u << 24 | LD, dst_x, 0, 0x100e46, 0, srv, 1,  // dynamic mip
        12u << 24 | LD_MS, dst_x, 0, xyzw, 0, 0, 1, 0, srv, 2, imm, 0,
        12u << 24 | LD_MS, dst_x, 0, xyzw, 0, 0, 1, 0, srv, 2, imm, 4,
        7u << 24 | RESINFO | 2u << 11, dst, 0, imm, ~0u, srv, 1,
        9u << 24 | LD_STRUCTURED, dst, 0, imm, 0x10000000, imm, 0, uav | 0xe46, 0,
        7u << 24 | STORE_RAW, uav | 0x32, 1, imm, 12, imm, 1,
        7u << 24 | ATOMIC_IADD, uav, 1, imm, ~3u, imm, 1,
        10u << 24 | STORE_UAV_TYPED, uav | 0xf2, 2, xyzw, ~0u, 0, 0, 0, imm, 1,
        7u << 24 | STORE_UAV_TYPED, uav | 0xf2, 3, imm, ~0u, imm, 1,
        10u << 24 | ATOMIC_IADD, uav, 2, xyzw, 0, ~0u, 0, 0, imm, 1,
        10u << 24 | LD_UAV_TYPED, dst_x, 0, xyzw, ~0u, 0, 0, 0, uav | 0xe46, 2,  // after a store
        7u << 24 | LD_UAV_TYPED, dst_x, 0, imm, ~0u, uav | 0xe46, 3,
        9u << 24 | LD_STRUCTURED, dst, 0, imm, 0, imm, ~3u, uav | 0xe46, 0,
        9u << 24 | STORE_STRUCTURED, uav | 0xf2, 0, imm, ~0u, imm, 0, imm, 1,
        11u << 24 | IMM_CMP_EXCH, dst_x, 0, uav, 1, imm, ~3u, imm, 0, imm, 1,
        7u << 24 | LD_RAW, dst, 0, imm, ~3u, uav | 0xe46, 1,
        7u << 24 | LD_RAW, dst, 0, imm, ~3u, 0x11fe46, 0,
        9u << 24 | LD_STRUCTURED, dst, 0, imm, ~0u, imm, 0, 0x11fe46, 1,
        1u << 24 | RET,
    };
    code[1] = u32(code.size());
    Key key;
    key.texels[0] = {3, 2};
    texels_in_view(16);
    Info info;
    std::string error;
    std::vector<u32> out;
    if (!translate(code.data(), code[1], key, 0, out, info, error))
        return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    if (!check_accesses(out)) return 2;
    if (argc > 2 && std::string(argv[2]) == "emit")
        return std::fwrite(out.data(), sizeof(u32), out.size(), stdout) == out.size() ? 0 : 3;
    return 0;
}
