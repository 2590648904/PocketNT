// S3TC (BC1-BC3) and BPTC (BC7) blocks to Khronos ASTC 4x4 LDR blocks, for mobile GPUs that decode ASTC in
// hardware but lack desktop block compression. After the Khronos Data Format Specification, chapter 23 (ASTC).
#include "bptc.hpp"

#if !defined(__clang__) && !defined(__GNUC__)
#include <bit>
#include <cstring>
#include <utility>
#endif

#if defined(__aarch64__) && defined(__ARM_NEON) && (!defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#ifndef PNT_ARM64_NEON
#define PNT_ARM64_NEON 1
#endif
#include <arm_neon.h>
#endif

namespace bptc {
namespace {

inline void astc_memcpy(void* dst, const void* src, decltype(sizeof(0)) n) {
#if defined(__clang__) || defined(__GNUC__)
    __builtin_memcpy(dst, src, n);
#else
    std::memcpy(dst, src, n);
#endif
}

template <typename T>
constexpr void astc_swap(T& a, T& b) {
    T t = a;
    a = b;
    b = t;
}
template <typename T, decltype(sizeof(0)) N>
constexpr void astc_swap(T (&a)[N], T (&b)[N]) {
    for (decltype(sizeof(0)) i = 0; i < N; ++i) astc_swap(a[i], b[i]);
}

constexpr int astc_ctz(uint32_t x) {
#if defined(__clang__) || defined(__GNUC__)
    return __builtin_ctz(x);
#else
    return std::countr_zero(x);
#endif
}

constexpr int astc_popcount16(uint16_t x) {
#if defined(__clang__) || defined(__GNUC__)
    return __builtin_popcount(x);
#else
    return std::popcount(x);
#endif
}

constexpr bool astc_single_bit(uint8_t x) { return x != 0 && (x & (x - 1)) == 0; }

template <typename T>
constexpr T min_v(T a, T b) { return a < b ? a : b; }
template <typename T>
constexpr T max_v(T a, T b) { return a > b ? a : b; }
template <typename T>
constexpr T clamp_v(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
constexpr int abs_i(int v) { return v < 0 ? -v : v; }

// BC7 second-subset anchor texels and mode layout, kept local so astc.cpp links independently.
constexpr uint8_t kAstcAnchor2[64] = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2,  8,  2, 2, 8,
                                  8,  15, 2,  8,  2,  2,  8,  8,  2,  2,  15, 15, 6,  8,  2,  8,  15, 15, 2, 8, 2, 2,
                                  2,  15, 15, 6,  6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2, 15};

struct AstcMode7 {
    uint8_t parts, shape, rotation, selector, color, alpha, own_p, shared_p, index, index2;
};
constexpr AstcMode7 kAstcModes7[8] = {
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0},
    {3, 6, 0, 0, 5, 0, 0, 0, 2, 0}, {2, 6, 0, 0, 7, 0, 1, 0, 2, 0},
    {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
    {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0},
};

struct Seed2 {
    uint16_t seed;
    uint8_t inv;
    uint8_t match;
};

struct Seed3 {
    uint16_t seed;
    uint8_t perm;
    uint8_t match;
};

constexpr uint8_t kPerms3[6][3] = {
    {0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};

// Best 10-bit ASTC 4x4 partition seeds (small_block = 1) for all 64 BC7 2-subset and 3-subset shapes,
// plus best 2-partition ASTC seeds when merging the two closest subsets of a 3-subset BC7 block.
constexpr Seed2 kBc7ToAstc2[64] = {
    {28, 0, 16}, {20, 0, 16}, {16, 1, 16}, {29, 0, 16}, {91, 1, 16}, {9, 0, 16}, {107, 1, 16}, {72, 1, 16},
    {149, 0, 16}, {204, 1, 16}, {50, 0, 16}, {114, 1, 16}, {496, 1, 16}, {17, 1, 16}, {78, 0, 16}, {39, 1, 16},
    {993, 1, 15}, {252, 1, 16}, {828, 1, 16}, {43, 0, 16}, {156, 0, 16}, {116, 0, 16}, {210, 1, 16}, {476, 1, 16},
    {273, 0, 16}, {684, 1, 16}, {359, 0, 16}, {159, 1, 15}, {49, 1, 15}, {246, 1, 16}, {293, 0, 15}, {99, 1, 13},
    {195, 1, 16}, {694, 1, 16}, {966, 1, 12}, {14, 1, 14}, {938, 1, 13}, {547, 1, 14}, {898, 1, 13}, {713, 1, 12},
    {341, 1, 14}, {174, 0, 15}, {159, 1, 15}, {730, 0, 14}, {811, 0, 13}, {302, 1, 14}, {727, 1, 14}, {144, 0, 14},
    {326, 0, 14}, {76, 0, 14}, {418, 0, 14}, {655, 1, 14}, {524, 1, 16}, {958, 0, 15}, {724, 1, 13}, {115, 1, 12},
    {471, 1, 15}, {115, 0, 14}, {23, 1, 15}, {207, 1, 13}, {578, 1, 15}, {964, 0, 15}, {25, 1, 14}, {231, 1, 15},
};

constexpr Seed3 kBc7ToAstc3[64] = {
    {457, 5, 13}, {460, 2, 15}, {260, 1, 14}, {0, 5, 14}, {260, 0, 16}, {738, 0, 14}, {8, 5, 13}, {460, 2, 15},
    {74, 2, 16}, {32, 2, 16}, {156, 4, 16}, {183, 4, 16}, {15, 0, 16}, {745, 1, 16}, {1012, 5, 14}, {146, 1, 13},
    {502, 4, 14}, {488, 4, 12}, {247, 5, 15}, {738, 1, 14}, {0, 3, 16}, {457, 5, 14}, {181, 0, 13}, {146, 1, 12},
    {90, 0, 12}, {475, 3, 13}, {704, 1, 11}, {637, 5, 13}, {108, 0, 13}, {104, 5, 12}, {254, 1, 14}, {260, 1, 14},
    {276, 4, 15}, {738, 1, 14}, {89, 0, 13}, {335, 3, 16}, {902, 2, 16}, {36, 4, 9}, {516, 2, 10}, {472, 5, 11},
    {262, 3, 12}, {104, 5, 14}, {49, 5, 14}, {760, 1, 14}, {738, 1, 14}, {459, 3, 13}, {70, 5, 13}, {907, 0, 15},
    {368, 5, 12}, {182, 1, 14}, {730, 0, 14}, {483, 4, 14}, {26, 1, 15}, {562, 3, 14}, {368, 5, 14}, {637, 3, 15},
    {104, 5, 14}, {254, 0, 16}, {760, 1, 14}, {388, 1, 15}, {163, 3, 15}, {837, 0, 15}, {590, 2, 15}, {488, 1, 13},
};

constexpr Seed2 kBc7ThreeTo2[64][3] = {
    {{61, 0, 16}, {24, 1, 15}, {17, 1, 14}}, {{226, 1, 16}, {68, 1, 15}, {116, 0, 15}}, {{594, 1, 15}, {137, 0, 16}, {10, 1, 15}}, {{281, 1, 15}, {4, 0, 15}, {593, 0, 16}},
    {{17, 0, 16}, {210, 1, 15}, {137, 0, 15}}, {{28, 1, 16}, {76, 0, 15}, {137, 0, 15}}, {{61, 0, 15}, {17, 1, 16}, {76, 0, 15}}, {{61, 0, 15}, {28, 0, 16}, {210, 1, 15}},
    {{17, 0, 16}, {161, 1, 16}, {39, 1, 16}}, {{78, 1, 16}, {246, 1, 16}, {39, 1, 16}}, {{78, 1, 16}, {36, 0, 16}, {17, 1, 16}}, {{28, 1, 16}, {48, 0, 16}, {20, 0, 16}},
    {{16, 0, 16}, {359, 0, 16}, {20, 0, 16}}, {{16, 0, 16}, {183, 0, 16}, {28, 0, 16}}, {{204, 0, 16}, {988, 0, 16}, {72, 1, 16}}, {{116, 1, 13}, {156, 0, 16}, {116, 0, 16}},
    {{107, 0, 16}, {14, 1, 15}, {149, 0, 16}}, {{773, 1, 14}, {43, 0, 16}, {210, 1, 16}}, {{78, 1, 16}, {281, 1, 15}, {68, 1, 15}}, {{61, 0, 15}, {39, 1, 16}, {184, 1, 15}},
    {{16, 0, 16}, {307, 0, 16}, {812, 1, 16}}, {{207, 0, 15}, {20, 0, 16}, {479, 0, 16}}, {{5, 0, 15}, {75, 0, 14}, {137, 0, 15}}, {{62, 1, 15}, {199, 1, 13}, {210, 1, 15}},
    {{73, 1, 15}, {819, 0, 14}, {76, 0, 15}}, {{61, 0, 15}, {144, 0, 14}, {69, 1, 15}}, {{175, 0, 14}, {811, 0, 13}, {144, 0, 14}}, {{475, 0, 15}, {3, 1, 13}, {4, 0, 14}},
    {{302, 0, 14}, {426, 1, 15}, {66, 1, 15}}, {{130, 0, 13}, {696, 1, 15}, {17, 1, 14}}, {{368, 0, 15}, {386, 1, 13}, {418, 0, 15}}, {{993, 0, 16}, {30, 1, 15}, {116, 0, 16}},
    {{594, 1, 16}, {249, 1, 15}, {72, 1, 16}}, {{281, 1, 16}, {280, 0, 15}, {43, 0, 16}}, {{799, 0, 16}, {664, 1, 15}, {72, 1, 16}}, {{359, 1, 16}, {183, 0, 16}, {48, 0, 16}},
    {{246, 0, 16}, {36, 0, 16}, {161, 1, 16}}, {{943, 0, 14}, {108, 1, 14}, {11, 0, 13}}, {{169, 0, 12}, {177, 0, 13}, {70, 0, 13}}, {{495, 0, 14}, {395, 0, 13}, {59, 0, 14}},
    {{302, 0, 16}, {386, 1, 15}, {902, 1, 15}}, {{47, 1, 14}, {158, 0, 14}, {17, 1, 16}}, {{17, 0, 16}, {30, 1, 14}, {647, 1, 15}}, {{754, 1, 15}, {370, 1, 14}, {28, 0, 16}},
    {{28, 1, 16}, {218, 0, 15}, {273, 0, 14}}, {{511, 0, 14}, {605, 1, 14}, {359, 0, 16}}, {{165, 0, 14}, {13, 1, 13}, {246, 1, 16}}, {{78, 1, 16}, {27, 1, 15}, {647, 1, 15}},
    {{195, 0, 14}, {627, 0, 15}, {39, 1, 16}}, {{16, 0, 16}, {94, 0, 15}, {694, 0, 14}}, {{26, 0, 15}, {530, 1, 15}, {20, 0, 16}}, {{78, 1, 16}, {359, 0, 14}, {999, 0, 15}},
    {{16, 0, 16}, {418, 0, 15}, {124, 0, 15}}, {{150, 1, 15}, {488, 1, 15}, {20, 0, 16}}, {{196, 1, 14}, {99, 0, 15}, {39, 1, 16}}, {{17, 0, 16}, {4, 0, 14}, {30, 1, 14}},
    {{47, 1, 14}, {696, 1, 15}, {17, 1, 16}}, {{28, 1, 16}, {418, 0, 15}, {42, 1, 14}}, {{495, 0, 16}, {426, 1, 15}, {28, 0, 16}}, {{39, 0, 16}, {443, 1, 15}, {605, 1, 16}},
    {{20, 1, 16}, {13, 1, 15}, {51, 0, 15}}, {{55, 0, 15}, {113, 0, 15}, {16, 1, 16}}, {{55, 0, 15}, {51, 0, 15}, {78, 0, 16}}, {{325, 0, 14}, {43, 0, 16}, {116, 0, 16}},
};

inline uint32_t get_bits(uint64_t lo, uint64_t hi, int pos, int len) {
    if (len <= 0 || pos >= 128) return 0;
    if (pos + len > 128) len = 128 - pos;
    const uint64_t mask = len == 64 ? ~0ULL : ((1ULL << len) - 1ULL);
    if (pos + len <= 64) return uint32_t((lo >> pos) & mask);
    if (pos >= 64) return uint32_t((hi >> (pos - 64)) & mask);
    return uint32_t(((lo >> pos) | (hi << (64 - pos))) & mask);
}

inline void or_bits_fwd(uint64_t& lo, uint64_t& hi, int pos, uint64_t val) {
    if (pos < 64) {
        lo |= val << pos;
        if (pos > 0) hi |= val >> (64 - pos);
    } else {
        hi |= val << (pos - 64);
    }
}

inline uint32_t astc_bitrev32(uint32_t x) {
#if defined(__clang__)
    return __builtin_bitreverse32(x);
#else
    x = ((x >> 1) & 0x55555555u) | ((x & 0x55555555u) << 1);
    x = ((x >> 2) & 0x33333333u) | ((x & 0x33333333u) << 2);
    x = ((x >> 4) & 0x0F0F0F0Fu) | ((x & 0x0F0F0F0Fu) << 4);
    x = ((x >> 8) & 0x00FF00FFu) | ((x & 0x00FF00FFu) << 8);
    return (x >> 16) | (x << 16);
#endif
}

inline uint64_t astc_bitrev64(uint64_t x) {
#if defined(__clang__)
    return __builtin_bitreverse64(x);
#else
    return (uint64_t(astc_bitrev32(uint32_t(x))) << 32) | uint64_t(astc_bitrev32(uint32_t(x >> 32)));
#endif
}

// ASTC packs texel weights from bit 127 downward.
inline void or_bits_rev(uint64_t& lo, uint64_t& hi, int stream_pos, int len, uint64_t val) {
    if (len <= 0) return;
    const uint64_t r = astc_bitrev64(val);
    if (stream_pos < 64) {
        hi |= r >> stream_pos;
        if (stream_pos > 0) lo |= r << (64 - stream_pos);
    } else {
        lo |= r >> (stream_pos - 64);
    }
}

inline uint64_t interleave_2bit_planes(uint32_t p0, uint32_t p1) {
    auto spread2 = [](uint64_t x) -> uint64_t {
        x = (x | (x << 16)) & 0x0000FFFF0000FFFFULL;
        x = (x | (x << 8)) & 0x00FF00FF00FF00FFULL;
        x = (x | (x << 4)) & 0x0F0F0F0F0F0F0F0FULL;
        x = (x | (x << 2)) & 0x3333333333333333ULL;
        return x;
    };
    return spread2(p0) | (spread2(p1) << 2);
}

struct QuantDesc {
    uint16_t max_val;
    uint8_t trits;
    uint8_t quints;
    uint8_t bits;
};

constexpr QuantDesc kQuantTable[21] = {
    {1, 0, 0, 1},   {2, 1, 0, 0},   {3, 0, 0, 2},   {4, 0, 1, 0},   {5, 1, 0, 1},
    {7, 0, 0, 3},   {9, 0, 1, 1},   {11, 1, 0, 2},  {15, 0, 0, 4},  {19, 0, 1, 2},
    {23, 1, 0, 3},  {31, 0, 0, 5},  {39, 0, 1, 3},  {47, 1, 0, 4},  {63, 0, 0, 6},
    {79, 0, 1, 4},  {95, 1, 0, 5},  {127, 0, 0, 7}, {159, 0, 1, 5}, {191, 1, 0, 6},
    {255, 0, 0, 8},
};

enum QuantIdx : int {
    Q_2 = 0, Q_3 = 1, Q_4 = 2, Q_5 = 3, Q_6 = 4, Q_8 = 5, Q_10 = 6, Q_12 = 7,
    Q_16 = 8, Q_20 = 9, Q_24 = 10, Q_32 = 11, Q_40 = 12, Q_48 = 13, Q_64 = 14,
    Q_80 = 15, Q_96 = 16, Q_128 = 17, Q_160 = 18, Q_192 = 19, Q_256 = 20,
};

constexpr int ise_bit_count(int quant_idx, int count) {
    const QuantDesc& q = kQuantTable[quant_idx];
    return (q.trits ? (count * 8 + 4) / 5 : 0) +
           (q.quints ? (count * 7 + 2) / 3 : 0) +
           count * q.bits;
}

// 11-bit 2D block_mode for a full-resolution (4, 4) weight grid.
constexpr uint32_t make_bm_4x4(int wt_quant_idx, bool dual_plane) {
    constexpr uint8_t kP[12] = {0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1};
    constexpr uint8_t kRho[12] = {2, 3, 4, 5, 6, 7, 2, 3, 4, 5, 6, 7};
    const uint32_t p = kP[wt_quant_idx];
    const uint32_t rho = kRho[wt_quant_idx];
    return (uint32_t(dual_plane) << 10) | (p << 9) | 0x40u | ((rho & 1u) << 4) | (rho >> 1);
}

struct IseCodecTables {
    uint8_t trit_enc[243];
    uint8_t quint_enc[125];
};

// Invert Khronos section 23.12 trit/quint unpackers from highest T/Q downward so canonical (smallest) codes win.
consteval IseCodecTables make_ise_tables() {
    auto unpack_trits = [](uint32_t T, uint8_t t[5]) {
        uint32_t C;
        if (((T >> 2) & 7u) == 7u) {
            C = (((T >> 5) & 7u) << 2) | (T & 3u);
            t[4] = 2;
            t[3] = 2;
        } else {
            C = T & 0x1Fu;
            if (((T >> 5) & 3u) == 3u) {
                t[4] = 2;
                t[3] = uint8_t((T >> 7) & 1u);
            } else {
                t[4] = uint8_t((T >> 7) & 1u);
                t[3] = uint8_t((T >> 5) & 3u);
            }
        }
        if ((C & 3u) == 3u) {
            t[2] = 2;
            t[1] = uint8_t((C >> 4) & 1u);
            const uint32_t c3 = (C >> 3) & 1u, c2 = (C >> 2) & 1u;
            t[0] = uint8_t((c3 << 1) | (c2 & ~c3));
        } else if (((C >> 2) & 3u) == 3u) {
            t[2] = 2;
            t[1] = 2;
            t[0] = uint8_t(C & 3u);
        } else {
            t[2] = uint8_t((C >> 4) & 1u);
            t[1] = uint8_t((C >> 2) & 3u);
            const uint32_t c1 = (C >> 1) & 1u, c0 = C & 1u;
            t[0] = uint8_t((c1 << 1) | (c0 & ~c1));
        }
    };
    auto unpack_quints = [](uint32_t Q, uint8_t q[3]) {
        if (((Q >> 1) & 3u) == 3u && ((Q >> 5) & 3u) == 0u) {
            const uint32_t q0b = Q & 1u;
            q[2] = uint8_t((q0b << 2) | ((((Q >> 4) & 1u) & ~q0b) << 1) | (((Q >> 3) & 1u) & ~q0b));
            q[1] = 4;
            q[0] = 4;
            return;
        }
        uint32_t C;
        if (((Q >> 1) & 3u) == 3u) {
            q[2] = 4;
            C = (((Q >> 3) & 3u) << 3) | ((~((Q >> 5) & 3u) & 3u) << 1) | (Q & 1u);
        } else {
            q[2] = uint8_t((Q >> 5) & 3u);
            C = Q & 0x1Fu;
        }
        if ((C & 7u) == 5u) {
            q[1] = 4;
            q[0] = uint8_t((C >> 3) & 3u);
        } else {
            q[1] = uint8_t((C >> 3) & 3u);
            q[0] = uint8_t(C & 7u);
        }
    };

    IseCodecTables tab{};
    for (int i = 0; i < 243; ++i) tab.trit_enc[i] = 0xFFu;
    for (int i = 0; i < 125; ++i) tab.quint_enc[i] = 0xFFu;
    for (int T = 255; T >= 0; --T) {
        uint8_t t[5]{};
        unpack_trits(uint32_t(T), t);
        if (t[0] < 3 && t[1] < 3 && t[2] < 3 && t[3] < 3 && t[4] < 3)
            tab.trit_enc[t[0] + 3 * t[1] + 9 * t[2] + 27 * t[3] + 81 * t[4]] = uint8_t(T);
    }
    for (int Q = 127; Q >= 0; --Q) {
        uint8_t q[3]{};
        unpack_quints(uint32_t(Q), q);
        if (q[0] < 5 && q[1] < 5 && q[2] < 5)
            tab.quint_enc[q[0] + 5 * q[1] + 25 * q[2]] = uint8_t(Q);
    }
    return tab;
}

constexpr IseCodecTables kIseTab = make_ise_tables();

inline uint64_t pack_16_trits_q3(const uint8_t trits[16]) {
    const uint32_t t0 = kIseTab.trit_enc[trits[0] + 3 * trits[1] + 9 * trits[2] + 27 * trits[3] + 81 * trits[4]];
    const uint32_t t1 = kIseTab.trit_enc[trits[5] + 3 * trits[6] + 9 * trits[7] + 27 * trits[8] + 81 * trits[9]];
    const uint32_t t2 = kIseTab.trit_enc[trits[10] + 3 * trits[11] + 9 * trits[12] + 27 * trits[13] + 81 * trits[14]];
    return uint64_t(t0) | (uint64_t(t1) << 8) | (uint64_t(t2) << 16) | (uint64_t(trits[15]) << 24);
}

inline void encode_ise_fast(uint64_t& lo, uint64_t& hi, int bit_offset,
                            int quant_idx, int count, bool reversed, const uint8_t* in) {
    const QuantDesc& qd = kQuantTable[quant_idx];
    const int n = qd.bits;
    const uint32_t m_mask = n ? ((1u << n) - 1u) : 0u;
    const int total_bits = ise_bit_count(quant_idx, count);
    if (qd.trits) {
        const int grp_bits = 8 + 5 * n;
        const int groups = (count + 4) / 5;
        for (int g = 0; g < groups; ++g) {
            uint32_t m[5]{}, t[5]{};
            for (int k = 0; k < 5 && g * 5 + k < count; ++k) {
                m[k] = in[g * 5 + k] & m_mask;
                t[k] = in[g * 5 + k] >> n;
            }
            const uint64_t T = kIseTab.trit_enc[t[0] + 3 * t[1] + 9 * t[2] + 27 * t[3] + 81 * t[4]];
            uint64_t word = uint64_t(m[0]) |
                            ((T & 3ULL) << n) |
                            (uint64_t(m[1]) << (n + 2)) |
                            (((T >> 2) & 3ULL) << (2 * n + 2)) |
                            (uint64_t(m[2]) << (2 * n + 4)) |
                            (((T >> 4) & 1ULL) << (3 * n + 4)) |
                            (uint64_t(m[3]) << (3 * n + 5)) |
                            (((T >> 5) & 3ULL) << (4 * n + 5)) |
                            (uint64_t(m[4]) << (4 * n + 7)) |
                            (((T >> 7) & 1ULL) << (5 * n + 7));
            const int base = g * grp_bits;
            const int len = min_v(grp_bits, total_bits - base);
            word &= (len == 64 ? ~0ULL : ((1ULL << len) - 1ULL));
            if (!reversed) or_bits_fwd(lo, hi, bit_offset + base, word);
            else or_bits_rev(lo, hi, bit_offset + base, len, word);
        }
    } else if (qd.quints) {
        const int grp_bits = 7 + 3 * n;
        const int groups = (count + 2) / 3;
        for (int g = 0; g < groups; ++g) {
            uint32_t m[3]{}, q[3]{};
            for (int k = 0; k < 3 && g * 3 + k < count; ++k) {
                m[k] = in[g * 3 + k] & m_mask;
                q[k] = in[g * 3 + k] >> n;
            }
            const uint64_t Q = kIseTab.quint_enc[q[0] + 5 * q[1] + 25 * q[2]];
            uint64_t word = uint64_t(m[0]) |
                            ((Q & 7ULL) << n) |
                            (uint64_t(m[1]) << (n + 3)) |
                            (((Q >> 3) & 3ULL) << (2 * n + 3)) |
                            (uint64_t(m[2]) << (2 * n + 5)) |
                            (((Q >> 5) & 3ULL) << (3 * n + 5));
            const int base = g * grp_bits;
            const int len = min_v(grp_bits, total_bits - base);
            word &= (1ULL << len) - 1ULL;
            if (!reversed) or_bits_fwd(lo, hi, bit_offset + base, word);
            else or_bits_rev(lo, hi, bit_offset + base, len, word);
        }
    } else if (count * n <= 64) {
        uint64_t word = 0;
        for (int i = 0; i < count; ++i) word |= uint64_t(in[i] & m_mask) << (i * n);
        if (!reversed) or_bits_fwd(lo, hi, bit_offset, word);
        else or_bits_rev(lo, hi, bit_offset, count * n, word);
    } else {
        int pos = 0;
        for (int i = 0; i < count; ++i) {
            const uint64_t v = in[i] & m_mask;
            if (!reversed) or_bits_fwd(lo, hi, bit_offset + pos, v);
            else or_bits_rev(lo, hi, bit_offset + pos, n, v);
            pos += n;
        }
    }
}

constexpr uint8_t unquantize_endpoint(int quant_idx, uint8_t val) {
    const QuantDesc& qd = kQuantTable[quant_idx];
    const int n = qd.bits;
    if (!qd.trits && !qd.quints) {
        if (n == 8) return val;
        uint32_t r = 0;
        for (int bit = 7; bit >= 0; --bit) {
            const int src = (n - 1) - ((7 - bit) % n);
            r |= ((uint32_t(val) >> src) & 1u) << bit;
        }
        return uint8_t(r);
    }
    const uint32_t m = val & ((1u << n) - 1u);
    const uint32_t D = val >> n;
    const uint32_t a = m & 1u, b = (m >> 1) & 1u, c = (m >> 2) & 1u;
    const uint32_t d = (m >> 3) & 1u, e = (m >> 4) & 1u, f = (m >> 5) & 1u;
    const uint32_t A = a ? 0x1FFu : 0u;
    uint32_t B = 0, C = 0;
    switch (quant_idx) {
    case 4:  C = 204; B = 0; break;
    case 6:  C = 113; B = 0; break;
    case 7:  C = 93;  B = (b << 8) | (b << 4) | (b << 2) | (b << 1); break;
    case 9:  C = 54;  B = (b << 8) | (b << 3) | (b << 2); break;
    case 10: C = 44;  B = (c << 8) | (b << 7) | (c << 3) | (b << 2) | (c << 1) | b; break;
    case 12: C = 26;  B = (c << 8) | (b << 7) | (c << 2) | (b << 1) | c; break;
    case 13: C = 22;  B = (d << 8) | (c << 7) | (b << 6) | (d << 2) | (c << 1) | b; break;
    case 15: C = 13;  B = (d << 8) | (c << 7) | (b << 6) | (d << 1) | c; break;
    case 16: C = 11;  B = (e << 8) | (d << 7) | (c << 6) | (b << 5) | (e << 1) | d; break;
    case 18: C = 6;   B = (e << 8) | (d << 7) | (c << 6) | (b << 5) | e; break;
    case 19: C = 5;   B = (f << 8) | (e << 7) | (d << 6) | (c << 5) | (b << 4) | f; break;
    default: break;
    }
    uint32_t unq = (D * C + B) ^ A;
    unq = (A & 0x80u) | (unq >> 2);
    return uint8_t(unq & 0xFFu);
}

constexpr uint8_t unquantize_weight(int quant_idx, uint8_t val) {
    const QuantDesc& qd = kQuantTable[quant_idx];
    const int n = qd.bits;
    uint32_t unq = 0;
    if (!qd.trits && !qd.quints) {
        for (int bit = 5; bit >= 0; --bit) {
            const int src = (n - 1) - ((5 - bit) % n);
            unq |= ((uint32_t(val) >> src) & 1u) << bit;
        }
    } else if (quant_idx == 1) {
        constexpr uint8_t kT[3] = {0, 32, 63};
        unq = kT[val];
    } else if (quant_idx == 3) {
        constexpr uint8_t kQ[5] = {0, 16, 32, 47, 63};
        unq = kQ[val];
    } else {
        const uint32_t m = val & ((1u << n) - 1u);
        const uint32_t D = val >> n;
        const uint32_t a = m & 1u, b = (m >> 1) & 1u, c = (m >> 2) & 1u;
        const uint32_t A = a ? 0x7Fu : 0u;
        uint32_t B = 0, C = 0;
        switch (quant_idx) {
        case 4:  C = 50; B = 0; break;
        case 6:  C = 28; B = 0; break;
        case 7:  C = 23; B = (b << 6) | (b << 2) | b; break;
        case 9:  C = 13; B = (b << 6) | (b << 1); break;
        case 10: C = 11; B = (c << 6) | (b << 5) | (c << 1) | b; break;
        default: break;
        }
        unq = (D * C + B) ^ A;
        unq = (A & 0x20u) | (unq >> 2);
    }
    if (unq > 32) unq += 1;
    return uint8_t(unq);
}

constexpr void bit_transfer_signed(int& a, int& b) {
    b >>= 1;
    b |= a & 0x80;
    a >>= 1;
    a &= 0x3F;
    if (a & 0x20) a -= 0x40;
}

struct EncLuts {
    uint8_t ep_unq[21][256];
    uint8_t ep_enc[21][256];
    uint8_t wt_unq[12][64];
    uint8_t wt_enc[12][65];
    uint8_t cem9_base_sym[21][128];
    uint8_t cem9_delta_sym[21][2][65];
};

// Two-pass O(N) nearest-symbol sweeps keep compile-time LUT generation well under 50k constexpr steps.
consteval EncLuts make_enc_luts() {
    auto fill_nearest = [](const uint16_t* sym_of_val, int domain, int query_max, uint8_t* out) {
        int16_t left_v[256]{}, right_v[256]{};
        int16_t cur = -1000;
        for (int t = 0; t <= query_max; ++t) {
            if (t < domain && sym_of_val[t] != 0xFFFFu) cur = int16_t(t);
            left_v[t] = cur;
        }
        cur = 1000;
        for (int t = query_max; t >= 0; --t) {
            if (t < domain && sym_of_val[t] != 0xFFFFu) cur = int16_t(t);
            right_v[t] = cur;
        }
        for (int t = 0; t <= query_max; ++t) {
            const int lv = left_v[t], rv = right_v[t];
            const int dl = (lv >= 0) ? (t - lv) : 9999;
            const int dr = (rv < domain) ? (rv - t) : 9999;
            if (dl < dr || (dl == dr && lv >= 0 && rv < domain && sym_of_val[lv] <= sym_of_val[rv]))
                out[t] = uint8_t(sym_of_val[lv]);
            else
                out[t] = uint8_t(sym_of_val[rv]);
        }
    };

    EncLuts r{};
    for (int qi = 4; qi < 21; ++qi) {
        const int mx = kQuantTable[qi].max_val;
        uint16_t sym_u[256];
        uint16_t sym_b7[128];
        uint16_t sym_d[2][64];
        for (int i = 0; i < 256; ++i) sym_u[i] = 0xFFFFu;
        for (int i = 0; i < 128; ++i) sym_b7[i] = 0xFFFFu;
        for (int hb = 0; hb < 2; ++hb)
            for (int i = 0; i < 64; ++i) sym_d[hb][i] = 0xFFFFu;

        for (int s = 0; s <= mx; ++s) {
            const uint8_t u = unquantize_endpoint(qi, uint8_t(s));
            r.ep_unq[qi][s] = u;
            if (sym_u[u] == 0xFFFFu) sym_u[u] = uint16_t(s);
            const uint8_t b7 = u >> 1;
            if (sym_b7[b7] == 0xFFFFu) sym_b7[b7] = uint16_t(s);
            const int hb = u >> 7;
            const int a_idx = int((u >> 1) & 0x3Fu) - ((u & 0x40u) ? 0x40 : 0) + 32;
            if (sym_d[hb][a_idx] == 0xFFFFu) sym_d[hb][a_idx] = uint16_t(s);
        }

        fill_nearest(sym_u, 256, 255, r.ep_enc[qi]);
        fill_nearest(sym_b7, 128, 127, r.cem9_base_sym[qi]);
        fill_nearest(sym_d[0], 64, 64, r.cem9_delta_sym[qi][0]);
        fill_nearest(sym_d[1], 64, 64, r.cem9_delta_sym[qi][1]);
    }
    for (int qi = 0; qi < 12; ++qi) {
        const int mx = kQuantTable[qi].max_val;
        uint16_t sym_w[65];
        for (int i = 0; i < 65; ++i) sym_w[i] = 0xFFFFu;
        for (int s = 0; s <= mx; ++s) {
            const uint8_t w = unquantize_weight(qi, uint8_t(s));
            r.wt_unq[qi][s] = w;
            if (sym_w[w] == 0xFFFFu) sym_w[w] = uint16_t(s);
        }
        fill_nearest(sym_w, 65, 64, r.wt_enc[qi]);
    }
    return r;
}

constexpr EncLuts kLuts = make_enc_luts();

constexpr uint32_t hash52(uint32_t p) {
    p ^= p >> 15;
    p -= p << 17;
    p += p << 7;
    p += p << 4;
    p ^= p >> 5;
    p += p << 16;
    p ^= p >> 7;
    p ^= p >> 3;
    p ^= p << 6;
    p ^= p >> 17;
    return p;
}

struct AstcMaskTables {
    uint16_t astc2[1024];
    uint32_t astc3[1024];
    uint16_t exact2_mask[1024];
    uint16_t exact2_seed_inv[1024];
    uint16_t u2_mask[438];
    uint16_t u2_seed[438];
    int u2_count;
};

// Khronos section 23.14 4x4 partition masks (small_block = 1, so coordinates shift left by 1).
consteval AstcMaskTables make_astc_masks() {
    auto eval_seed_4x4 = [](int seed, int part_count) -> uint32_t {
        const int s = seed + (part_count - 1) * 1024;
        const uint32_t rnum = hash52(uint32_t(s));
        uint8_t s1 = rnum & 0xFu, s2 = (rnum >> 4) & 0xFu, s3 = (rnum >> 8) & 0xFu, s4 = (rnum >> 12) & 0xFu;
        uint8_t s5 = (rnum >> 16) & 0xFu, s6 = (rnum >> 20) & 0xFu;
        s1 = uint8_t(s1 * s1); s2 = uint8_t(s2 * s2);
        s3 = uint8_t(s3 * s3); s4 = uint8_t(s4 * s4);
        s5 = uint8_t(s5 * s5); s6 = uint8_t(s6 * s6);
        int sh1, sh2;
        if (s & 1) {
            sh1 = (s & 2) ? 4 : 5;
            sh2 = (part_count == 3) ? 6 : 5;
        } else {
            sh1 = (part_count == 3) ? 6 : 5;
            sh2 = (s & 2) ? 4 : 5;
        }
        s1 >>= sh1; s2 >>= sh2; s3 >>= sh1; s4 >>= sh2; s5 >>= sh1; s6 >>= sh2;
        const int ra = int(rnum >> 14), rb = int(rnum >> 10), rc = int(rnum >> 6);
        uint32_t mask = 0;
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 4; ++x) {
                const int idx = y * 4 + x;
                const int sx = x << 1, sy = y << 1;
                const int a = (s1 * sx + s2 * sy + ra) & 0x3F;
                const int b = (s3 * sx + s4 * sy + rb) & 0x3F;
                if (part_count == 2) {
                    if (b > a) mask |= 1u << idx;
                } else {
                    const int c = (s5 * sx + s6 * sy + rc) & 0x3F;
                    const uint32_t p = (a >= b && a >= c) ? 0u : ((b >= c) ? 1u : 2u);
                    mask |= p << (2 * idx);
                }
            }
        }
        return mask;
    };

    AstcMaskTables t{};
    for (int seed = 0; seed < 1024; ++seed) {
        const uint16_t m2 = uint16_t(eval_seed_4x4(seed, 2));
        t.astc2[seed] = m2;
        t.astc3[seed] = eval_seed_4x4(seed, 3);
        if (m2 != 0 && m2 != 0xFFFFu) {
            const uint8_t inv = uint8_t(m2 & 1u);
            const uint16_t canon = inv ? uint16_t(~m2) : m2;
            uint32_t h = (uint32_t(canon) * 0x9E3779B1u) >> 22;
            bool exists = false;
            while (t.exact2_seed_inv[h] & 0x8000u) {
                if (t.exact2_mask[h] == canon) { exists = true; break; }
                h = (h + 1) & 1023u;
            }
            if (!exists) {
                t.exact2_mask[h] = canon;
                t.exact2_seed_inv[h] = uint16_t(0x8000u | (uint16_t(inv) << 14) | seed);
                t.u2_mask[t.u2_count] = m2;
                t.u2_seed[t.u2_count] = uint16_t(seed);
                t.u2_count++;
            }
        }
    }
    return t;
}

constexpr AstcMaskTables kAstcMasks = make_astc_masks();

inline bool lookup_exact_2part(uint16_t mask, int& out_seed, bool& out_part1_is_ones) {
    const bool flip = (mask & 1u) != 0;
    const uint16_t canon = flip ? uint16_t(~mask) : mask;
    uint32_t h = (uint32_t(canon) * 0x9E3779B1u) >> 22;
    while (kAstcMasks.exact2_seed_inv[h] & 0x8000u) {
        if (kAstcMasks.exact2_mask[h] == canon) {
            const uint16_t sv = kAstcMasks.exact2_seed_inv[h];
            out_seed = sv & 0x3FFu;
            const bool seed_inv = ((sv >> 14) & 1u) != 0;
            out_part1_is_ones = (flip == seed_inv);
            return true;
        }
        h = (h + 1) & 1023u;
    }
    return false;
}

// 2D LDR constant-color void-extent block (0xDFC with all-ones extent coordinates and UNORM16 = c * 257).
inline void emit_void_extent_ldr(uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t dst[16]) {
    const uint64_t lo = 0xFFFFFFFFFFFFFDFCULL;
    const uint64_t hi = (uint64_t(r) * 257ULL) |
                        ((uint64_t(g) * 257ULL) << 16) |
                        ((uint64_t(b) * 257ULL) << 32) |
                        ((uint64_t(a) * 257ULL) << 48);
    astc_memcpy(dst, &lo, 8);
    astc_memcpy(dst + 8, &hi, 8);
}

inline bool is_constant_rgba(const uint8_t px[16][4]) {
#if defined(PNT_ARM64_NEON)
    const uint32x4_t r0 = vld1q_u32(reinterpret_cast<const uint32_t*>(px[0]));
    const uint32x4_t r1 = vld1q_u32(reinterpret_cast<const uint32_t*>(px[4]));
    const uint32x4_t r2 = vld1q_u32(reinterpret_cast<const uint32_t*>(px[8]));
    const uint32x4_t r3 = vld1q_u32(reinterpret_cast<const uint32_t*>(px[12]));
    const uint32x4_t b = vdupq_laneq_u32(r0, 0);
    const uint32x4_t d = vorrq_u32(vorrq_u32(veorq_u32(r0, b), veorq_u32(r1, b)),
                                   vorrq_u32(veorq_u32(r2, b), veorq_u32(r3, b)));
    return vmaxvq_u32(d) == 0;
#else
    uint32_t ref;
    astc_memcpy(&ref, px[0], 4);
    for (int t = 1; t < 16; ++t) {
        uint32_t v;
        astc_memcpy(&v, px[t], 4);
        if (v != ref) return false;
    }
    return true;
#endif
}

// 1-partition CEM=8 (Q_4 weights {0, 21, 43, 64} + Q_256 8-bit endpoints).
// Nudging endpoints inward by 1 LSB on spans >= 165 when interior 1/3 or 2/3 weights are used eliminates
// the 21/64 vs 1/3 rounding drift so max error never exceeds 1 LSB.
inline void emit_bc1_4color_fast(uint16_t c0_565, uint16_t c1_565, uint32_t idx32, uint8_t dst[16]) {
    if (idx32 == 0u || idx32 == 0x55555555u || c0_565 == c1_565) {
        const uint16_t c = (idx32 == 0x55555555u) ? c1_565 : c0_565;
        emit_void_extent_ldr(uint8_t(((c >> 11) << 3) | (c >> 13)),
                             uint8_t((((c >> 5) & 63u) << 2) | (((c >> 5) & 63u) >> 4)),
                             uint8_t(((c & 31u) << 3) | ((c & 31u) >> 2)), 255, dst);
        return;
    }

    int c0[3] = {
        int(((c0_565 >> 11) << 3) | (c0_565 >> 13)),
        int((((c0_565 >> 5) & 63u) << 2) | (((c0_565 >> 5) & 63u) >> 4)),
        int(((c0_565 & 31u) << 3) | ((c0_565 & 31u) >> 2)),
    };
    int c1[3] = {
        int(((c1_565 >> 11) << 3) | (c1_565 >> 13)),
        int((((c1_565 >> 5) & 63u) << 2) | (((c1_565 >> 5) & 63u) >> 4)),
        int(((c1_565 & 31u) << 3) | ((c1_565 & 31u) >> 2)),
    };

    if ((idx32 & 0xAAAAAAAAu) != 0u) {
        for (int k = 0; k < 3; ++k) {
            const int d = c1[k] - c0[k];
            if (d >= 165) { c0[k] += 1; c1[k] -= 1; }
            else if (d <= -165) { c0[k] -= 1; c1[k] += 1; }
        }
    }

    // CEM=8 enters blue-contraction whenever R0 + G0 + B0 > R1 + G1 + B1; check after nudging.
    const bool swap_ep = (c0[0] + c0[1] + c0[2]) > (c1[0] + c1[1] + c1[2]);
    if (swap_ep) {
        astc_swap(c0[0], c1[0]);
        astc_swap(c0[1], c1[1]);
        astc_swap(c0[2], c1[2]);
    }

    // BC1 codes {0->0, 1->3, 2->1, 3->2} in ASTC Q_4 {0, 21, 43, 64}.
    const uint32_t lo_b = idx32 & 0x55555555u;
    const uint32_t hi_b = (idx32 >> 1) & 0x55555555u;
    uint32_t astc_w = (lo_b << 1) | (lo_b ^ hi_b);
    if (swap_ep) astc_w = ~astc_w;

    const uint64_t ep48 = uint64_t(uint8_t(c0[0])) | (uint64_t(uint8_t(c1[0])) << 8) |
                          (uint64_t(uint8_t(c0[1])) << 16) | (uint64_t(uint8_t(c1[1])) << 24) |
                          (uint64_t(uint8_t(c0[2])) << 32) | (uint64_t(uint8_t(c1[2])) << 40);
    const uint64_t lo = 0x10042ULL | (ep48 << 17);
    const uint64_t hi = (ep48 >> 47) | (uint64_t(astc_bitrev32(astc_w)) << 32);
    astc_memcpy(dst, &lo, 8);
    astc_memcpy(dst + 8, &hi, 8);
}

struct AstcCandidate {
    uint8_t num_parts;
    bool dual_plane;
    uint8_t cem;
    uint8_t ccs;
    uint8_t wt_quant_idx;
    uint8_t ep_quant_idx;
    uint16_t part_seed;
    uint8_t ep_syms[18];
    uint8_t wt_syms[32];

    void pack(uint8_t dst[16]) const {
        const int num_ep_values = num_parts * (((cem >> 2) + 1) * 2);
        const int num_weights = dual_plane ? 32 : 16;
        uint64_t lo = make_bm_4x4(wt_quant_idx, dual_plane) | (uint64_t(num_parts - 1) << 11);
        uint64_t hi = 0;
        if (num_parts == 1) {
            lo |= uint64_t(cem) << 13;
            encode_ise_fast(lo, hi, 17, ep_quant_idx, num_ep_values, false, ep_syms);
        } else {
            lo |= (uint64_t(part_seed) << 13) | (uint64_t(cem << 2) << 23);
            encode_ise_fast(lo, hi, 29, ep_quant_idx, num_ep_values, false, ep_syms);
        }
        if (dual_plane) {
            const int wbits = ise_bit_count(wt_quant_idx, 32);
            or_bits_fwd(lo, hi, 126 - wbits, uint64_t(ccs & 3));
        }
        encode_ise_fast(lo, hi, 0, wt_quant_idx, num_weights, true, wt_syms);
        astc_memcpy(dst, &lo, 8);
        astc_memcpy(dst + 8, &hi, 8);
    }
};

inline int select_ep_quant(int num_parts, bool dual_plane, int cem, int wt_quant_idx) {
    const int num_ep_values = num_parts * (((cem >> 2) + 1) * 2);
    const int config_bits = ((num_parts == 1) ? 17 : 29) + (dual_plane ? 2 : 0);
    const int weight_bits = ise_bit_count(wt_quant_idx, dual_plane ? 32 : 16);
    const int remaining_bits = 128 - config_bits - weight_bits;
    for (int qi = 20; qi >= 4; --qi) {
        if (ise_bit_count(qi, num_ep_values) <= remaining_bits) return qi;
    }
    return 4;
}

inline void fit_partition_endpoints(const uint8_t px[16][4], uint16_t mask, int nch,
                                    uint8_t e0[4], uint8_t e1[4]) {
    if (mask == 0) {
        for (int c = 0; c < 4; ++c) e0[c] = e1[c] = (c == 3 ? 255 : 0);
        return;
    }
    uint8_t mn[4] = {255, 255, 255, 255}, mx[4] = {0, 0, 0, 0};
    int sum[4]{}, cnt = 0;
    for (uint32_t m = mask; m; m &= m - 1) {
        const int t = astc_ctz(m);
        cnt++;
        for (int c = 0; c < nch; ++c) {
            mn[c] = min_v(mn[c], px[t][c]);
            mx[c] = max_v(mx[c], px[t][c]);
            sum[c] += px[t][c];
        }
    }
    int dom = 0, max_span = -1;
    for (int c = 0; c < nch; ++c) {
        const int sp = int(mx[c]) - int(mn[c]);
        if (sp > max_span) { max_span = sp; dom = c; }
    }
    for (int c = 0; c < 4; ++c) {
        if (c >= nch) { e0[c] = e1[c] = 255; continue; }
        e0[c] = mn[c];
        e1[c] = mx[c];
    }
    if (max_span == 0) return;

    for (int c = 0; c < nch; ++c) {
        if (c == dom) continue;
        int cov = 0;
        for (uint32_t m = mask; m; m &= m - 1) {
            const int t = astc_ctz(m);
            cov += (int(px[t][dom]) * cnt - sum[dom]) * (int(px[t][c]) * cnt - sum[c]);
        }
        if (cov < 0) astc_swap(e0[c], e1[c]);
    }

    int den = 0;
    for (int c = 0; c < nch; ++c) {
        const int d = int(e1[c]) - int(e0[c]);
        den += d * d;
    }
    if (den <= 0) return;

    int saa = 0, sbb = 0, sab = 0;
    int sax[4]{}, sbx[4]{};
    for (uint32_t m = mask; m; m &= m - 1) {
        const int t = astc_ctz(m);
        int num = 0;
        for (int c = 0; c < nch; ++c) num += (int(px[t][c]) - int(e0[c])) * (int(e1[c]) - int(e0[c]));
        const int b = clamp_v((num * 64 + (den >> 1)) / den, 0, 64);
        const int a = 64 - b;
        saa += a * a;
        sbb += b * b;
        sab += a * b;
        for (int c = 0; c < nch; ++c) {
            sax[c] += a * int(px[t][c]);
            sbx[c] += b * int(px[t][c]);
        }
    }
    const int64_t det = int64_t(saa) * int64_t(sbb) - int64_t(sab) * int64_t(sab);
    if (det > 0) {
        for (int c = 0; c < nch; ++c) {
            const int64_t n0 = (int64_t(sbb) * int64_t(sax[c]) - int64_t(sab) * int64_t(sbx[c])) * 64;
            const int64_t n1 = (int64_t(saa) * int64_t(sbx[c]) - int64_t(sab) * int64_t(sax[c])) * 64;
            e0[c] = uint8_t(clamp_v(int((n0 + (n0 >= 0 ? det / 2 : -det / 2)) / det), 0, 255));
            e1[c] = uint8_t(clamp_v(int((n1 + (n1 >= 0 ? det / 2 : -det / 2)) / det), 0, 255));
        }
    }
}

// Quantize endpoints for CEM 4/8/9/12/13 and enforce post-unquantization sum ordering so direct and
// base+offset modes never drift into ASTC blue-contraction.
inline bool quantize_part_cem(int cem, int qi, const uint8_t in0[4], const uint8_t in1[4],
                              uint8_t* out_syms, uint8_t u0[4], uint8_t u1[4]) {
    if (cem == 4) {
        const int l0 = (int(in0[0]) + int(in0[1]) + int(in0[2]) + 1) / 3;
        const int l1 = (int(in1[0]) + int(in1[1]) + int(in1[2]) + 1) / 3;
        out_syms[0] = kLuts.ep_enc[qi][l0];
        out_syms[1] = kLuts.ep_enc[qi][l1];
        out_syms[2] = kLuts.ep_enc[qi][in0[3]];
        out_syms[3] = kLuts.ep_enc[qi][in1[3]];
        u0[0] = u0[1] = u0[2] = kLuts.ep_unq[qi][out_syms[0]];
        u1[0] = u1[1] = u1[2] = kLuts.ep_unq[qi][out_syms[1]];
        u0[3] = kLuts.ep_unq[qi][out_syms[2]];
        u1[3] = kLuts.ep_unq[qi][out_syms[3]];
        return true;
    }

    if (cem == 8 || cem == 12) {
        const int nch = (cem == 12) ? 4 : 3;
        uint8_t s0[4], s1[4];
        for (int c = 0; c < nch; ++c) {
            s0[c] = kLuts.ep_enc[qi][in0[c]];
            s1[c] = kLuts.ep_enc[qi][in1[c]];
            u0[c] = kLuts.ep_unq[qi][s0[c]];
            u1[c] = kLuts.ep_unq[qi][s1[c]];
        }
        if (nch == 3) u0[3] = u1[3] = 255;
        if (int(u0[0]) + int(u0[1]) + int(u0[2]) > int(u1[0]) + int(u1[1]) + int(u1[2])) {
            for (int c = 0; c < nch; ++c) {
                astc_swap(s0[c], s1[c]);
                astc_swap(u0[c], u1[c]);
            }
        }
        for (int c = 0; c < nch; ++c) {
            out_syms[2 * c + 0] = s0[c];
            out_syms[2 * c + 1] = s1[c];
        }
        return true;
    }

    if (cem == 9 || cem == 13) {
        const int nch = (cem == 13) ? 4 : 3;
        uint8_t a0[4], a1[4];
        astc_memcpy(a0, in0, 4);
        astc_memcpy(a1, in1, 4);
        if (int(a0[0]) + int(a0[1]) + int(a0[2]) > int(a1[0]) + int(a1[1]) + int(a1[2]))
            astc_swap(a0, a1);

        int dv[8]{};
        for (int c = 0; c < nch; ++c) {
            const int d = int(a1[c]) - int(a0[c]);
            if (d < -32 || d > 31) return false;
            const int hb = a0[c] >> 7;
            const uint8_t s_base = kLuts.cem9_base_sym[qi][a0[c] & 0x7Fu];
            const uint8_t s_delt = kLuts.cem9_delta_sym[qi][hb][d + 32];
            out_syms[2 * c + 0] = s_base;
            out_syms[2 * c + 1] = s_delt;
            dv[2 * c + 0] = kLuts.ep_unq[qi][s_base];
            dv[2 * c + 1] = kLuts.ep_unq[qi][s_delt];
            bit_transfer_signed(dv[2 * c + 1], dv[2 * c + 0]);
        }
        if (dv[1] + dv[3] + dv[5] < 0) return false;
        for (int c = 0; c < nch; ++c) {
            u0[c] = uint8_t(clamp_v(dv[2 * c], 0, 255));
            u1[c] = uint8_t(clamp_v(dv[2 * c] + dv[2 * c + 1], 0, 255));
        }
        if (nch == 3) u0[3] = u1[3] = 255;
        return true;
    }
    return false;
}

inline void try_single_plane_cand(const uint8_t px[16][4], int num_parts, int part_seed,
                                  const uint8_t pmap[16], int cem, int wt_quant_idx,
                                  const uint8_t e0[3][4], const uint8_t e1[3][4],
                                  uint32_t& best_err, AstcCandidate& best_cand) {
    const int ep_qi = select_ep_quant(num_parts, false, cem, wt_quant_idx);
    const int nvals_per_part = ((cem >> 2) + 1) * 2;
    const int nch = (cem == 4 || cem == 12 || cem == 13) ? 4 : 3;

    uint8_t ep_syms[18];
    uint8_t u0[3][4]{}, u1[3][4]{};
    int32_t den[4]{};
    uint32_t inv_den[4]{};
    for (int p = 0; p < num_parts; ++p) {
        if (!quantize_part_cem(cem, ep_qi, e0[p], e1[p], ep_syms + p * nvals_per_part, u0[p], u1[p])) return;
        int d2 = 0;
        for (int c = 0; c < nch; ++c) {
            const int d = int(u1[p][c]) - int(u0[p][c]);
            d2 += d * d;
        }
        den[p] = d2;
        inv_den[p] = d2 > 0 ? (((64u << 16) + uint32_t(d2 >> 1)) / uint32_t(d2)) : 0u;
    }

    uint8_t wt_syms[16];
#if defined(PNT_ARM64_NEON)
    const uint8x16x4_t v_px = vld4q_u8(&px[0][0]);
    const uint8x16_t v_p = vld1q_u8(pmap);
    const uint8_t tab0_b[16] = {
        u0[0][0], u0[1][0], u0[2][0], 0, u0[0][1], u0[1][1], u0[2][1], 0,
        u0[0][2], u0[1][2], u0[2][2], 0, u0[0][3], u0[1][3], u0[2][3], 0,
    };
    const uint8_t tab1_b[16] = {
        u1[0][0], u1[1][0], u1[2][0], 0, u1[0][1], u1[1][1], u1[2][1], 0,
        u1[0][2], u1[1][2], u1[2][2], 0, u1[0][3], u1[1][3], u1[2][3], 0,
    };
    const uint8x16_t tab0 = vld1q_u8(tab0_b);
    const uint8x16_t tab1 = vld1q_u8(tab1_b);
    const uint8x16_t v_p1 = vaddq_u8(v_p, vdupq_n_u8(4));
    const uint8x16_t v_p2 = vaddq_u8(v_p, vdupq_n_u8(8));
    const uint8x16_t v_p3 = vaddq_u8(v_p, vdupq_n_u8(12));
    const uint8x16_t u0_c[4] = {
        vqtbl1q_u8(tab0, v_p), vqtbl1q_u8(tab0, v_p1),
        vqtbl1q_u8(tab0, v_p2), vqtbl1q_u8(tab0, v_p3),
    };
    const uint8x16_t u1_c[4] = {
        vqtbl1q_u8(tab1, v_p), vqtbl1q_u8(tab1, v_p1),
        vqtbl1q_u8(tab1, v_p2), vqtbl1q_u8(tab1, v_p3),
    };

    int32x4_t num0 = vdupq_n_s32(0), num1 = vdupq_n_s32(0);
    int32x4_t num2 = vdupq_n_s32(0), num3 = vdupq_n_s32(0);
    for (int c = 0; c < nch; ++c) {
        const int16x8_t diff_lo = vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(v_px.val[c]), vget_low_u8(u0_c[c])));
        const int16x8_t dir_lo = vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(u1_c[c]), vget_low_u8(u0_c[c])));
        num0 = vmlal_s16(num0, vget_low_s16(diff_lo), vget_low_s16(dir_lo));
        num1 = vmlal_s16(num1, vget_high_s16(diff_lo), vget_high_s16(dir_lo));

        const int16x8_t diff_hi = vreinterpretq_s16_u16(vsubl_u8(vget_high_u8(v_px.val[c]), vget_high_u8(u0_c[c])));
        const int16x8_t dir_hi = vreinterpretq_s16_u16(vsubl_u8(vget_high_u8(u1_c[c]), vget_high_u8(u0_c[c])));
        num2 = vmlal_s16(num2, vget_low_s16(diff_hi), vget_low_s16(dir_hi));
        num3 = vmlal_s16(num3, vget_high_s16(diff_hi), vget_high_s16(dir_hi));
    }

    const uint8x16_t tab_den = vreinterpretq_u8_s32(vld1q_s32(den));
    const uint8x16_t tab_inv = vreinterpretq_u8_u32(vld1q_u32(inv_den));
    const uint8x16_t v_p4 = vshlq_n_u8(v_p, 2);
    const uint8x16_t v_0123 = vreinterpretq_u8_u32(vdupq_n_u32(0x03020100u));
    static constexpr uint8_t kRep0[16] = {0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3};
    const uint8x16_t rep0 = vld1q_u8(kRep0);
    const int32x4_t v_zero = vdupq_n_s32(0);
    const uint32x4_t v_half = vdupq_n_u32(0x8000u);
    const uint32x4_t v_64 = vdupq_n_u32(64u);

    auto project4 = [&](int32x4_t num, uint8x16_t rep) -> uint32x4_t {
        const uint8x16_t bidx = vaddq_u8(vqtbl1q_u8(v_p4, rep), v_0123);
        const int32x4_t vd = vreinterpretq_s32_u8(vqtbl1q_u8(tab_den, bidx));
        const uint32x4_t vi = vreinterpretq_u32_u8(vqtbl1q_u8(tab_inv, bidx));
        const uint32x4_t m_le0 = vcleq_s32(num, v_zero);
        const uint32x4_t m_ged = vcgeq_s32(num, vd);
        // Clamping num to [0, den] bounds num * inv_den + 0x8000 <= 4,357,122, matching int64_t scalar math bit-for-bit.
        const uint32x4_t num_c = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(num, v_zero), vd));
        uint32x4_t w = vminq_u32(vshrq_n_u32(vaddq_u32(vmulq_u32(num_c, vi), v_half), 16), v_64);
        w = vbslq_u32(m_ged, v_64, w);
        return vbslq_u32(m_le0, vdupq_n_u32(0), w);
    };

    const uint32x4_t w0 = project4(num0, rep0);
    const uint32x4_t w1 = project4(num1, vaddq_u8(rep0, vdupq_n_u8(4)));
    const uint32x4_t w2 = project4(num2, vaddq_u8(rep0, vdupq_n_u8(8)));
    const uint32x4_t w3 = project4(num3, vaddq_u8(rep0, vdupq_n_u8(12)));
    const uint8x16_t v_w64 = vcombine_u8(vmovn_u16(vcombine_u16(vmovn_u32(w0), vmovn_u32(w1))),
                                         vmovn_u16(vcombine_u16(vmovn_u32(w2), vmovn_u32(w3))));

    const uint8_t* wenc_p = kLuts.wt_enc[wt_quant_idx];
    const uint8x16x4_t tab_wenc = {{
        vld1q_u8(wenc_p + 0), vld1q_u8(wenc_p + 16), vld1q_u8(wenc_p + 32), vld1q_u8(wenc_p + 48)}};
    uint8x16_t v_ws = vqtbl4q_u8(tab_wenc, v_w64);
    v_ws = vbslq_u8(vceqq_u8(v_w64, vdupq_n_u8(64)), vdupq_n_u8(wenc_p[64]), v_ws);
    vst1q_u8(wt_syms, v_ws);

    const uint8_t* wunq_p = kLuts.wt_unq[wt_quant_idx];
    const uint8x16x2_t tab_wunq = {{vld1q_u8(wunq_p + 0), vld1q_u8(wunq_p + 16)}};
    const uint8x16_t v_w = vqtbl2q_u8(tab_wunq, v_ws);
    const uint8x16_t v_64mw = vsubq_u8(vdupq_n_u8(64), v_w);

    uint32x4_t err_acc = vdupq_n_u32(0);
    for (int c = 0; c < 4; ++c) {
        uint16x8_t acc_lo = vmull_u8(vget_low_u8(v_64mw), vget_low_u8(u0_c[c]));
        acc_lo = vmlal_u8(acc_lo, vget_low_u8(v_w), vget_low_u8(u1_c[c]));
        uint16x8_t acc_hi = vmull_high_u8(v_64mw, u0_c[c]);
        acc_hi = vmlal_high_u8(acc_hi, v_w, u1_c[c]);
        const uint8x16_t pred = vcombine_u8(vrshrn_n_u16(acc_lo, 6), vrshrn_n_u16(acc_hi, 6));
        const uint8x16_t ad = vabdq_u8(pred, v_px.val[c]);
        err_acc = vpadalq_u16(err_acc, vmull_u8(vget_low_u8(ad), vget_low_u8(ad)));
        err_acc = vpadalq_u16(err_acc, vmull_high_u8(ad, ad));
    }
    const uint32_t err = vaddvq_u32(err_acc);
    if (err >= best_err) return;
#else
    uint32_t err = 0;
    for (int t = 0; t < 16; ++t) {
        const int p = pmap[t];
        uint8_t ws = 0;
        if (den[p] > 0) {
            int num = 0;
            for (int c = 0; c < nch; ++c) num += (int(px[t][c]) - int(u0[p][c])) * (int(u1[p][c]) - int(u0[p][c]));
            const int w64 = num <= 0 ? 0 : (num >= den[p] ? 64 : min_v(int((int64_t(num) * int64_t(inv_den[p]) + 0x8000) >> 16), 64));
            ws = kLuts.wt_enc[wt_quant_idx][w64];
        }
        wt_syms[t] = ws;
        const int w = kLuts.wt_unq[wt_quant_idx][ws];
        for (int c = 0; c < 4; ++c) {
            const int pred = ((64 - w) * int(u0[p][c]) + w * int(u1[p][c]) + 32) >> 6;
            const int d = pred - int(px[t][c]);
            err += uint32_t(d * d);
        }
        if (err >= best_err) return;
    }
#endif

    best_err = err;
    best_cand.num_parts = uint8_t(num_parts);
    best_cand.dual_plane = false;
    best_cand.cem = uint8_t(cem);
    best_cand.ccs = 0;
    best_cand.wt_quant_idx = uint8_t(wt_quant_idx);
    best_cand.ep_quant_idx = uint8_t(ep_qi);
    best_cand.part_seed = uint16_t(part_seed);
    astc_memcpy(best_cand.ep_syms, ep_syms, num_parts * nvals_per_part);
    astc_memcpy(best_cand.wt_syms, wt_syms, 16);
}

inline void try_dual_plane_cand(const uint8_t px[16][4], int cem, int ccs, int wt_quant_idx,
                                const uint8_t e0[4], const uint8_t e1[4],
                                uint32_t& best_err, AstcCandidate& best_cand) {
    const int ep_qi = select_ep_quant(1, true, cem, wt_quant_idx);
    const int nvals = ((cem >> 2) + 1) * 2;
    const int nch = (cem == 4 || cem == 12 || cem == 13) ? 4 : 3;

    uint8_t ep_syms[8], u0[4], u1[4];
    if (!quantize_part_cem(cem, ep_qi, e0, e1, ep_syms, u0, u1)) return;

    const int d_ccs = int(u1[ccs]) - int(u0[ccs]);
    int den0 = 0;
    for (int c = 0; c < nch; ++c) {
        if (c == ccs) continue;
        const int d = int(u1[c]) - int(u0[c]);
        den0 += d * d;
    }
    const uint32_t inv_den0 = den0 > 0 ? (((64u << 16) + uint32_t(den0 >> 1)) / uint32_t(den0)) : 0u;
    const int abs_d_ccs = abs_i(d_ccs);
    const uint32_t inv_dccs = abs_d_ccs > 0 ? (((64u << 16) + uint32_t(abs_d_ccs >> 1)) / uint32_t(abs_d_ccs)) : 0u;

    uint8_t wt_syms[32];
#if defined(PNT_ARM64_NEON)
    const uint8x16x4_t v_px = vld4q_u8(&px[0][0]);
    const int32x4_t v_zero = vdupq_n_s32(0);
    const uint32x4_t v_half = vdupq_n_u32(0x8000u);
    const uint32x4_t v_64 = vdupq_n_u32(64u);

    uint8x16_t v_w0_64 = vdupq_n_u8(0);
    if (den0 > 0) {
        int32x4_t num0 = vdupq_n_s32(0), num1 = vdupq_n_s32(0);
        int32x4_t num2 = vdupq_n_s32(0), num3 = vdupq_n_s32(0);
        for (int c = 0; c < nch; ++c) {
            if (c == ccs) continue;
            const uint8x8_t u0_v = vdup_n_u8(u0[c]);
            const int16x4_t dir_v = vdup_n_s16(int16_t(int(u1[c]) - int(u0[c])));
            const int16x8_t diff_lo = vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(v_px.val[c]), u0_v));
            const int16x8_t diff_hi = vreinterpretq_s16_u16(vsubl_u8(vget_high_u8(v_px.val[c]), u0_v));
            num0 = vmlal_s16(num0, vget_low_s16(diff_lo), dir_v);
            num1 = vmlal_s16(num1, vget_high_s16(diff_lo), dir_v);
            num2 = vmlal_s16(num2, vget_low_s16(diff_hi), dir_v);
            num3 = vmlal_s16(num3, vget_high_s16(diff_hi), dir_v);
        }
        const int32x4_t vd = vdupq_n_s32(den0);
        const uint32x4_t vi = vdupq_n_u32(inv_den0);
        auto proj0 = [&](int32x4_t num) -> uint32x4_t {
            const uint32x4_t m_le0 = vcleq_s32(num, v_zero);
            const uint32x4_t m_ged = vcgeq_s32(num, vd);
            const uint32x4_t num_c = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(num, v_zero), vd));
            uint32x4_t w = vminq_u32(vshrq_n_u32(vaddq_u32(vmulq_u32(num_c, vi), v_half), 16), v_64);
            w = vbslq_u32(m_ged, v_64, w);
            return vbslq_u32(m_le0, vdupq_n_u32(0), w);
        };
        v_w0_64 = vcombine_u8(vmovn_u16(vcombine_u16(vmovn_u32(proj0(num0)), vmovn_u32(proj0(num1)))),
                              vmovn_u16(vcombine_u16(vmovn_u32(proj0(num2)), vmovn_u32(proj0(num3)))));
    }

    uint8x16_t v_w1_64 = vdupq_n_u8(0);
    if (d_ccs != 0) {
        const uint8x8_t u0_ccs = vdup_n_u8(u0[ccs]);
        const uint8x16_t px_ccs = v_px.val[ccs];
        int16x8_t n_lo, n_hi;
        if (d_ccs > 0) {
            n_lo = vreinterpretq_s16_u16(vsubl_u8(vget_low_u8(px_ccs), u0_ccs));
            n_hi = vreinterpretq_s16_u16(vsubl_u8(vget_high_u8(px_ccs), u0_ccs));
        } else {
            n_lo = vreinterpretq_s16_u16(vsubl_u8(u0_ccs, vget_low_u8(px_ccs)));
            n_hi = vreinterpretq_s16_u16(vsubl_u8(u0_ccs, vget_high_u8(px_ccs)));
        }
        const int16x8_t vad16 = vdupq_n_s16(int16_t(abs_d_ccs));
        const uint16x8_t m_le_lo = vcleq_s16(n_lo, vdupq_n_s16(0));
        const uint16x8_t m_le_hi = vcleq_s16(n_hi, vdupq_n_s16(0));
        const uint16x8_t m_ge_lo = vcgeq_s16(n_lo, vad16);
        const uint16x8_t m_ge_hi = vcgeq_s16(n_hi, vad16);
        const uint16x8_t c_lo = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(n_lo, vdupq_n_s16(0)), vad16));
        const uint16x8_t c_hi = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(n_hi, vdupq_n_s16(0)), vad16));
        const uint32x4_t vi1 = vdupq_n_u32(inv_dccs);
        auto proj1_half = [&](uint16x8_t c16, uint16x8_t mle, uint16x8_t mge) -> uint8x8_t {
            const uint32x4_t p_lo = vminq_u32(vshrq_n_u32(vaddq_u32(vmulq_u32(vmovl_u16(vget_low_u16(c16)), vi1), v_half), 16), v_64);
            const uint32x4_t p_hi = vminq_u32(vshrq_n_u32(vaddq_u32(vmulq_u32(vmovl_high_u16(c16), vi1), v_half), 16), v_64);
            uint16x8_t w16 = vcombine_u16(vmovn_u32(p_lo), vmovn_u32(p_hi));
            w16 = vbslq_u16(mge, vdupq_n_u16(64), w16);
            w16 = vbslq_u16(mle, vdupq_n_u16(0), w16);
            return vmovn_u16(w16);
        };
        v_w1_64 = vcombine_u8(proj1_half(c_lo, m_le_lo, m_ge_lo), proj1_half(c_hi, m_le_hi, m_ge_hi));
    }

    const uint8_t* wenc_p = kLuts.wt_enc[wt_quant_idx];
    const uint8x16x4_t tab_wenc = {{
        vld1q_u8(wenc_p + 0), vld1q_u8(wenc_p + 16), vld1q_u8(wenc_p + 32), vld1q_u8(wenc_p + 48)}};
    const uint8x16_t v_64_u8 = vdupq_n_u8(64);
    const uint8x16_t v_max_ws = vdupq_n_u8(wenc_p[64]);
    const uint8x16_t v_ws0 = vbslq_u8(vceqq_u8(v_w0_64, v_64_u8), v_max_ws, vqtbl4q_u8(tab_wenc, v_w0_64));
    const uint8x16_t v_ws1 = vbslq_u8(vceqq_u8(v_w1_64, v_64_u8), v_max_ws, vqtbl4q_u8(tab_wenc, v_w1_64));
    const uint8x16x2_t v_ws_pair = {{v_ws0, v_ws1}};
    vst2q_u8(wt_syms, v_ws_pair);

    const uint8_t* wunq_p = kLuts.wt_unq[wt_quant_idx];
    const uint8x16x2_t tab_wunq = {{vld1q_u8(wunq_p + 0), vld1q_u8(wunq_p + 16)}};
    const uint8x16_t v_uw0 = vqtbl2q_u8(tab_wunq, v_ws0);
    const uint8x16_t v_uw1 = vqtbl2q_u8(tab_wunq, v_ws1);
    const uint8x16_t v_64mw0 = vsubq_u8(v_64_u8, v_uw0);
    const uint8x16_t v_64mw1 = vsubq_u8(v_64_u8, v_uw1);

    uint32x4_t err_acc = vdupq_n_u32(0);
    for (int c = 0; c < 4; ++c) {
        const uint8x16_t vw = (c == ccs) ? v_uw1 : v_uw0;
        const uint8x16_t v64mw = (c == ccs) ? v_64mw1 : v_64mw0;
        const uint8x8_t vu0 = vdup_n_u8(u0[c]);
        const uint8x8_t vu1 = vdup_n_u8(u1[c]);
        uint16x8_t acc_lo = vmull_u8(vget_low_u8(v64mw), vu0);
        acc_lo = vmlal_u8(acc_lo, vget_low_u8(vw), vu1);
        uint16x8_t acc_hi = vmull_u8(vget_high_u8(v64mw), vu0);
        acc_hi = vmlal_u8(acc_hi, vget_high_u8(vw), vu1);
        const uint8x16_t pred = vcombine_u8(vrshrn_n_u16(acc_lo, 6), vrshrn_n_u16(acc_hi, 6));
        const uint8x16_t ad = vabdq_u8(pred, v_px.val[c]);
        err_acc = vpadalq_u16(err_acc, vmull_u8(vget_low_u8(ad), vget_low_u8(ad)));
        err_acc = vpadalq_u16(err_acc, vmull_high_u8(ad, ad));
    }
    const uint32_t err = vaddvq_u32(err_acc);
    if (err >= best_err) return;
#else
    uint32_t err = 0;
    for (int t = 0; t < 16; ++t) {
        int w0_64 = 0;
        if (den0 > 0) {
            int num0 = 0;
            for (int c = 0; c < nch; ++c) {
                if (c == ccs) continue;
                num0 += (int(px[t][c]) - int(u0[c])) * (int(u1[c]) - int(u0[c]));
            }
            w0_64 = num0 <= 0 ? 0 : (num0 >= den0 ? 64 : min_v(int((int64_t(num0) * int64_t(inv_den0) + 0x8000) >> 16), 64));
        }
        int w1_64 = 0;
        if (d_ccs != 0) {
            const int num1 = (d_ccs > 0) ? (int(px[t][ccs]) - int(u0[ccs])) : (int(u0[ccs]) - int(px[t][ccs]));
            w1_64 = num1 <= 0 ? 0 : (num1 >= abs_d_ccs ? 64 : min_v(int((int64_t(num1) * int64_t(inv_dccs) + 0x8000) >> 16), 64));
        }
        const uint8_t ws0 = kLuts.wt_enc[wt_quant_idx][w0_64];
        const uint8_t ws1 = kLuts.wt_enc[wt_quant_idx][w1_64];
        wt_syms[2 * t + 0] = ws0;
        wt_syms[2 * t + 1] = ws1;
        const int uw0 = kLuts.wt_unq[wt_quant_idx][ws0];
        const int uw1 = kLuts.wt_unq[wt_quant_idx][ws1];
        for (int c = 0; c < 4; ++c) {
            const int w = (c == ccs) ? uw1 : uw0;
            const int pred = ((64 - w) * int(u0[c]) + w * int(u1[c]) + 32) >> 6;
            const int d = pred - int(px[t][c]);
            err += uint32_t(d * d);
        }
        if (err >= best_err) return;
    }
#endif

    best_err = err;
    best_cand.num_parts = 1;
    best_cand.dual_plane = true;
    best_cand.cem = uint8_t(cem);
    best_cand.ccs = uint8_t(ccs);
    best_cand.wt_quant_idx = uint8_t(wt_quant_idx);
    best_cand.ep_quant_idx = uint8_t(ep_qi);
    best_cand.part_seed = 0;
    astc_memcpy(best_cand.ep_syms, ep_syms, nvals);
    astc_memcpy(best_cand.wt_syms, wt_syms, 32);
}

inline void extract_bc7_endpoints(const uint8_t block[16], int mode, uint8_t e0[3][4], uint8_t e1[3][4],
                                  int& out_shape, int& out_rot) {
    const AstcMode7 m = kAstcModes7[mode];
    uint64_t lo, hi;
    astc_memcpy(&lo, block, 8);
    astc_memcpy(&hi, block + 8, 8);
    struct Cur {
        uint64_t lo, hi;
        uint32_t get(int n) {
            if (n == 0) return 0;
            const uint32_t v = uint32_t(lo) & ((1u << n) - 1u);
            lo = (lo >> n) | (hi << (64 - n));
            hi >>= n;
            return v;
        }
    } cur{lo, hi};
    cur.get(mode + 1);
    out_shape = int(cur.get(m.shape));
    out_rot = int(cur.get(m.rotation));
    cur.get(m.selector);
    const int ends = m.parts * 2;
    uint8_t e[6][4]{};
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i < ends; ++i) e[i][c] = uint8_t(cur.get(m.color));
    for (int i = 0; i < ends; ++i) e[i][3] = m.alpha ? uint8_t(cur.get(m.alpha)) : 255;
    const int plen = m.own_p ? ends : (m.shared_p ? m.parts : 0);
    if (plen != 0) {
        const uint32_t pbits = cur.get(plen);
        for (int i = 0; i < ends; ++i) {
            const uint8_t pb = uint8_t((pbits >> (m.own_p ? i : (i >> 1))) & 1u);
            for (int c = 0; c < (m.alpha ? 4 : 3); ++c) e[i][c] = uint8_t((e[i][c] << 1) | pb);
        }
    }
    const int cb = m.color + (m.own_p || m.shared_p ? 1 : 0);
    const int ab = m.alpha ? (m.alpha + (m.own_p || m.shared_p ? 1 : 0)) : 0;
    for (int i = 0; i < ends; ++i) {
        for (int c = 0; c < 3; ++c) {
            const uint32_t v = uint32_t(e[i][c]) << (8 - cb);
            e[i][c] = uint8_t(v | (v >> cb));
        }
        if (ab != 0) {
            const uint32_t v = uint32_t(e[i][3]) << (8 - ab);
            e[i][3] = uint8_t(v | (v >> ab));
        }
        if (out_rot) astc_swap(e[i][3], e[i][out_rot - 1]);
    }
    for (int p = 0; p < m.parts; ++p) {
        astc_memcpy(e0[p], e[2 * p], 4);
        astc_memcpy(e1[p], e[2 * p + 1], 4);
    }
}

// Nearest ASTC Q_4 {0, 21, 43, 64} index for BC7 3-bit weights {0, 9, 18, 27, 37, 46, 55, 64} is (w >> 1).
inline uint32_t map_3bit_to_2bit_weights(uint64_t idx48) {
    uint32_t out = 0;
    for (int t = 0; t < 16; ++t) out |= uint32_t((idx48 >> (3 * t + 1)) & 3ULL) << (2 * t);
    return out;
}

struct Bc2AlphaLut {
    uint8_t w[16][16];  // [span4 0..15][delta4 0..15] -> nearest 2-bit ASTC Q_4 weight {0, 21, 43, 64}
};
consteval Bc2AlphaLut make_bc2_alpha_lut() {
    constexpr int kQ4[4] = {0, 21, 43, 64};
    Bc2AlphaLut r{};
    for (int sp = 1; sp < 16; ++sp) {
        for (int d = 0; d <= sp; ++d) {
            const int target = (d * 64 + (sp >> 1)) / sp;
            int best_w = 0, best_err = 999;
            for (int w = 0; w < 4; ++w) {
                const int err = abs_i(target - kQ4[w]);
                if (err < best_err) { best_err = err; best_w = w; }
            }
            r.w[sp][d] = uint8_t(best_w);
        }
    }
    return r;
}
constexpr Bc2AlphaLut kBc2AlphaLut = make_bc2_alpha_lut();

inline uint64_t pack_8_q48(const uint8_t ep[8]) {
    const uint64_t T0 = kIseTab.trit_enc[(ep[0] >> 4) + 3 * (ep[1] >> 4) + 9 * (ep[2] >> 4) + 27 * (ep[3] >> 4) + 81 * (ep[4] >> 4)];
    const uint64_t T1 = kIseTab.trit_enc[(ep[5] >> 4) + 3 * (ep[6] >> 4) + 9 * (ep[7] >> 4)];
    const uint64_t g0 = uint64_t(ep[0] & 0xFu) | ((T0 & 3ULL) << 4) |
                        (uint64_t(ep[1] & 0xFu) << 6) | (((T0 >> 2) & 3ULL) << 10) |
                        (uint64_t(ep[2] & 0xFu) << 12) | (((T0 >> 4) & 1ULL) << 16) |
                        (uint64_t(ep[3] & 0xFu) << 17) | (((T0 >> 5) & 3ULL) << 21) |
                        (uint64_t(ep[4] & 0xFu) << 23) | (((T0 >> 7) & 1ULL) << 27);
    const uint64_t g1 = (uint64_t(ep[5] & 0xFu) | ((T1 & 3ULL) << 4) |
                         (uint64_t(ep[6] & 0xFu) << 6) | (((T1 >> 2) & 3ULL) << 10) |
                         (uint64_t(ep[7] & 0xFu) << 12) | (((T1 >> 4) & 1ULL) << 16)) & 0x1FFFFULL;
    return g0 | (g1 << 28);
}

// 1-partition Dual-Plane CEM=12 (CCS=3, Q_4 weights + Q_48 endpoints): 17 header bits + 45 endpoint bits +
// 2 CCS bits = 64 bits in `lo`, and 32 x 2-bit interleaved weights = 64 bits in `hi` with zero cross-word shifts.
inline void emit_bc23_dual_plane_fast(uint16_t c0_565, uint16_t c1_565, uint32_t c_idx32,
                                      uint8_t a_e0, uint8_t a_e1, uint32_t w_alpha32, uint8_t dst[16]) {
    int c0[3] = {
        int(((c0_565 >> 11) << 3) | (c0_565 >> 13)),
        int((((c0_565 >> 5) & 63u) << 2) | (((c0_565 >> 5) & 63u) >> 4)),
        int(((c0_565 & 31u) << 3) | ((c0_565 & 31u) >> 2)),
    };
    int c1[3] = {
        int(((c1_565 >> 11) << 3) | (c1_565 >> 13)),
        int((((c1_565 >> 5) & 63u) << 2) | (((c1_565 >> 5) & 63u) >> 4)),
        int(((c1_565 & 31u) << 3) | ((c1_565 & 31u) >> 2)),
    };
    if ((c_idx32 & 0xAAAAAAAAu) != 0u) {
        for (int k = 0; k < 3; ++k) {
            const int d = c1[k] - c0[k];
            if (d >= 165) { c0[k] += 1; c1[k] -= 1; }
            else if (d <= -165) { c0[k] -= 1; c1[k] += 1; }
        }
    }
    uint8_t s0_r = kLuts.ep_enc[Q_48][c0[0]], s1_r = kLuts.ep_enc[Q_48][c1[0]];
    uint8_t s0_g = kLuts.ep_enc[Q_48][c0[1]], s1_g = kLuts.ep_enc[Q_48][c1[1]];
    uint8_t s0_b = kLuts.ep_enc[Q_48][c0[2]], s1_b = kLuts.ep_enc[Q_48][c1[2]];
    const bool swap_rgb = (int(kLuts.ep_unq[Q_48][s0_r]) + int(kLuts.ep_unq[Q_48][s0_g]) + int(kLuts.ep_unq[Q_48][s0_b])) >
                          (int(kLuts.ep_unq[Q_48][s1_r]) + int(kLuts.ep_unq[Q_48][s1_g]) + int(kLuts.ep_unq[Q_48][s1_b]));
    const uint32_t lo_b = c_idx32 & 0x55555555u, hi_b = (c_idx32 >> 1) & 0x55555555u;
    uint32_t w_rgb = (lo_b << 1) | (lo_b ^ hi_b);
    if (swap_rgb) {
        astc_swap(s0_r, s1_r);
        astc_swap(s0_g, s1_g);
        astc_swap(s0_b, s1_b);
        w_rgb = ~w_rgb;
    }
    const uint8_t ep[8] = {
        s0_r, s1_r, s0_g, s1_g, s0_b, s1_b,
        kLuts.ep_enc[Q_48][a_e0], kLuts.ep_enc[Q_48][a_e1],
    };
    const uint64_t lo = 0xC000000000018442ULL | (pack_8_q48(ep) << 17);
    const uint64_t hi = astc_bitrev64(interleave_2bit_planes(w_rgb, w_alpha32));
    astc_memcpy(dst, &lo, 8);
    astc_memcpy(dst + 8, &hi, 8);
}

#if defined(PNT_ARM64_NEON)
inline uint32_t pack_16x2bit_neon(uint8x16_t w2_v) {
    static constexpr int8_t kSh[16] = {0, 2, 4, 6, 0, 2, 4, 6, 0, 2, 4, 6, 0, 2, 4, 6};
    const uint8x16_t s = vshlq_u8(w2_v, vld1q_s8(kSh));
    const uint8x8_t p1 = vpadd_u8(vget_low_u8(s), vget_high_u8(s));
    const uint8x8_t p2 = vpadd_u8(p1, p1);
    return vget_lane_u32(vreinterpret_u32_u8(p2), 0);
}
#endif

}  // namespace

void transcode_bc1_astc(const uint8_t block[8], uint8_t out[16]) {
    uint16_t c0, c1;
    uint32_t idx32;
    astc_memcpy(&c0, block, 2);
    astc_memcpy(&c1, block + 2, 2);
    astc_memcpy(&idx32, block + 4, 4);

    if (c0 > c1) {
        emit_bc1_4color_fast(c0, c1, idx32, out);
        return;
    }

    uint16_t trans_mask = 0;
    uint8_t used_opaque_mask = 0;
    uint8_t idx_arr[16];
    for (int t = 0; t < 16; ++t) {
        const uint8_t id = uint8_t((idx32 >> (2 * t)) & 3u);
        idx_arr[t] = id;
        if (id == 3) trans_mask |= uint16_t(1u << t);
        else used_opaque_mask |= uint8_t(1u << id);
    }

    if (trans_mask == 0xFFFFu) {
        emit_void_extent_ldr(0, 0, 0, 0, out);
        return;
    }

    uint32_t r0 = ((c0 >> 11) << 3) | (c0 >> 13);
    uint32_t g0 = (((c0 >> 5) & 63u) << 2) | (((c0 >> 5) & 63u) >> 4);
    uint32_t b0 = ((c0 & 31u) << 3) | ((c0 & 31u) >> 2);
    uint32_t r1 = ((c1 >> 11) << 3) | (c1 >> 13);
    uint32_t g1 = (((c1 >> 5) & 63u) << 2) | (((c1 >> 5) & 63u) >> 4);
    uint32_t b1 = ((c1 & 31u) << 3) | ((c1 & 31u) >> 2);

    if (trans_mask == 0u) {
        if (c0 == c1 || used_opaque_mask == 1u) { emit_void_extent_ldr(uint8_t(r0), uint8_t(g0), uint8_t(b0), 255, out); return; }
        if (used_opaque_mask == 2u) { emit_void_extent_ldr(uint8_t(r1), uint8_t(g1), uint8_t(b1), 255, out); return; }
        if (used_opaque_mask == 4u) {
            emit_void_extent_ldr(uint8_t((r0 + r1) >> 1), uint8_t((g0 + g1) >> 1), uint8_t((b0 + b1) >> 1), 255, out);
            return;
        }
        const bool swap_ep = (r0 + g0 + b0) > (r1 + g1 + b1);
        if (swap_ep) { astc_swap(r0, r1); astc_swap(g0, g1); astc_swap(b0, b1); }
        uint8_t trits[16];
        for (int t = 0; t < 16; ++t) {
            const uint8_t id = idx_arr[t];
            trits[t] = (id == 2) ? 1 : ((id == 0) ? (swap_ep ? 2 : 0) : (swap_ep ? 0 : 2));
        }
        const uint64_t ep48 = uint64_t(r0) | (uint64_t(r1) << 8) | (uint64_t(g0) << 16) |
                              (uint64_t(g1) << 24) | (uint64_t(b0) << 32) | (uint64_t(b1) << 40);
        uint64_t lo = uint64_t(make_bm_4x4(Q_3, false)) | (8ULL << 13) | (ep48 << 17);
        uint64_t hi = ep48 >> 47;
        or_bits_rev(lo, hi, 0, 26, pack_16_trits_q3(trits));
        astc_memcpy(out, &lo, 8);
        astc_memcpy(out + 8, &hi, 8);
        return;
    }

    if (c0 == c1 || astc_single_bit(used_opaque_mask)) {
        const uint8_t cr = (used_opaque_mask == 2u) ? uint8_t(r1) : (used_opaque_mask == 4u ? uint8_t((r0 + r1) >> 1) : uint8_t(r0));
        const uint8_t cg = (used_opaque_mask == 2u) ? uint8_t(g1) : (used_opaque_mask == 4u ? uint8_t((g0 + g1) >> 1) : uint8_t(g0));
        const uint8_t cb = (used_opaque_mask == 2u) ? uint8_t(b1) : (used_opaque_mask == 4u ? uint8_t((b0 + b1) >> 1) : uint8_t(b0));
        const uint8_t ep8[8] = {0, cr, 0, cg, 0, cb, 0, 255};
        uint32_t w2 = 0;
        for (int t = 0; t < 16; ++t) if (idx_arr[t] != 3) w2 |= 3u << (2 * t);
        uint64_t lo = uint64_t(make_bm_4x4(Q_4, false)) | (12ULL << 13);
        uint64_t hi = uint64_t(astc_bitrev32(w2)) << 32;
        encode_ise_fast(lo, hi, 17, Q_256, 8, false, ep8);
        astc_memcpy(out, &lo, 8);
        astc_memcpy(out + 8, &hi, 8);
        return;
    }

    // Exact 2-partition split: CEM=8 (Q_128 + Q_3 {0, 32, 64}) on opaque texels, CEM=4 (0, 0, 0, 0) on transparent texels.
    int exact_seed = 0;
    bool part1_is_trans = false;
    if (lookup_exact_2part(trans_mask, exact_seed, part1_is_trans)) {
        uint8_t s_r0 = kLuts.ep_enc[Q_128][r0], s_r1 = kLuts.ep_enc[Q_128][r1];
        uint8_t s_g0 = kLuts.ep_enc[Q_128][g0], s_g1 = kLuts.ep_enc[Q_128][g1];
        uint8_t s_b0 = kLuts.ep_enc[Q_128][b0], s_b1 = kLuts.ep_enc[Q_128][b1];
        const bool swap_ep = (int(kLuts.ep_unq[Q_128][s_r0]) + int(kLuts.ep_unq[Q_128][s_g0]) + int(kLuts.ep_unq[Q_128][s_b0])) >
                             (int(kLuts.ep_unq[Q_128][s_r1]) + int(kLuts.ep_unq[Q_128][s_g1]) + int(kLuts.ep_unq[Q_128][s_b1]));
        if (swap_ep) { astc_swap(s_r0, s_r1); astc_swap(s_g0, s_g1); astc_swap(s_b0, s_b1); }
        uint8_t ep10[10]{};
        const uint32_t cem6 = part1_is_trans ? 0x06u : 0x0Au;
        const int off = part1_is_trans ? 0 : 4;
        ep10[off + 0] = s_r0; ep10[off + 1] = s_r1;
        ep10[off + 2] = s_g0; ep10[off + 3] = s_g1;
        ep10[off + 4] = s_b0; ep10[off + 5] = s_b1;
        uint8_t trits[16];
        for (int t = 0; t < 16; ++t) {
            const uint8_t id = idx_arr[t];
            if (id == 3) trits[t] = 0;
            else if (id == 2) trits[t] = 1;
            else trits[t] = (id == 0) ? (swap_ep ? 2 : 0) : (swap_ep ? 0 : 2);
        }
        uint64_t lo = uint64_t(make_bm_4x4(Q_3, false)) | (1ULL << 11) |
                      (uint64_t(exact_seed) << 13) | (uint64_t(cem6) << 23);
        uint64_t hi = 0;
        encode_ise_fast(lo, hi, 29, Q_128, 10, false, ep10);
        or_bits_rev(lo, hi, 0, 26, pack_16_trits_q3(trits));
        astc_memcpy(out, &lo, 8);
        astc_memcpy(out + 8, &hi, 8);
        return;
    }

    // Non-partitionable cutout masks: compete Dual-Plane CEM=12/10 (CCS=3, exact binary alpha) against the
    // smallest superset 2-partition M >= trans_mask (CEM=8 on ~M + CEM=12 (0,0,0,0)..(mean,255) on M at Q_32 + Q_3),
    // keeping alpha 100% exact (0 vs 255) on every texel while preventing (0,0,0) from skewing the opaque line.
    uint8_t px[16][4];
    decode_bc123(block, 1, px);

    uint32_t best_err = ~0u;
    AstcCandidate best_cand{};

    uint8_t e0_all[4], e1_all[4];
    fit_partition_endpoints(px, 0xFFFFu, 3, e0_all, e1_all);
    e0_all[3] = 0;
    e1_all[3] = 255;
    try_dual_plane_cand(px, 12, 3, Q_4, e0_all, e1_all, best_err, best_cand);
    try_dual_plane_cand(px, 12, 3, Q_3, e0_all, e1_all, best_err, best_cand);

    const uint8_t e0_op[4] = {uint8_t(r0), uint8_t(g0), uint8_t(b0), 0};
    const uint8_t e1_op[4] = {uint8_t(r1), uint8_t(g1), uint8_t(b1), 255};
    try_dual_plane_cand(px, 12, 3, Q_4, e0_op, e1_op, best_err, best_cand);
    try_dual_plane_cand(px, 12, 3, Q_3, e0_op, e1_op, best_err, best_cand);

    int best_extra = 17, sup_seed = -1;
    bool sup_part1 = false;
    for (int i = 0; i < kAstcMasks.u2_count; ++i) {
        const uint16_t m = kAstcMasks.u2_mask[i];
        if ((trans_mask & ~m) == 0 && m != 0xFFFFu) {
            const int ex = astc_popcount16(uint16_t(m ^ trans_mask));
            if (ex < best_extra) { best_extra = ex; sup_seed = kAstcMasks.u2_seed[i]; sup_part1 = true; if (ex == 1) break; }
        }
        const uint16_t nm = uint16_t(~m);
        if ((trans_mask & ~nm) == 0 && nm != 0xFFFFu) {
            const int ex = astc_popcount16(uint16_t(nm ^ trans_mask));
            if (ex < best_extra) { best_extra = ex; sup_seed = kAstcMasks.u2_seed[i]; sup_part1 = false; if (ex == 1) break; }
        }
    }

    if (sup_seed >= 0) {
        const uint16_t raw_m = kAstcMasks.astc2[sup_seed];
        const uint16_t sup_m = sup_part1 ? raw_m : uint16_t(~raw_m);
        const uint16_t extra_m = uint16_t(sup_m ^ trans_mask);
        int sr = 0, sg = 0, sb = 0, scnt = 0;
        for (uint32_t em = extra_m; em; em &= em - 1) {
            const int t = astc_ctz(em);
            sr += px[t][0]; sg += px[t][1]; sb += px[t][2]; scnt++;
        }
        const uint8_t mr = scnt ? uint8_t((sr + (scnt >> 1)) / scnt) : 0;
        const uint8_t mg = scnt ? uint8_t((sg + (scnt >> 1)) / scnt) : 0;
        const uint8_t mb = scnt ? uint8_t((sb + (scnt >> 1)) / scnt) : 0;

        uint8_t s_r0 = kLuts.ep_enc[Q_32][r0], s_r1 = kLuts.ep_enc[Q_32][r1];
        uint8_t s_g0 = kLuts.ep_enc[Q_32][g0], s_g1 = kLuts.ep_enc[Q_32][g1];
        uint8_t s_b0 = kLuts.ep_enc[Q_32][b0], s_b1 = kLuts.ep_enc[Q_32][b1];
        uint8_t u_r0 = kLuts.ep_unq[Q_32][s_r0], u_r1 = kLuts.ep_unq[Q_32][s_r1];
        uint8_t u_g0 = kLuts.ep_unq[Q_32][s_g0], u_g1 = kLuts.ep_unq[Q_32][s_g1];
        uint8_t u_b0 = kLuts.ep_unq[Q_32][s_b0], u_b1 = kLuts.ep_unq[Q_32][s_b1];
        const bool swap_op = (int(u_r0) + int(u_g0) + int(u_b0)) > (int(u_r1) + int(u_g1) + int(u_b1));
        if (swap_op) {
            astc_swap(s_r0, s_r1); astc_swap(s_g0, s_g1); astc_swap(s_b0, s_b1);
            astc_swap(u_r0, u_r1); astc_swap(u_g0, u_g1); astc_swap(u_b0, u_b1);
        }

        const uint8_t sm_r = kLuts.ep_enc[Q_32][mr];
        const uint8_t sm_g = kLuts.ep_enc[Q_32][mg];
        const uint8_t sm_b = kLuts.ep_enc[Q_32][mb];
        const uint8_t um_r = kLuts.ep_unq[Q_32][sm_r];
        const uint8_t um_g = kLuts.ep_unq[Q_32][sm_g];
        const uint8_t um_b = kLuts.ep_unq[Q_32][sm_b];

        uint8_t trits[16];
        uint32_t sup_err = 0;
        for (int t = 0; t < 16; ++t) {
            if ((sup_m >> t) & 1u) {
                if (idx_arr[t] == 3) {
                    trits[t] = 0;
                } else {
                    trits[t] = 2;
                    const int dr = int(um_r) - int(px[t][0]);
                    const int dg = int(um_g) - int(px[t][1]);
                    const int db = int(um_b) - int(px[t][2]);
                    sup_err += uint32_t(dr * dr + dg * dg + db * db);
                }
            } else {
                const uint8_t id = idx_arr[t];
                trits[t] = (id == 2) ? 1 : ((id == 0) ? (swap_op ? 2 : 0) : (swap_op ? 0 : 2));
                const int w = trits[t] * 32;
                const int pr = ((64 - w) * int(u_r0) + w * int(u_r1) + 32) >> 6;
                const int pg = ((64 - w) * int(u_g0) + w * int(u_g1) + 32) >> 6;
                const int pb = ((64 - w) * int(u_b0) + w * int(u_b1) + 32) >> 6;
                const int dr = pr - int(px[t][0]), dg = pg - int(px[t][1]), db = pb - int(px[t][2]);
                sup_err += uint32_t(dr * dr + dg * dg + db * db);
            }
        }

        if (sup_err < best_err) {
            uint8_t ep14[14]{};
            uint32_t cem6;
            if (sup_part1) {
                cem6 = 0x0Bu;
                ep14[0] = s_r0; ep14[1] = s_r1; ep14[2] = s_g0; ep14[3] = s_g1; ep14[4] = s_b0; ep14[5] = s_b1;
                ep14[6] = 0; ep14[7] = sm_r; ep14[8] = 0; ep14[9] = sm_g; ep14[10] = 0; ep14[11] = sm_b; ep14[12] = 0; ep14[13] = 31;
            } else {
                cem6 = 0x07u;
                ep14[0] = 0; ep14[1] = sm_r; ep14[2] = 0; ep14[3] = sm_g; ep14[4] = 0; ep14[5] = sm_b; ep14[6] = 0; ep14[7] = 31;
                ep14[8] = s_r0; ep14[9] = s_r1; ep14[10] = s_g0; ep14[11] = s_g1; ep14[12] = s_b0; ep14[13] = s_b1;
            }
            uint64_t lo = uint64_t(make_bm_4x4(Q_3, false)) | (1ULL << 11) |
                          (uint64_t(sup_seed) << 13) | (uint64_t(cem6) << 23);
            uint64_t hi = 0;
            encode_ise_fast(lo, hi, 29, Q_32, 14, false, ep14);
            or_bits_rev(lo, hi, 0, 26, pack_16_trits_q3(trits));
            astc_memcpy(out, &lo, 8);
            astc_memcpy(out + 8, &hi, 8);
            return;
        }
    }

    best_cand.pack(out);
}

void transcode_bc23_astc(const uint8_t block[16], int which, uint8_t out[16]) {
    uint16_t c0_565, c1_565;
    uint32_t idx32;
    astc_memcpy(&c0_565, block + 8, 2);
    astc_memcpy(&c1_565, block + 10, 2);
    astc_memcpy(&idx32, block + 12, 4);
    const bool const_rgb = (c0_565 == c1_565 || idx32 == 0u || idx32 == 0x55555555u);

    if (which == 2) {
        uint64_t a64;
        astc_memcpy(&a64, block, 8);
        if (a64 == 0xFFFFFFFFFFFFFFFFULL) {
            emit_bc1_4color_fast(c0_565, c1_565, idx32, out);
            return;
        }
#if defined(PNT_ARM64_NEON)
        const uint8x8_t raw8 = vld1_u8(block);
        const uint8x8_t lo4 = vand_u8(raw8, vdup_n_u8(0x0Fu));
        const uint8x8_t hi4 = vshr_n_u8(raw8, 4);
        const uint8x16_t a4_v = vcombine_u8(vzip1_u8(lo4, hi4), vzip2_u8(lo4, hi4));
        const uint8_t amin4 = vminvq_u8(a4_v), amax4 = vmaxvq_u8(a4_v);
#else
        uint8_t a4[16], amin4 = 15, amax4 = 0;
        for (int t = 0; t < 16; ++t) {
            const uint8_t v = uint8_t((a64 >> (4 * t)) & 0xFu);
            a4[t] = v;
            amin4 = min_v(amin4, v);
            amax4 = max_v(amax4, v);
        }
#endif
        if (amin4 == 15) {
            emit_bc1_4color_fast(c0_565, c1_565, idx32, out);
            return;
        }
        if (amin4 == amax4) {
            const uint8_t a_const = uint8_t(amin4 * 17u);
            if (const_rgb) {
                const uint16_t c = (idx32 == 0x55555555u) ? c1_565 : c0_565;
                emit_void_extent_ldr(uint8_t(((c >> 11) << 3) | (c >> 13)),
                                     uint8_t((((c >> 5) & 63u) << 2) | (((c >> 5) & 63u) >> 4)),
                                     uint8_t(((c & 31u) << 3) | ((c & 31u) >> 2)), a_const, out);
                return;
            }
            emit_bc23_dual_plane_fast(c0_565, c1_565, idx32, a_const, a_const, 0u, out);
            return;
        }
        if (!const_rgb && (amax4 - amin4) <= 6) {
#if defined(PNT_ARM64_NEON)
            const uint8x16_t d_v = vsubq_u8(a4_v, vdupq_n_u8(amin4));
            const uint32_t w_a = pack_16x2bit_neon(vqtbl1q_u8(vld1q_u8(kBc2AlphaLut.w[amax4 - amin4]), d_v));
#else
            const uint8_t* lut = kBc2AlphaLut.w[amax4 - amin4];
            uint32_t w_a = 0;
            for (int t = 0; t < 16; ++t) w_a |= uint32_t(lut[a4[t] - amin4]) << (2 * t);
#endif
            emit_bc23_dual_plane_fast(c0_565, c1_565, idx32, uint8_t(amin4 * 17u), uint8_t(amax4 * 17u), w_a, out);
            return;
        }
    } else {
        uint64_t a_raw;
        astc_memcpy(&a_raw, block, 8);
        const uint8_t a0 = uint8_t(a_raw), a1 = uint8_t(a_raw >> 8);
        const uint64_t abits = a_raw >> 16;
        const uint64_t m67 = ((abits >> 1) & (abits >> 2)) & 0x249249249249ULL;
        const bool has_a6 = (m67 & ~abits) != 0ULL;
        const bool has_a7 = (m67 & abits) != 0ULL;

        if ((a0 == 255 && a1 == 255 && !has_a6) || (a0 == 255 && abits == 0ULL) ||
            (a1 == 255 && abits == 0x249249249249ULL) || (a0 <= a1 && abits == (7ULL * 0x249249249249ULL))) {
            emit_bc1_4color_fast(c0_565, c1_565, idx32, out);
            return;
        }
        if ((a0 == a1 && m67 == 0ULL) || abits == 0ULL || abits == 0x249249249249ULL ||
            (a0 <= a1 && abits == (6ULL * 0x249249249249ULL))) {
            const uint8_t a_const = (abits == 0x249249249249ULL) ? a1 : ((a0 <= a1 && has_a6) ? 0 : a0);
            if (const_rgb) {
                const uint16_t c = (idx32 == 0x55555555u) ? c1_565 : c0_565;
                emit_void_extent_ldr(uint8_t(((c >> 11) << 3) | (c >> 13)),
                                     uint8_t((((c >> 5) & 63u) << 2) | (((c >> 5) & 63u) >> 4)),
                                     uint8_t(((c & 31u) << 3) | ((c & 31u) >> 2)), a_const, out);
                return;
            }
            emit_bc23_dual_plane_fast(c0_565, c1_565, idx32, a_const, a_const, 0u, out);
            return;
        }

        // Direct O(1) Dual-Plane CEM=12 mapping for smooth alpha ramps (span <= 96 without a large 0/255 sentinel jump);
        // steeper silhouette blocks fall through to 5/8/12-level weights and 2-partition edge splits.
        const int a_lo = (a0 > a1) ? a1 : (has_a6 ? 0 : a0);
        const int a_hi = (a0 > a1) ? a0 : (has_a7 ? 255 : a1);
        if (!const_rgb && (a_hi - a_lo) <= 96 && (a0 > a1 || m67 == 0ULL || ((!has_a6 || a0 <= 24) && (!has_a7 || a1 >= 231)))) {
            uint8_t ae0 = a0, ae1 = a1;
            alignas(16) uint8_t alut[16] = {};
            if (a0 > a1) {
                // Slightly nudge non-pinned interior endpoints toward 1/7 and 6/7 so Q_4 {0, 21, 43, 64} cuts alpha MSE.
                const int d = int(a0) - int(a1);
                if (d >= 28) {
                    if (a0 < 255) ae0 = uint8_t(int(a0) - d / 20);
                    if (a1 > 0) ae1 = uint8_t(int(a1) + d / 20);
                }
                static constexpr uint8_t kMap8[8] = {0, 3, 0, 1, 1, 2, 2, 3};
                astc_memcpy(alut, kMap8, 8);
            } else if (m67 == 0ULL) {
                static constexpr uint8_t kMap6[8] = {0, 3, 1, 1, 2, 2, 0, 3};
                astc_memcpy(alut, kMap6, 8);
            } else {
                ae0 = has_a6 ? 0 : a0;
                ae1 = has_a7 ? 255 : a1;
                const int sp = max_v(1, int(ae1) - int(ae0));
                const int pal[8] = {
                    a0, a1, (4 * a0 + a1 + 2) / 5, (3 * a0 + 2 * a1 + 2) / 5,
                    (2 * a0 + 3 * a1 + 2) / 5, (a0 + 4 * a1 + 2) / 5, 0, 255,
                };
                for (int c = 0; c < 8; ++c) alut[c] = uint8_t(clamp_v(((pal[c] - int(ae0)) * 3 + (sp >> 1)) / sp, 0, 3));
            }
#if defined(PNT_ARM64_NEON)
            static constexpr uint8_t kLoIdx[16] = {2, 3, 2, 3, 2, 3, 3, 4, 3, 4, 3, 4, 4, 5, 4, 5};
            static constexpr uint8_t kHiIdx[16] = {5, 6, 5, 6, 5, 6, 6, 7, 6, 7, 6, 7, 7, 0xFF, 7, 0xFF};
            static constexpr int16_t kShift[8] = {0, -3, -6, -1, -4, -7, -2, -5};
            const uint8x16_t raw = vcombine_u8(vld1_u8(block), vdup_n_u8(0));
            const uint16x8_t u_lo = vreinterpretq_u16_u8(vqtbl1q_u8(raw, vld1q_u8(kLoIdx)));
            const uint16x8_t u_hi = vreinterpretq_u16_u8(vqtbl1q_u8(raw, vld1q_u8(kHiIdx)));
            const int16x8_t sh = vld1q_s16(kShift);
            const uint8x16_t a_idx = vandq_u8(vuzp1q_u8(vreinterpretq_u8_u16(vshlq_u16(u_lo, sh)),
                                                        vreinterpretq_u8_u16(vshlq_u16(u_hi, sh))),
                                              vdupq_n_u8(7));
            const uint32_t w_a = pack_16x2bit_neon(vqtbl1q_u8(vld1q_u8(alut), a_idx));
#else
            uint32_t w_a = 0;
            for (int t = 0; t < 16; ++t) w_a |= uint32_t(alut[(abits >> (3 * t)) & 7u]) << (2 * t);
#endif
            emit_bc23_dual_plane_fast(c0_565, c1_565, idx32, ae0, ae1, w_a, out);
            return;
        }
    }

    uint8_t px[16][4];
    decode_bc123(block, which, px);
    uint8_t amin = 255, amax = 0;
    for (int t = 0; t < 16; ++t) {
        amin = min_v(amin, px[t][3]);
        amax = max_v(amax, px[t][3]);
    }
    if (amin == 255) {
        emit_bc1_4color_fast(c0_565, c1_565, idx32, out);
        return;
    }
    if (amin == amax && const_rgb) {
        emit_void_extent_ldr(px[0][0], px[0][1], px[0][2], amin, out);
        return;
    }

    static constexpr uint8_t kZeros[16] = {};
    uint32_t best_err = ~0u;
    AstcCandidate best_cand{};

    // Constant-RGB blocks (UI shadows, SDF glyphs, smoke, decals): unlock 16- to 32-level single-plane alpha weights.
    if (const_rgb) {
        const uint8_t cr = px[0][0], cg = px[0][1], cb = px[0][2];
        uint8_t ce0[3][4] = {{cr, cg, cb, amin}};
        uint8_t ce1[3][4] = {{cr, cg, cb, amax}};
        if (cr == cg && cg == cb) {
            try_single_plane_cand(px, 1, 0, kZeros, 4, Q_16, ce0, ce1, best_err, best_cand);
            if (best_err > 0) try_single_plane_cand(px, 1, 0, kZeros, 4, Q_32, ce0, ce1, best_err, best_cand);
        } else {
            try_single_plane_cand(px, 1, 0, kZeros, 12, Q_8, ce0, ce1, best_err, best_cand);
            if (best_err > 0) try_single_plane_cand(px, 1, 0, kZeros, 12, Q_12, ce0, ce1, best_err, best_cand);
            if (best_err > 0) try_single_plane_cand(px, 1, 0, kZeros, 12, Q_16, ce0, ce1, best_err, best_cand);
        }
        best_cand.pack(out);
        return;
    }

    // Steep silhouette edges (alpha span > 96) and discontinuous BC3 0/255 sentinel blocks: compete Dual-Plane Q_4/Q_5,
    // 8-level luminance+alpha CEM=4 (smoke/shadows), 12-level single-plane CEM=12 (premultiplied decals), and an O(1)
    // 2-partition split when the alpha edge aligns with an ASTC 2-partition seed.
    const uint8_t e0_raw[4] = {
        uint8_t(((c0_565 >> 11) << 3) | (c0_565 >> 13)),
        uint8_t((((c0_565 >> 5) & 63u) << 2) | (((c0_565 >> 5) & 63u) >> 4)),
        uint8_t(((c0_565 & 31u) << 3) | ((c0_565 & 31u) >> 2)),
        amin};
    const uint8_t e1_raw[4] = {
        uint8_t(((c1_565 >> 11) << 3) | (c1_565 >> 13)),
        uint8_t((((c1_565 >> 5) & 63u) << 2) | (((c1_565 >> 5) & 63u) >> 4)),
        uint8_t(((c1_565 & 31u) << 3) | ((c1_565 & 31u) >> 2)),
        amax};
    try_dual_plane_cand(px, 12, 3, Q_4, e0_raw, e1_raw, best_err, best_cand);
    if (best_err > 160) try_dual_plane_cand(px, 12, 3, Q_5, e0_raw, e1_raw, best_err, best_cand);
    if (best_err > 160 &&
        abs_i(int(e0_raw[0]) - int(e0_raw[1])) <= 20 && abs_i(int(e0_raw[1]) - int(e0_raw[2])) <= 20 &&
        abs_i(int(e1_raw[0]) - int(e1_raw[1])) <= 20 && abs_i(int(e1_raw[1]) - int(e1_raw[2])) <= 20) {
        try_dual_plane_cand(px, 4, 3, Q_8, e0_raw, e1_raw, best_err, best_cand);
    }
    if (best_err > 160) {
        uint8_t se0[3][4]{}, se1[3][4]{};
        fit_partition_endpoints(px, 0xFFFFu, 4, se0[0], se1[0]);
        try_single_plane_cand(px, 1, 0, kZeros, 12, Q_12, se0, se1, best_err, best_cand);
    }

    if (best_err > 160 && int(amax) - int(amin) >= 24) {
        const int amid = (int(amin) + int(amax)) >> 1;
        uint16_t hi_mask = 0;
        for (int t = 0; t < 16; ++t) if (int(px[t][3]) > amid) hi_mask |= uint16_t(1u << t);
        int exact_seed = 0;
        bool part1_hi = false;
        if (hi_mask != 0 && hi_mask != 0xFFFFu && lookup_exact_2part(hi_mask, exact_seed, part1_hi)) {
            const uint16_t raw_m = kAstcMasks.astc2[exact_seed];
            uint8_t pmap[16];
            for (int t = 0; t < 16; ++t) pmap[t] = uint8_t((raw_m >> t) & 1u);
            uint8_t pe0[3][4]{}, pe1[3][4]{};
            fit_partition_endpoints(px, uint16_t(~raw_m), 4, pe0[0], pe1[0]);
            fit_partition_endpoints(px, raw_m, 4, pe0[1], pe1[1]);
            try_single_plane_cand(px, 2, exact_seed, pmap, 12, Q_4, pe0, pe1, best_err, best_cand);
            try_single_plane_cand(px, 2, exact_seed, pmap, 13, Q_4, pe0, pe1, best_err, best_cand);
        }
    }

    best_cand.pack(out);
}

void transcode_bc7_astc(const uint8_t block[16], uint8_t out[16]) {
    if (block[0] == 0) {
        emit_void_extent_ldr(0, 0, 0, 0, out);
        return;
    }

    const int mode = astc_ctz(block[0]);
    uint64_t raw_lo, raw_hi;
    astc_memcpy(&raw_lo, block, 8);
    astc_memcpy(&raw_hi, block + 8, 8);

    // Mode 6: 1-subset 4-bit weights map 1:1 to ASTC Q_16 weights at fixed bit positions without decoding texels.
    if (mode == 6) {
        const uint8_t p0 = uint8_t(raw_lo >> 63), p1 = uint8_t(raw_hi & 1u);
        const uint8_t r0 = uint8_t((((raw_lo >> 7) & 0x7Fu) << 1) | p0), r1 = uint8_t((((raw_lo >> 14) & 0x7Fu) << 1) | p1);
        const uint8_t g0 = uint8_t((((raw_lo >> 21) & 0x7Fu) << 1) | p0), g1 = uint8_t((((raw_lo >> 28) & 0x7Fu) << 1) | p1);
        const uint8_t b0 = uint8_t((((raw_lo >> 35) & 0x7Fu) << 1) | p0), b1 = uint8_t((((raw_lo >> 42) & 0x7Fu) << 1) | p1);
        const uint8_t a0 = uint8_t((((raw_lo >> 49) & 0x7Fu) << 1) | p0), a1 = uint8_t((((raw_lo >> 56) & 0x7Fu) << 1) | p1);
        const uint64_t raw_idx = raw_hi >> 1;
        uint64_t idx64 = (raw_idx & 7ULL) | ((raw_idx & ~7ULL) << 1);
        if (idx64 == 0ULL || (r0 == r1 && g0 == g1 && b0 == b1 && a0 == a1)) {
            emit_void_extent_ldr(r0, g0, b0, a0, out);
            return;
        }
        if (idx64 == ~0ULL) {
            emit_void_extent_ldr(r1, g1, b1, a1, out);
            return;
        }
        uint64_t lo;
        if (a0 == 255 && a1 == 255) {
            uint8_t s0_r = kLuts.ep_enc[Q_192][r0], s1_r = kLuts.ep_enc[Q_192][r1];
            uint8_t s0_g = kLuts.ep_enc[Q_192][g0], s1_g = kLuts.ep_enc[Q_192][g1];
            uint8_t s0_b = kLuts.ep_enc[Q_192][b0], s1_b = kLuts.ep_enc[Q_192][b1];
            if (int(kLuts.ep_unq[Q_192][s0_r]) + int(kLuts.ep_unq[Q_192][s0_g]) + int(kLuts.ep_unq[Q_192][s0_b]) >
                int(kLuts.ep_unq[Q_192][s1_r]) + int(kLuts.ep_unq[Q_192][s1_g]) + int(kLuts.ep_unq[Q_192][s1_b])) {
                astc_swap(s0_r, s1_r);
                astc_swap(s0_g, s1_g);
                astc_swap(s0_b, s1_b);
                idx64 = ~idx64;
            }
            const uint64_t T0 = kIseTab.trit_enc[(s0_r >> 6) + 3 * (s1_r >> 6) + 9 * (s0_g >> 6) + 27 * (s1_g >> 6) + 81 * (s0_b >> 6)];
            const uint64_t g0_w = uint64_t(s0_r & 0x3Fu) | ((T0 & 3ULL) << 6) |
                                  (uint64_t(s1_r & 0x3Fu) << 8) | (((T0 >> 2) & 3ULL) << 14) |
                                  (uint64_t(s0_g & 0x3Fu) << 16) | (((T0 >> 4) & 1ULL) << 22) |
                                  (uint64_t(s1_g & 0x3Fu) << 23) | (((T0 >> 5) & 3ULL) << 29) |
                                  (uint64_t(s0_b & 0x3Fu) << 31) | (((T0 >> 7) & 1ULL) << 37);
            const uint64_t g1_w = uint64_t(s1_b & 0x3Fu) | ((uint64_t(kIseTab.trit_enc[s1_b >> 6]) & 3ULL) << 6);
            lo = uint64_t(make_bm_4x4(Q_16, false)) | (8ULL << 13) | (g0_w << 17) | (g1_w << 55);
        } else {
            uint8_t ep[8] = {
                kLuts.ep_enc[Q_48][r0], kLuts.ep_enc[Q_48][r1],
                kLuts.ep_enc[Q_48][g0], kLuts.ep_enc[Q_48][g1],
                kLuts.ep_enc[Q_48][b0], kLuts.ep_enc[Q_48][b1],
                kLuts.ep_enc[Q_48][a0], kLuts.ep_enc[Q_48][a1],
            };
            if (int(kLuts.ep_unq[Q_48][ep[0]]) + int(kLuts.ep_unq[Q_48][ep[2]]) + int(kLuts.ep_unq[Q_48][ep[4]]) >
                int(kLuts.ep_unq[Q_48][ep[1]]) + int(kLuts.ep_unq[Q_48][ep[3]]) + int(kLuts.ep_unq[Q_48][ep[5]])) {
                for (int c = 0; c < 4; ++c) astc_swap(ep[2 * c], ep[2 * c + 1]);
                idx64 = ~idx64;
            }
            lo = uint64_t(make_bm_4x4(Q_16, false)) | (12ULL << 13) | (pack_8_q48(ep) << 17);
        }
        const uint64_t hi = astc_bitrev64(idx64);
        astc_memcpy(out, &lo, 8);
        astc_memcpy(out + 8, &hi, 8);
        return;
    }

    uint8_t bc_e0[3][4]{}, bc_e1[3][4]{};
    int shape = 0, rot = 0;
    extract_bc7_endpoints(block, mode, bc_e0, bc_e1, shape, rot);

    // Modes 4 & 5: 1-subset dual-plane with channel rotation -> ASTC dual-plane CCS = (rot - 1) & 3.
    if (mode == 4 || mode == 5) {
        uint32_t e0_u32, e1_u32;
        astc_memcpy(&e0_u32, bc_e0[0], 4);
        astc_memcpy(&e1_u32, bc_e1[0], 4);
        if (e0_u32 == e1_u32) {
            emit_void_extent_ldr(bc_e0[0][0], bc_e0[0][1], bc_e0[0][2], bc_e0[0][3], out);
            return;
        }
        const int ccs = (rot - 1) & 3;
        uint32_t w_p0, w_p1;
        if (mode == 5) {
            const uint32_t r1 = uint32_t((raw_hi >> 2) & 0x7FFFFFFFu);
            const uint32_t r2 = uint32_t((raw_hi >> 33) & 0x7FFFFFFFu);
            if (r1 == 0u && r2 == 0u) {
                emit_void_extent_ldr(bc_e0[0][0], bc_e0[0][1], bc_e0[0][2], bc_e0[0][3], out);
                return;
            }
            if (r1 == 0x7FFFFFFFu && r2 == 0x7FFFFFFFu) {
                emit_void_extent_ldr(bc_e1[0][0], bc_e1[0][1], bc_e1[0][2], bc_e1[0][3], out);
                return;
            }
            w_p0 = (r1 & 1u) | ((r1 & ~1u) << 1);
            w_p1 = (r2 & 1u) | ((r2 & ~1u) << 1);
        } else {
            const int sel = int((raw_lo >> 7) & 1u);
            const uint32_t r1 = get_bits(raw_lo, raw_hi, 50, 31);
            const uint64_t r2 = uint64_t(get_bits(raw_lo, raw_hi, 81, 32)) |
                                (uint64_t(get_bits(raw_lo, raw_hi, 113, 15)) << 32);
            if (r1 == 0u && r2 == 0ULL) {
                emit_void_extent_ldr(bc_e0[0][0], bc_e0[0][1], bc_e0[0][2], bc_e0[0][3], out);
                return;
            }
            if (r1 == 0x7FFFFFFFu && r2 == ((1ULL << 47) - 1ULL)) {
                emit_void_extent_ldr(bc_e1[0][0], bc_e1[0][1], bc_e1[0][2], bc_e1[0][3], out);
                return;
            }
            const uint32_t idx2_2b = (r1 & 1u) | ((r1 & ~1u) << 1);
            const uint64_t idx3_3b = (r2 & 3ULL) | ((r2 & ~3ULL) << 1);
            const uint32_t idx3_2b = map_3bit_to_2bit_weights(idx3_3b);
            w_p0 = sel ? idx3_2b : idx2_2b;
            w_p1 = sel ? idx2_2b : idx3_2b;
        }
        const bool opaque = (bc_e0[0][3] == 255 && bc_e1[0][3] == 255);
        if (opaque && ccs == 3) {
            uint8_t s0[3], s1[3], ep_syms[6];
            for (int c = 0; c < 3; ++c) {
                s0[c] = bc_e0[0][c];
                s1[c] = bc_e1[0][c];
            }
            if (int(s0[0]) + int(s0[1]) + int(s0[2]) > int(s1[0]) + int(s1[1]) + int(s1[2])) {
                for (int c = 0; c < 3; ++c) astc_swap(s0[c], s1[c]);
                w_p0 = ~w_p0;
            }
            for (int c = 0; c < 3; ++c) { ep_syms[2 * c] = s0[c]; ep_syms[2 * c + 1] = s1[c]; }
            uint64_t lo = uint64_t(make_bm_4x4(Q_4, false)) | (8ULL << 13);
            uint64_t hi = uint64_t(astc_bitrev32(w_p0)) << 32;
            encode_ise_fast(lo, hi, 17, Q_256, 6, false, ep_syms);
            astc_memcpy(out, &lo, 8);
            astc_memcpy(out + 8, &hi, 8);
            return;
        }
        const int cem = (opaque && ccs != 3) ? 8 : 12;
        const int nch = (cem == 12) ? 4 : 3;
        const int ep_qi = (cem == 12) ? Q_48 : Q_160;
        uint8_t s0[4], s1[4], u0[4], u1[4], ep_syms[8];
        for (int c = 0; c < nch; ++c) {
            s0[c] = kLuts.ep_enc[ep_qi][bc_e0[0][c]];
            s1[c] = kLuts.ep_enc[ep_qi][bc_e1[0][c]];
            u0[c] = kLuts.ep_unq[ep_qi][s0[c]];
            u1[c] = kLuts.ep_unq[ep_qi][s1[c]];
        }
        if (int(u0[0]) + int(u0[1]) + int(u0[2]) > int(u1[0]) + int(u1[1]) + int(u1[2])) {
            for (int c = 0; c < nch; ++c) astc_swap(s0[c], s1[c]);
            w_p0 = ~w_p0;
            w_p1 = ~w_p1;
        }
        for (int c = 0; c < nch; ++c) {
            ep_syms[2 * c + 0] = s0[c];
            ep_syms[2 * c + 1] = s1[c];
        }
        uint64_t lo = uint64_t(make_bm_4x4(Q_4, true)) | (uint64_t(cem) << 13) | (uint64_t(ccs & 3) << 62);
        uint64_t hi = astc_bitrev64(interleave_2bit_planes(w_p0, w_p1));
        encode_ise_fast(lo, hi, 17, ep_qi, nch * 2, false, ep_syms);
        astc_memcpy(out, &lo, 8);
        astc_memcpy(out + 8, &hi, 8);
        return;
    }

    // Modes 1, 3, 7 when the 2-subset shape has an exact 16/16 ASTC 4x4 partition seed (30 of 64 shapes).
    if ((mode == 1 || mode == 3 || mode == 7) && kBc7ToAstc2[shape].match == 16) {
        uint32_t e00, e01, e10, e11;
        astc_memcpy(&e00, bc_e0[0], 4);
        astc_memcpy(&e01, bc_e1[0], 4);
        astc_memcpy(&e10, bc_e0[1], 4);
        astc_memcpy(&e11, bc_e1[1], 4);
        if (e00 == e01 && e10 == e11 && e00 == e10) {
            emit_void_extent_ldr(bc_e0[0][0], bc_e0[0][1], bc_e0[0][2], bc_e0[0][3], out);
            return;
        }
        const Seed2& se = kBc7ToAstc2[shape];
        uint32_t w2;
        if (mode == 1) {
            const uint64_t r = raw_hi >> 18;
            if (r == 0ULL && e00 == e10) {
                emit_void_extent_ldr(bc_e0[0][0], bc_e0[0][1], bc_e0[0][2], bc_e0[0][3], out);
                return;
            }
            const uint64_t step0 = (r & 3ULL) | ((r & ~3ULL) << 1);
            const int ancpos = (kAstcAnchor2[shape] + 1) * 3 - 1;
            const uint64_t lom = (1ULL << ancpos) - 1ULL;
            const uint64_t idx48 = (step0 & lom) | ((step0 & ~lom) << 1);
            w2 = map_3bit_to_2bit_weights(idx48);
        } else {
            const uint32_t r = uint32_t(raw_hi >> 34);
            if (r == 0u && e00 == e10) {
                emit_void_extent_ldr(bc_e0[0][0], bc_e0[0][1], bc_e0[0][2], bc_e0[0][3], out);
                return;
            }
            const uint32_t step0 = (r & 1u) | ((r & ~1u) << 1);
            const int ancpos = (kAstcAnchor2[shape] + 1) * 2 - 1;
            const uint32_t lom = (1u << ancpos) - 1u;
            w2 = (step0 & lom) | ((step0 & ~lom) << 1);
        }
        const bool opaque = (mode != 7) ||
                            (bc_e0[0][3] == 255 && bc_e1[0][3] == 255 && bc_e0[1][3] == 255 && bc_e1[1][3] == 255);
        const int cem = opaque ? 8 : 12;
        const int nch = opaque ? 3 : 4;
        const int ep_qi = opaque ? Q_40 : Q_16;
        const uint16_t astc_m = kAstcMasks.astc2[se.seed];
        uint32_t m32 = 0;
        for (int t = 0; t < 16; ++t) if ((astc_m >> t) & 1u) m32 |= 3u << (2 * t);

        uint8_t bo_syms[16], bo_u0[2][4], bo_u1[2][4];
        const int bo_cem = opaque ? 9 : 13;
        bool bo_ok = true;
        uint32_t bo_w2 = w2;
        for (int ap = 0; ap < 2; ++ap) {
            const int bp = ap ^ se.inv;
            const bool pre_swap = (int(bc_e0[bp][0]) + int(bc_e0[bp][1]) + int(bc_e0[bp][2])) >
                                  (int(bc_e1[bp][0]) + int(bc_e1[bp][1]) + int(bc_e1[bp][2]));
            if (!quantize_part_cem(bo_cem, ep_qi, bc_e0[bp], bc_e1[bp], bo_syms + ap * 2 * nch, bo_u0[ap], bo_u1[ap])) {
                bo_ok = false;
                break;
            }
            if (pre_swap) bo_w2 ^= (ap == 1) ? m32 : ~m32;
        }
        if (bo_ok) {
            uint64_t lo = uint64_t(make_bm_4x4(Q_4, false)) | (1ULL << 11) |
                          (uint64_t(se.seed) << 13) | (uint64_t(bo_cem << 2) << 23);
            uint64_t hi = uint64_t(astc_bitrev32(bo_w2)) << 32;
            encode_ise_fast(lo, hi, 29, ep_qi, 2 * 2 * nch, false, bo_syms);
            astc_memcpy(out, &lo, 8);
            astc_memcpy(out + 8, &hi, 8);
            return;
        }

        uint8_t ep_syms[16];
        for (int ap = 0; ap < 2; ++ap) {
            const int bp = ap ^ se.inv;
            uint8_t s0[4], s1[4], u0[4], u1[4];
            for (int c = 0; c < nch; ++c) {
                s0[c] = kLuts.ep_enc[ep_qi][bc_e0[bp][c]];
                s1[c] = kLuts.ep_enc[ep_qi][bc_e1[bp][c]];
                u0[c] = kLuts.ep_unq[ep_qi][s0[c]];
                u1[c] = kLuts.ep_unq[ep_qi][s1[c]];
            }
            if (int(u0[0]) + int(u0[1]) + int(u0[2]) > int(u1[0]) + int(u1[1]) + int(u1[2])) {
                for (int c = 0; c < nch; ++c) astc_swap(s0[c], s1[c]);
                w2 ^= (ap == 1) ? m32 : ~m32;
            }
            for (int c = 0; c < nch; ++c) {
                ep_syms[ap * (2 * nch) + 2 * c + 0] = s0[c];
                ep_syms[ap * (2 * nch) + 2 * c + 1] = s1[c];
            }
        }
        uint64_t lo = uint64_t(make_bm_4x4(Q_4, false)) | (1ULL << 11) |
                      (uint64_t(se.seed) << 13) | (uint64_t(cem << 2) << 23);
        uint64_t hi = uint64_t(astc_bitrev32(w2)) << 32;
        encode_ise_fast(lo, hi, 29, ep_qi, 2 * 2 * nch, false, ep_syms);
        astc_memcpy(out, &lo, 8);
        astc_memcpy(out + 8, &hi, 8);
        return;
    }

    // Mismatched 2-subset shapes (< 16/16) and 3-subset modes (0, 2): decode texels once and refit.
    uint8_t px[16][4];
    decode_bc7(block, px);
    if (is_constant_rgba(px)) {
        emit_void_extent_ldr(px[0][0], px[0][1], px[0][2], px[0][3], out);
        return;
    }
    static constexpr uint8_t kZeros[16] = {};
    uint32_t best_err = ~0u;
    AstcCandidate best_cand{};

    if (mode == 1 || mode == 3 || mode == 7) {
        bool all_opaque = (mode != 7);
        if (!all_opaque) {
            all_opaque = true;
            for (int t = 0; t < 16; ++t) if (px[t][3] != 255) { all_opaque = false; break; }
        }
        const int nch = all_opaque ? 3 : 4;
        const Seed2& se = kBc7ToAstc2[shape];
        const uint16_t raw_m = kAstcMasks.astc2[se.seed];
        uint8_t pmap[16];
        for (int t = 0; t < 16; ++t) pmap[t] = uint8_t((raw_m >> t) & 1u);
        uint8_t pe0[3][4]{}, pe1[3][4]{};
        fit_partition_endpoints(px, uint16_t(~raw_m), nch, pe0[0], pe1[0]);
        fit_partition_endpoints(px, raw_m, nch, pe0[1], pe1[1]);
        try_single_plane_cand(px, 2, se.seed, pmap, all_opaque ? 8 : 12, Q_4, pe0, pe1, best_err, best_cand);
        try_single_plane_cand(px, 2, se.seed, pmap, all_opaque ? 9 : 13, Q_4, pe0, pe1, best_err, best_cand);

        // 1-partition line between subset centroids handles alternating checkerboards/stripes that 2-part seeds miss.
        uint8_t ce0[3][4]{}, ce1[3][4]{};
        for (int c = 0; c < 4; ++c) {
            ce0[0][c] = uint8_t((int(bc_e0[0][c]) + int(bc_e1[0][c]) + 1) >> 1);
            ce1[0][c] = uint8_t((int(bc_e0[1][c]) + int(bc_e1[1][c]) + 1) >> 1);
        }
        try_single_plane_cand(px, 1, 0, kZeros, all_opaque ? 8 : 12, all_opaque ? Q_16 : Q_12, ce0, ce1, best_err, best_cand);
        uint8_t fe0[3][4]{}, fe1[3][4]{};
        fit_partition_endpoints(px, 0xFFFFu, nch, fe0[0], fe1[0]);
        try_single_plane_cand(px, 1, 0, kZeros, all_opaque ? 8 : 12, all_opaque ? Q_16 : Q_12, fe0, fe1, best_err, best_cand);
        if (!all_opaque) try_dual_plane_cand(px, 12, 3, Q_4, fe0[0], fe1[0], best_err, best_cand);
        best_cand.pack(out);
        return;
    }

    const Seed3& se = kBc7ToAstc3[shape];
    const uint32_t raw_m3 = kAstcMasks.astc3[se.seed];
    uint8_t pmap3[16];
    uint16_t sub_masks[3]{};
    for (int t = 0; t < 16; ++t) {
        const int ap = int((raw_m3 >> (2 * t)) & 3u);
        pmap3[t] = uint8_t(ap);
        sub_masks[ap] |= uint16_t(1u << t);
    }
    uint8_t pe0[3][4]{}, pe1[3][4]{};
    if (se.match == 16) {
        for (int ap = 0; ap < 3; ++ap) {
            const int bp = kPerms3[se.perm][ap];
            astc_memcpy(pe0[ap], bc_e0[bp], 4);
            astc_memcpy(pe1[ap], bc_e1[bp], 4);
        }
    } else {
        for (int ap = 0; ap < 3; ++ap) fit_partition_endpoints(px, sub_masks[ap], 3, pe0[ap], pe1[ap]);
    }
    try_single_plane_cand(px, 3, se.seed, pmap3, 8, Q_3, pe0, pe1, best_err, best_cand);
    try_single_plane_cand(px, 3, se.seed, pmap3, 9, Q_4, pe0, pe1, best_err, best_cand);

    // 3-partition CEM=8 drops to Q_12 endpoints; merging the two closest subsets into 2-partition CEM=8/9
    // unlocks Q_40 endpoints and 83/192 exact 16/16 ASTC 2-partition shapes.
    int mid[3][3];
    for (int s = 0; s < 3; ++s)
        for (int c = 0; c < 3; ++c) mid[s][c] = (int(bc_e0[s][c]) + int(bc_e1[s][c])) >> 1;
    auto dist2 = [&](int a, int b) {
        const int dr = mid[a][0] - mid[b][0], dg = mid[a][1] - mid[b][1], db = mid[a][2] - mid[b][2];
        return dr * dr + dg * dg + db * db;
    };
    const int d01 = dist2(0, 1), d02 = dist2(0, 2), d12 = dist2(1, 2);
    const int outlier = (d01 <= d02 && d01 <= d12) ? 2 : ((d02 <= d12) ? 1 : 0);
    const Seed2& se2 = kBc7ThreeTo2[shape][outlier];
    const uint16_t raw_m2 = kAstcMasks.astc2[se2.seed];
    uint8_t pmap2[16];
    for (int t = 0; t < 16; ++t) pmap2[t] = uint8_t((raw_m2 >> t) & 1u);
    uint8_t me0[3][4]{}, me1[3][4]{};
    fit_partition_endpoints(px, uint16_t(~raw_m2), 3, me0[0], me1[0]);
    fit_partition_endpoints(px, raw_m2, 3, me0[1], me1[1]);
    try_single_plane_cand(px, 2, se2.seed, pmap2, 8, Q_4, me0, me1, best_err, best_cand);
    try_single_plane_cand(px, 2, se2.seed, pmap2, 9, Q_4, me0, me1, best_err, best_cand);
    best_cand.pack(out);
}

}  // namespace bptc
