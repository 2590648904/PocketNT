// BC4 and BC5 to 11-bit EAC R11 and RG11 blocks, for mobile GPUs without RGTC.
// After the Khronos Data Format Specification 1.3, sections 19 ("RGTC") and 22 ("ETC2" / EAC).
#include "bptc.hpp"

#if defined(__aarch64__) && defined(__ARM_NEON) && (!defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define PNT_EAC_NEON 1
#include <arm_neon.h>
#endif

namespace bptc {
namespace {

constexpr bool kEacLittleEndian =
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
    false;
#else
    true;
#endif

// Khronos Table 133: 3-bit modifier sets for 11-bit EAC R11 and RG11.
alignas(16) constexpr int8_t kEacMod[16][8] = {
    {-3, -6, -9, -15, 2, 5, 8, 14},   {-3, -7, -10, -13, 2, 6, 9, 12},
    {-2, -5, -8, -13, 1, 4, 7, 12},   {-2, -4, -6, -13, 1, 3, 5, 12},
    {-3, -6, -8, -12, 2, 5, 7, 11},   {-3, -7, -9, -11, 2, 6, 8, 10},
    {-4, -7, -8, -11, 3, 6, 7, 10},   {-3, -5, -8, -11, 2, 4, 7, 10},
    {-2, -6, -8, -10, 1, 5, 7, 9},    {-2, -5, -8, -10, 1, 4, 7, 9},
    {-2, -4, -8, -10, 1, 3, 7, 9},    {-2, -5, -7, -10, 1, 4, 6, 9},
    {-3, -4, -7, -10, 2, 3, 6, 9},    {-1, -2, -3, -10, 0, 1, 2, 9},
    {-4, -6, -8, -9, 3, 5, 7, 8},     {-3, -5, -7, -9, 2, 4, 6, 8},
};

constexpr int16_t kEacSpan[16] = {29, 25, 25, 25, 23, 21, 21, 21, 19, 19, 19, 19, 19, 19, 17, 17};

// 8 tables covering wide symmetric ramps and asymmetric inner clusters for sentinel blocks (e0 <= e1 with codes 6/7).
constexpr uint8_t kSentTabs[8] = {0, 1, 2, 3, 4, 6, 12, 13};
struct SentModTransposed {
    alignas(16) int16_t m[8][8];
};
consteval SentModTransposed make_sent_mod_transposed() {
    SentModTransposed r{};
    for (int j = 0; j < 8; ++j)
        for (int k = 0; k < 8; ++k) r.m[j][k] = kEacMod[kSentTabs[k]][j];
    return r;
}
constexpr SentModTransposed kSentModT = make_sent_mod_transposed();

struct EacMicroEntry {
    uint8_t mult_tab;  // (mult << 4) | tab
    int8_t base_off;
};

struct EacRampEntry {
    uint8_t mult_tab;  // (mult << 4) | tab
    int16_t c_rel;     // optimal 11-bit center offset from t_min
};

struct EacFastLuts {
    EacMicroEntry micro[2][4][8];  // [is_6step][span8 1..3][phase 0..7]
    EacRampEntry ramp[2][256];     // [is_6step][span8 0..255]
};

// Precomputes the optimal (table, multiplier, center offset) for all 255 non-zero 8-bit RGTC endpoint spans in both
// 8-point (e0 > e1) and 6-point (e0 < e1, no 6/7) linear modes. Shifting `base` by 1 moves every EAC level by 8 in
// both UNORM (8*b + 4) and SNORM (8*b), so one 1.1 KB table serves both formats without runtime table search.
consteval EacFastLuts make_eac_fast_luts() {
    uint16_t qerr[16][117]{};
    for (int tab = 0; tab < 16; ++tab) {
        for (int qi = 0; qi < 117; ++qi) {
            const int q = qi - 60;
            int bd = 32767;
            for (int j = 0; j < 8; ++j) {
                const int m4 = int(kEacMod[tab][j]) * 4;
                const int d = q > m4 ? (q - m4) : (m4 - q);
                if (d < bd) bd = d;
            }
            qerr[tab][qi] = uint16_t(bd * bd);
        }
    }

    EacFastLuts lut{};
    for (int is6 = 0; is6 < 2; ++is6) {
        const int npts = is6 ? 5 : 7;
        for (int s8 = 1; s8 <= 3; ++s8) {
            const int sp = (s8 * 2047 + 127) / 255;
            int pts[8]{};
            for (int i = 0; i <= npts; ++i) pts[i] = (i * sp + (npts >> 1)) / npts;
            uint32_t best_sse[8];
            for (int ph = 0; ph < 8; ++ph) best_sse[ph] = 0xFFFFFFFFu;
            for (int tab = 0; tab < 16; ++tab) {
                const int m_min4 = int(kEacMod[tab][3]) * 4, m_max4 = int(kEacMod[tab][7]) * 4;
                for (int mult = 0; mult <= (s8 >= 2 ? 1 : 0); ++mult) {
                    const int step = mult ? 8 : 1;
                    for (int c_rel = -8; c_rel <= 23; ++c_rel) {
                        uint32_t sse = 0;
                        for (int i = 0; i <= npts; ++i) {
                            const int q = ((pts[i] - c_rel) * 4) / step;
                            if (q < -60) { const int d = q - m_min4; sse += uint32_t(d * d); }
                            else if (q > 56) { const int d = q - m_max4; sse += uint32_t(d * d); }
                            else sse += qerr[tab][q + 60];
                        }
                        const int ph = (4 - c_rel) & 7;
                        if (sse < best_sse[ph]) {
                            best_sse[ph] = sse;
                            lut.micro[is6][s8][ph] = {uint8_t((mult << 4) | tab), int8_t((c_rel + ph - 4) >> 3)};
                        }
                    }
                }
            }
        }

        // Quarter-step table lookup avoids the 8-modifier inner loop; `r4 > 124` exceeds Table 0's 29-step span.
        uint32_t tab_err[16][125]{};
        int8_t tab_qoff[16][125]{};
        for (int tab = 0; tab < 16; ++tab) {
            const int m_min4 = int(kEacMod[tab][3]) * 4, m_max4 = int(kEacMod[tab][7]) * 4;
            for (int r4 = 1; r4 <= 124; ++r4) {
                uint32_t bs = 0xFFFFFFFFu;
                int8_t bo = 0;
                for (int qoff = -2; qoff <= 2; qoff += 2) {
                    const int c4 = (r4 + 4) / 2 + qoff;
                    uint32_t sse = 0;
                    for (int i = 0; i <= npts; ++i) {
                        const int q = (i * r4 + (npts >> 1)) / npts - c4;
                        if (q < -60) { const int d = q - m_min4; sse += uint32_t(d * d); }
                        else if (q > 56) { const int d = q - m_max4; sse += uint32_t(d * d); }
                        else sse += qerr[tab][q + 60];
                    }
                    if (sse < bs) { bs = sse; bo = int8_t(qoff); }
                }
                tab_err[tab][r4] = bs;
                tab_qoff[tab][r4] = bo;
            }
        }

        for (int s8 = 1; s8 <= 255; ++s8) {
            const int sp = (s8 * 2047 + 127) / 255;
            uint64_t best_sse = ~0ULL;
            for (int tab = 0; tab < 16; ++tab) {
                const int st = kEacSpan[tab];
                const int m0 = sp / (8 * st) < 1 ? 1 : (sp / (8 * st) > 15 ? 15 : sp / (8 * st));
                const int m1 = m0 < 15 ? m0 + 1 : 15;
                for (int mi = 0; mi < (m1 != m0 ? 2 : 1); ++mi) {
                    const int mult = mi ? m1 : m0;
                    const int step = mult * 8;
                    int r4 = (sp * 4 + (step >> 1)) / step;
                    if (r4 > 124) continue;
                    if (r4 < 1) r4 = 1;
                    const uint64_t scaled = uint64_t(tab_err[tab][r4]) * uint64_t(mult * mult);
                    if (scaled < best_sse) {
                        best_sse = scaled;
                        const int c_rel = (((r4 + 4) / 2 + int(tab_qoff[tab][r4])) * step) / 4;
                        lut.ramp[is6][s8] = {uint8_t((mult << 4) | tab), int16_t(c_rel)};
                    }
                }
            }
        }
    }
    return lut;
}

constexpr EacFastLuts kEacFast = make_eac_fast_luts();

constexpr int eac_clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

inline uint64_t eac_bswap64(uint64_t x) {
#if defined(__clang__) || defined(__GNUC__)
    return __builtin_bswap64(x);
#else
    return ((x & 0x00000000000000FFULL) << 56) | ((x & 0x000000000000FF00ULL) << 40) |
           ((x & 0x0000000000FF0000ULL) << 24) | ((x & 0x00000000FF000000ULL) << 8) |
           ((x & 0x000000FF00000000ULL) >> 8)  | ((x & 0x0000FF0000000000ULL) >> 24) |
           ((x & 0x00FF000000000000ULL) >> 40) | ((x & 0xFF00000000000000ULL) >> 56);
#endif
}

inline uint64_t eac_read_le64(const uint8_t p[8]) {
    uint64_t v;
    __builtin_memcpy(&v, p, 8);
    if constexpr (!kEacLittleEndian) v = eac_bswap64(v);
    return v;
}

inline void eac_write_be64(uint8_t p[8], uint64_t v) {
    if constexpr (kEacLittleEndian) v = eac_bswap64(v);
    __builtin_memcpy(p, &v, 8);
}

// Packs 8 3-bit indices from the bytes of a little-endian uint64_t into a 24-bit big-endian field.
inline uint32_t pack_8x3bit_be(uint64_t x) {
    uint64_t p = ((x << 3) | (x >> 8)) & 0x003F003F003F003FULL;
    uint64_t q = ((p << 6) | (p >> 16)) & 0x00000FFF00000FFFULL;
    return uint32_t((q << 12) | (q >> 32)) & 0xFFFFFFu;
}

// With multiplier 0 (step = 1 in 11-bit space), Tables 13, 14 and 15 cover every residual from
// 8*base+4 (UNORM) or 8*base (SNORM), giving exact 0-error constant blocks for all 11-bit values.
inline void encode_eac_r11_const_unorm(int t11, uint8_t out[8]) {
    static constexpr uint8_t kTab[8] = {14, 13, 13, 13, 13, 13, 13, 14};
    static constexpr uint8_t kIdx[8] = {0, 2, 1, 0, 4, 5, 6, 4};
    const uint32_t base = uint32_t(t11 >> 3), r = uint32_t(t11 & 7);
    eac_write_be64(out, (uint64_t(base) << 56) | (uint64_t(kTab[r]) << 48) | (uint64_t(kIdx[r]) * 0x249249249249ULL));
}

inline void encode_eac_r11_const_snorm(int t11, uint8_t out[8]) {
    static constexpr uint8_t kTab[15] = {15, 14, 15, 14, 13, 13, 13, 13, 13, 13, 14, 15, 14, 15, 14};
    static constexpr uint8_t kIdx[15] = {2, 1, 1, 0, 2, 1, 0, 4, 5, 6, 4, 5, 5, 6, 6};
    const int base = eac_clamp(t11 >= 0 ? ((t11 + 4) >> 3) : -((-t11 + 4) >> 3), -127, 127);
    const int u = (t11 - base * 8) + 7;
    eac_write_be64(out, (uint64_t(uint8_t(int8_t(base))) << 56) | (uint64_t(kTab[u]) << 48) | (uint64_t(kIdx[u]) * 0x249249249249ULL));
}

// Computes all 8 11-bit RGTC palette levels directly without runtime integer divisions (exact across all 65,536 pairs).
template <bool IsSigned>
inline void compute_bc4_palette_11_fast(int r0, int r1, int16_t T[8]) {
#if defined(PNT_EAC_NEON)
    static constexpr int16_t kW8_0[8] = {7, 0, 6, 5, 4, 3, 2, 1};
    static constexpr int16_t kW8_1[8] = {0, 7, 1, 2, 3, 4, 5, 6};
    static constexpr int16_t kW6_0[8] = {5, 0, 4, 3, 2, 1, 0, 0};
    static constexpr int16_t kW6_1[8] = {0, 5, 1, 2, 3, 4, 0, 0};
    if constexpr (!IsSigned) {
        if (r0 > r1) {
            const int16x8_t s = vmlaq_n_s16(vmulq_n_s16(vld1q_s16(kW8_0), int16_t(r0)), vld1q_s16(kW8_1), int16_t(r1));
            const int32x4_t n_lo = vaddq_s32(vmull_n_s16(vget_low_s16(s), 2047), vdupq_n_s32(892));
            const int32x4_t n_hi = vaddq_s32(vmull_n_s16(vget_high_s16(s), 2047), vdupq_n_s32(892));
            const int32x4_t q_lo = vshrq_n_s32(vqdmulhq_n_s32(n_lo, 4812289), 2);
            const int32x4_t q_hi = vshrq_n_s32(vqdmulhq_n_s32(n_hi, 4812289), 2);
            vst1q_s16(T, vcombine_s16(vmovn_s32(q_lo), vmovn_s32(q_hi)));
        } else {
            const int16x8_t s = vmlaq_n_s16(vmulq_n_s16(vld1q_s16(kW6_0), int16_t(r0)), vld1q_s16(kW6_1), int16_t(r1));
            const int32x4_t n_lo = vaddq_s32(vmull_n_s16(vget_low_s16(s), 2047), vdupq_n_s32(637));
            const int32x4_t n_hi = vaddq_s32(vmull_n_s16(vget_high_s16(s), 2047), vdupq_n_s32(637));
            int16x8_t q = vcombine_s16(vmovn_s32(vqdmulhq_n_s32(n_lo, 1684301)), vmovn_s32(vqdmulhq_n_s32(n_hi, 1684301)));
            q = vsetq_lane_s16(0, q, 6);
            q = vsetq_lane_s16(2047, q, 7);
            vst1q_s16(T, q);
        }
    } else {
        auto sdiv_vec = [](int16x8_t s, int32_t half, int32_t recip) -> int16x8_t {
            const int32x4_t p_lo = vmull_n_s16(vget_low_s16(s), 1023);
            const int32x4_t p_hi = vmull_n_s16(vget_high_s16(s), 1023);
            const uint32x4_t neg_lo = vcltq_s32(p_lo, vdupq_n_s32(0));
            const uint32x4_t neg_hi = vcltq_s32(p_hi, vdupq_n_s32(0));
            const int32x4_t a_lo = vaddq_s32(vabsq_s32(p_lo), vdupq_n_s32(half));
            const int32x4_t a_hi = vaddq_s32(vabsq_s32(p_hi), vdupq_n_s32(half));
            int32x4_t q_lo = vqdmulhq_n_s32(a_lo, recip);
            int32x4_t q_hi = vqdmulhq_n_s32(a_hi, recip);
            q_lo = vbslq_s32(neg_lo, vnegq_s32(q_lo), q_lo);
            q_hi = vbslq_s32(neg_hi, vnegq_s32(q_hi), q_hi);
            return vcombine_s16(vmovn_s32(q_lo), vmovn_s32(q_hi));
        };
        if (r0 > r1) {
            const int16x8_t s = vmlaq_n_s16(vmulq_n_s16(vld1q_s16(kW8_0), int16_t(r0)), vld1q_s16(kW8_1), int16_t(r1));
            vst1q_s16(T, sdiv_vec(s, 444, 2415618));
        } else {
            const int16x8_t s = vmlaq_n_s16(vmulq_n_s16(vld1q_s16(kW6_0), int16_t(r0)), vld1q_s16(kW6_1), int16_t(r1));
            int16x8_t q = sdiv_vec(s, 317, 3381865);
            q = vsetq_lane_s16(-1023, q, 6);
            q = vsetq_lane_s16(1023, q, 7);
            vst1q_s16(T, q);
        }
    }
#else
    if constexpr (!IsSigned) {
        T[0] = int16_t((r0 * 2047 + 127) / 255);
        T[1] = int16_t((r1 * 2047 + 127) / 255);
        if (r0 > r1) {
            for (int i = 1; i <= 6; ++i) T[i + 1] = int16_t((((7 - i) * r0 + i * r1) * 2047 + 892) / 1785);
        } else {
            for (int i = 1; i <= 4; ++i) T[i + 1] = int16_t((((5 - i) * r0 + i * r1) * 2047 + 637) / 1275);
            T[6] = 0;
            T[7] = 2047;
        }
    } else {
        auto sdiv = [](int num, int den) -> int16_t {
            return int16_t((num >= 0 ? (num + den / 2) : (num - den / 2)) / den);
        };
        T[0] = sdiv(r0 * 1023, 127);
        T[1] = sdiv(r1 * 1023, 127);
        if (r0 > r1) {
            for (int i = 1; i <= 6; ++i) T[i + 1] = sdiv(((7 - i) * r0 + i * r1) * 1023, 889);
        } else {
            for (int i = 1; i <= 4; ++i) T[i + 1] = sdiv(((5 - i) * r0 + i * r1) * 1023, 635);
            T[6] = -1023;
            T[7] = 1023;
        }
    }
#endif
}

template <bool IsSigned>
void encode_eac_r11_from_bc4(const uint8_t block[8], uint8_t out[8]) {
    constexpr int kQMin = IsSigned ? -1023 : 0;
    constexpr int kQMax = IsSigned ? 1023 : 2047;
    // Khronos §22.7 forbids base -128 (0x80) in signed EAC.
    constexpr int kBaseMin = IsSigned ? -127 : 0;
    constexpr int kBaseMax = IsSigned ? 127 : 255;

    const uint64_t raw64 = eac_read_le64(block);
    const uint8_t b0_raw = uint8_t(raw64), b1_raw = uint8_t(raw64 >> 8);
    const uint64_t bits = raw64 >> 16;
    const uint64_t m67 = ((bits >> 1) & (bits >> 2)) & 0x249249249249ULL;

    int r0, r1;
    if constexpr (!IsSigned) {
        r0 = b0_raw;
        r1 = b1_raw;
    } else {
        r0 = int8_t(b0_raw) == -128 ? -127 : int(int8_t(b0_raw));
        r1 = int8_t(b1_raw) == -128 ? -127 : int(int8_t(b1_raw));
    }

    if ((r0 == r1 && m67 == 0) || bits == 0ULL) {
        if constexpr (!IsSigned) encode_eac_r11_const_unorm((r0 * 2047 + 127) / 255, out);
        else {
            const int num = r0 * 1023;
            encode_eac_r11_const_snorm((num >= 0 ? (num + 63) : (num - 63)) / 127, out);
        }
        return;
    }
    if (bits == 0x249249249249ULL) {
        if constexpr (!IsSigned) encode_eac_r11_const_unorm((r1 * 2047 + 127) / 255, out);
        else {
            const int num = r1 * 1023;
            encode_eac_r11_const_snorm((num >= 0 ? (num + 63) : (num - 63)) / 127, out);
        }
        return;
    }

    alignas(16) int16_t T[8];
    compute_bc4_palette_11_fast<IsSigned>(r0, r1, T);

#if defined(PNT_EAC_NEON)
    // Unpack 16 3-bit BC4 indices and transpose row-major (4y + x) to EAC's column-major (4x + y).
    static constexpr uint8_t kLoIdx[16] = {2, 3, 2, 3, 2, 3, 3, 4, 3, 4, 3, 4, 4, 5, 4, 5};
    static constexpr uint8_t kHiIdx[16] = {5, 6, 5, 6, 5, 6, 6, 7, 6, 7, 6, 7, 7, 0xFF, 7, 0xFF};
    static constexpr int16_t kShift[8] = {0, -3, -6, -1, -4, -7, -2, -5};
    static constexpr uint8_t kTrans4x4[16] = {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15};
    const uint8x16_t raw = vcombine_u8(vld1_u8(block), vdup_n_u8(0));
    const uint16x8_t u_lo = vreinterpretq_u16_u8(vqtbl1q_u8(raw, vld1q_u8(kLoIdx)));
    const uint16x8_t u_hi = vreinterpretq_u16_u8(vqtbl1q_u8(raw, vld1q_u8(kHiIdx)));
    const int16x8_t sh = vld1q_s16(kShift);
    const uint8x16_t bc4_row = vandq_u8(vuzp1q_u8(vreinterpretq_u8_u16(vshlq_u16(u_lo, sh)),
                                                  vreinterpretq_u8_u16(vshlq_u16(u_hi, sh))),
                                        vdupq_n_u8(7));
    const uint8x16_t bc4_col_v = vqtbl1q_u8(bc4_row, vld1q_u8(kTrans4x4));
#else
    uint8_t bc4_col[16];
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 4; ++y)
            bc4_col[x * 4 + y] = uint8_t((bits >> (3 * (y * 4 + x))) & 7u);
#endif

    int best_tab = 0, best_base = 0, best_mult = 1;

    // O(1) LUT fast-path for all 8-point ramps (e0 > e1) and 6-point ramps without 0/1 sentinels (>95% of blocks).
    if (r0 > r1 || m67 == 0ULL) {
        const int is6 = (r0 < r1) ? 1 : 0;
        const int t_min = (r0 > r1) ? T[1] : T[0];
        const int t_max = (r0 > r1) ? T[0] : T[1];
        const int sp = t_max - t_min;
        const int s8 = eac_clamp((sp + 4) >> 3, 1, 255);
        if (s8 <= 3) {
            const int b0_base = IsSigned ? ((t_min + 4) >> 3) : (t_min >> 3);
            const int ph = IsSigned ? (t_min - (8 * b0_base - 4)) : (t_min - 8 * b0_base);
            const EacMicroEntry e = kEacFast.micro[is6][s8][ph & 7];
            best_tab = e.mult_tab & 0xFu;
            best_mult = e.mult_tab >> 4;
            best_base = eac_clamp(b0_base + int(e.base_off), kBaseMin, kBaseMax);
        } else {
            const EacRampEntry e = kEacFast.ramp[is6][s8];
            best_tab = e.mult_tab & 0xFu;
            best_mult = e.mult_tab >> 4;
            const int ct = t_min + int(e.c_rel);
            best_base = eac_clamp(IsSigned ? ((ct + 4) >> 3) : (ct >> 3), kBaseMin, kBaseMax);
        }
    } else {
        // Sentinel fallback (e0 <= e1 with codes 6 or 7 present): evaluate 8 wing/full-span tables in two batches.
        uint16_t w[8] = {};
#if defined(PNT_EAC_NEON)
        uint8_t bc4_col_tmp[16];
        vst1q_u8(bc4_col_tmp, bc4_col_v);
        for (int k = 0; k < 16; ++k) w[bc4_col_tmp[k]]++;
#else
        for (int k = 0; k < 16; ++k) w[bc4_col[k]]++;
#endif
        int t_min = 32767, t_max = -32768, int_min = 32767, int_max = -32768, int_cnt = 0;
        int16_t active_T[8];
        uint16_t active_w[8];
        int active_n = 0;
        for (int c = 0; c < 8; ++c) {
            if (w[c]) {
                if (T[c] < t_min) t_min = T[c];
                if (T[c] > t_max) t_max = T[c];
                if (c < 6) {
                    if (T[c] < int_min) int_min = T[c];
                    if (T[c] > int_max) int_max = T[c];
                    int_cnt += w[c];
                }
                active_T[active_n] = T[c];
                active_w[active_n] = w[c];
                active_n++;
            }
        }
        if (t_min == t_max) {
            if constexpr (!IsSigned) encode_eac_r11_const_unorm(t_min, out);
            else encode_eac_r11_const_snorm(t_min, out);
            return;
        }
        if (!int_cnt) { int_min = t_min; int_max = t_max; }

        const int sp = t_max - t_min;
        auto base_for_mid = [](int mid2, int step) -> int {
            const int num = mid2 + step - (IsSigned ? 0 : 8);
            return num >= 0 ? ((num + 8) >> 4) : -((-num + 8) >> 4);
        };

        alignas(16) int16_t b_a[8], st_a[8], m_a[8], b_b[8], st_b[8], m_b[8];
        for (int k = 0; k < 8; ++k) {
            const int tab = kSentTabs[k];
            const int st = kEacSpan[tab];
            const int m0 = (sp <= st) ? 0 : eac_clamp((sp + 4 * st) / (8 * st), 1, 15);
            const int s0 = m0 ? (m0 * 8) : 1;
            m_a[k] = int16_t(m0);
            st_a[k] = int16_t(s0);
            b_a[k] = int16_t(eac_clamp(base_for_mid(t_min + t_max, s0), kBaseMin, kBaseMax));

            int mw = m0 < 15 ? m0 + 1 : 15;
            int bw = b_a[k];
            if (w[6] && !w[7]) {
                const int smin = int(kEacMod[tab][6]) - int(kEacMod[tab][3]);
                mw = eac_clamp((int_max - kQMin + 8 * smin - 1) / (8 * smin), 1, 15);
                const int ct = int_max - int(kEacMod[tab][6]) * mw * 8;
                bw = eac_clamp(((ct - (IsSigned ? 0 : 4)) + (ct >= 0 ? 4 : -4)) / 8, kBaseMin, kBaseMax);
            } else if (w[7] && !w[6]) {
                const int smax = int(kEacMod[tab][7]) - int(kEacMod[tab][1]);
                mw = eac_clamp((kQMax - int_min + 8 * smax - 1) / (8 * smax), 1, 15);
                const int ct = int_min - int(kEacMod[tab][1]) * mw * 8;
                bw = eac_clamp(((ct - (IsSigned ? 0 : 4)) + (ct >= 0 ? 4 : -4)) / 8, kBaseMin, kBaseMax);
            } else {
                mw = eac_clamp(((kQMax - kQMin) + 8 * st - 1) / (8 * st), 1, 15);
                const int stepw = mw * 8;
                const int c_lo = kQMax - int(kEacMod[tab][7]) * stepw;
                const int c_hi = kQMin - int(kEacMod[tab][3]) * stepw;
                const int imid = (int_min + int_max) >> 1;
                const int cp = (c_lo <= c_hi) ? eac_clamp(imid, c_lo, c_hi) : ((c_lo + c_hi) >> 1);
                bw = eac_clamp(((cp - (IsSigned ? 0 : 4)) + (cp >= 0 ? 4 : -4)) / 8, kBaseMin, kBaseMax);
            }
            m_b[k] = int16_t(mw);
            st_b[k] = int16_t(mw * 8);
            b_b[k] = int16_t(bw);
        }

        uint32_t best_sse = 0xFFFFFFFFu;
#if defined(PNT_EAC_NEON)
        const int16x8_t qmin_v = vdupq_n_s16(kQMin), qmax_v = vdupq_n_s16(kQMax);
        auto eval_batch = [&](const int16_t bases[8], const int16_t steps[8], const int16_t mults[8]) {
            const int16x8_t bv = vld1q_s16(bases), sv = vld1q_s16(steps);
            const int16x8_t cv = IsSigned ? vshlq_n_s16(bv, 3) : vorrq_s16(vshlq_n_s16(bv, 3), vdupq_n_s16(4));
            int16x8_t r[8];
            for (int j = 0; j < 8; ++j)
                r[j] = vmaxq_s16(vminq_s16(vmlaq_s16(cv, vld1q_s16(kSentModT.m[j]), sv), qmax_v), qmin_v);
            uint32x4_t acc_lo = vdupq_n_u32(0), acc_hi = vdupq_n_u32(0);
            for (int a = 0; a < active_n; ++a) {
                const int16x8_t tc = vdupq_n_s16(active_T[a]);
                uint16x8_t d = vreinterpretq_u16_s16(vabdq_s16(tc, r[0]));
                for (int j = 1; j < 8; ++j) d = vminq_u16(d, vreinterpretq_u16_s16(vabdq_s16(tc, r[j])));
                acc_lo = vmlaq_n_u32(acc_lo, vmull_u16(vget_low_u16(d), vget_low_u16(d)), active_w[a]);
                acc_hi = vmlaq_n_u32(acc_hi, vmull_high_u16(d, d), active_w[a]);
            }
            alignas(16) uint32_t sse8[8];
            vst1q_u32(sse8, acc_lo);
            vst1q_u32(sse8 + 4, acc_hi);
            for (int l = 0; l < 8; ++l) {
                if (sse8[l] < best_sse) {
                    best_sse = sse8[l];
                    best_tab = kSentTabs[l];
                    best_base = bases[l];
                    best_mult = mults[l];
                }
            }
        };
        eval_batch(b_a, st_a, m_a);
        if (best_sse > 0) eval_batch(b_b, st_b, m_b);
#else
        (void)kSentModT;
        auto eval_batch = [&](const int16_t bases[8], const int16_t steps[8], const int16_t mults[8]) {
            for (int l = 0; l < 8; ++l) {
                const int tab = kSentTabs[l];
                const int center = IsSigned ? (bases[l] * 8) : (bases[l] * 8 + 4);
                uint32_t sse = 0;
                for (int a = 0; a < active_n; ++a) {
                    int bd = 32767;
                    for (int j = 0; j < 8; ++j) {
                        const int rv = eac_clamp(center + int(kEacMod[tab][j]) * steps[l], kQMin, kQMax);
                        const int d = active_T[a] > rv ? (active_T[a] - rv) : (rv - active_T[a]);
                        if (d < bd) bd = d;
                    }
                    sse += uint32_t(bd * bd) * uint32_t(active_w[a]);
                }
                if (sse < best_sse) {
                    best_sse = sse;
                    best_tab = tab;
                    best_base = bases[l];
                    best_mult = mults[l];
                }
            }
        };
        eval_batch(b_a, st_a, m_a);
        if (best_sse > 0) eval_batch(b_b, st_b, m_b);
#endif
    }

    const int center = IsSigned ? (best_base * 8) : (best_base * 8 + 4);
    const int step = best_mult ? (best_mult * 8) : 1;
#if defined(PNT_EAC_NEON)
    const int16x8_t tv = vld1q_s16(T);
    const int16x8_t qmin_v = vdupq_n_s16(kQMin), qmax_v = vdupq_n_s16(kQMax);
    int16x8_t rw = vmlaq_n_s16(vdupq_n_s16(int16_t(center)), vmovl_s8(vld1_s8(kEacMod[best_tab])), int16_t(step));
    rw = vmaxq_s16(vminq_s16(rw, qmax_v), qmin_v);
    uint16x8_t bd = vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 0)));
    uint16x8_t bi = vdupq_n_u16(0);
    auto step_idx = [&](uint16x8_t d_j, uint16_t j) {
        const uint16x8_t lt = vcltq_u16(d_j, bd);
        bd = vminq_u16(d_j, bd);
        bi = vbslq_u16(lt, vdupq_n_u16(j), bi);
    };
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 1))), 1);
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 2))), 2);
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 3))), 3);
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 4))), 4);
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 5))), 5);
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 6))), 6);
    step_idx(vreinterpretq_u16_s16(vabdq_s16(tv, vdupq_laneq_s16(rw, 7))), 7);
    const uint8x16_t map8_v = vcombine_u8(vmovn_u16(bi), vdup_n_u8(0));
    const uint8x16_t eac_col_v = vqtbl1q_u8(map8_v, bc4_col_v);
    const uint64_t lo8 = vgetq_lane_u64(vreinterpretq_u64_u8(eac_col_v), 0);
    const uint64_t hi8 = vgetq_lane_u64(vreinterpretq_u64_u8(eac_col_v), 1);
#else
    int16_t rw[8];
    for (int j = 0; j < 8; ++j) rw[j] = int16_t(eac_clamp(center + int(kEacMod[best_tab][j]) * step, kQMin, kQMax));
    uint8_t map8[8] = {};
    for (int c = 0; c < 8; ++c) {
        int bj = 0, bd = T[c] > rw[0] ? (T[c] - rw[0]) : (rw[0] - T[c]);
        for (int j = 1; j < 8; ++j) {
            const int d = T[c] > rw[j] ? (T[c] - rw[j]) : (rw[j] - T[c]);
            if (d < bd) {
                bd = d;
                bj = j;
            }
        }
        map8[c] = uint8_t(bj);
    }
    uint8_t eac_col[16];
    for (int k = 0; k < 16; ++k) eac_col[k] = map8[bc4_col[k]];
    uint64_t lo8, hi8;
    __builtin_memcpy(&lo8, eac_col, 8);
    __builtin_memcpy(&hi8, eac_col + 8, 8);
    if constexpr (!kEacLittleEndian) {
        lo8 = eac_bswap64(lo8);
        hi8 = eac_bswap64(hi8);
    }
#endif
    const uint8_t base_byte = IsSigned ? uint8_t(int8_t(best_base)) : uint8_t(best_base);
    eac_write_be64(out, (uint64_t(base_byte) << 56) | (uint64_t(uint32_t((best_mult << 4) | best_tab)) << 48) |
                        (uint64_t(pack_8x3bit_be(lo8)) << 24) | uint64_t(pack_8x3bit_be(hi8)));
}

}  // namespace

void transcode_bc4_eac(const uint8_t block[8], bool is_signed, uint8_t out[8]) {
    if (is_signed) encode_eac_r11_from_bc4<true>(block, out);
    else encode_eac_r11_from_bc4<false>(block, out);
}

void transcode_bc5_eac(const uint8_t block[16], bool is_signed, uint8_t out[16]) {
    if (is_signed) {
        encode_eac_r11_from_bc4<true>(block, out);
        encode_eac_r11_from_bc4<true>(block + 8, out + 8);
    } else {
        encode_eac_r11_from_bc4<false>(block, out);
        encode_eac_r11_from_bc4<false>(block + 8, out + 8);
    }
}

}  // namespace bptc
