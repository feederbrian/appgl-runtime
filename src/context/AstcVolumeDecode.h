// Three-dimensional ASTC blocks (OES_texture_compression_astc), decoded on
// the GPU when an image is specified.
//
// Metal's pixel formats hold ASTC blocks of two dimensions only, so a level
// of a three-dimensional ASTC format is decoded into a three-dimensional
// texture Metal can sample: RGBA16Float for the linear formats, holding the
// FP16 value the format's decoding procedure returns for each component,
// and RGBA8Unorm_sRGB for the sRGB formats, holding the top 8 bits of the
// interpolation for each component, which the sampler converts to linear.
// The blocks themselves are kept with the level, so GetCompressedTexImage
// returns them as they were given.
//
// The kernel below follows appendix C.2 of the extension's specification
// (the ASTC format), texel by texel, for the LDR profile: a partition with an
// HDR colour endpoint mode, an HDR void-extent block and every illegal
// encoding (C.2.24) decode to the error colour, opaque magenta.
//
// The decode core between the two markers uses no vector type and no
// Metal-only function apart from clz and reverse_bits, so the same text also
// compiles as C++ for a host-side check of the kernel's arithmetic.

#pragma once

#include <cstddef>
#include <cstdint>

namespace appgl {

// One decode: the blocks of a region of one level, x fastest, then y, then
// z, and where the region's texels go in the level.
struct AstcVolumeDecodeRegion {
    const void* blocks = nullptr;
    std::size_t blockBytes = 0;
    std::uint32_t blockWidth = 0;
    std::uint32_t blockHeight = 0;
    std::uint32_t blockDepth = 0;
    std::uint32_t x = 0;       // the region's origin in the level, in texels
    std::uint32_t y = 0;
    std::uint32_t z = 0;
    std::uint32_t width = 0;   // the region's size, inside the level
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t level = 0;
    bool srgb = false;
};

// The kernel's parameters at buffer index 2 (AppGLAstcVolumeParams).
struct AstcVolumeDecodeParams {
    std::uint32_t blockWidth = 0;
    std::uint32_t blockHeight = 0;
    std::uint32_t blockDepth = 0;
    std::uint32_t blocksPerRow = 0;    // blocks along x in the block array
    std::uint32_t blocksPerImage = 0;  // blocks in one layer of the array
    std::uint32_t width = 0;           // texels decoded along x
    std::uint32_t height = 0;          // texels decoded along y
    std::uint32_t depth = 0;           // texels decoded along z
    std::uint32_t srgb = 0;            // 1: RGBA8 sRGB texels, 0: RGBA16F
};

inline const char* astcVolumeDecodeKernelName() {
    return "appgl_astc_volume_decode";
}

inline const char* astcVolumeDecodeKernelSource() {
    return R"MSL(#include <metal_stdlib>
using namespace metal;

// APPGL-ASTC-CORE-BEGIN
// Integer sequence encoding ranges (C.2.12): trits, quints, bits, in the
// order of the colour endpoint range table, 0..1 up to 0..255.
constant uint appgl_astc_trits[21] = {0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};
constant uint appgl_astc_quints[21] = {0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};
constant uint appgl_astc_bitcount[21] = {1, 0, 2, 0, 1, 3, 1, 2, 4, 2, 3, 5, 3, 4, 6, 4, 5, 7, 5, 6, 8};

static uint appgl_astc_ise_bits(uint range, uint count) {
    uint b = count * appgl_astc_bitcount[range];
    if (appgl_astc_trits[range] != 0u) {
        b += (8u * count + 4u) / 5u;
    }
    if (appgl_astc_quints[range] != 0u) {
        b += (7u * count + 2u) / 3u;
    }
    return b;
}

// Bits [pos, pos + count) of the 128-bit block, least significant first;
// a bit at or above `limit` reads 0 (C.2.12).
static uint appgl_astc_read(thread const uint* w, int pos, int count, int limit) {
    int end = pos + count;
    if (end > limit) {
        end = limit;
    }
    if (end > 128) {
        end = 128;
    }
    if (pos < 0 || end <= pos) {
        return 0u;
    }
    const int n = end - pos;
    const uint word = uint(pos) >> 5;
    const uint shift = uint(pos) & 31u;
    uint v = w[word] >> shift;
    if (shift != 0u && word < 3u) {
        v |= w[word + 1u] << (32u - shift);
    }
    return n >= 32 ? v : (v & ((1u << uint(n)) - 1u));
}

// Trit j of the five a T[7:0] group packs (C.2.12).
static uint appgl_astc_trit(uint t8, uint j) {
    uint c;
    uint t[5];
    if (((t8 >> 2) & 7u) == 7u) {
        c = (((t8 >> 5) & 7u) << 2) | (t8 & 3u);
        t[4] = 2u;
        t[3] = 2u;
    } else {
        c = t8 & 0x1Fu;
        if (((t8 >> 5) & 3u) == 3u) {
            t[4] = 2u;
            t[3] = (t8 >> 7) & 1u;
        } else {
            t[4] = (t8 >> 7) & 1u;
            t[3] = (t8 >> 5) & 3u;
        }
    }
    if ((c & 3u) == 3u) {
        t[2] = 2u;
        t[1] = (c >> 4) & 1u;
        t[0] = (((c >> 3) & 1u) << 1) | ((c >> 2) & 1u & ~(c >> 3));
    } else if (((c >> 2) & 3u) == 3u) {
        t[2] = 2u;
        t[1] = 2u;
        t[0] = c & 3u;
    } else {
        t[2] = (c >> 4) & 1u;
        t[1] = (c >> 2) & 3u;
        t[0] = (((c >> 1) & 1u) << 1) | (c & 1u & ~(c >> 1));
    }
    return t[j];
}

// Quint j of the three a Q[6:0] group packs (C.2.12).
static uint appgl_astc_quint(uint q7, uint j) {
    uint q[3];
    if (((q7 >> 1) & 3u) == 3u && ((q7 >> 5) & 3u) == 0u) {
        const uint low = q7 & 1u;
        q[2] = (low << 2) | ((((q7 >> 4) & 1u) & ~low & 1u) << 1) | (((q7 >> 3) & 1u) & ~low & 1u);
        q[1] = 4u;
        q[0] = 4u;
        return q[j];
    }
    uint c;
    if (((q7 >> 1) & 3u) == 3u) {
        q[2] = 4u;
        c = (((q7 >> 3) & 3u) << 3) | (((~(q7 >> 5)) & 3u) << 1) | (q7 & 1u);
    } else {
        q[2] = (q7 >> 5) & 3u;
        c = q7 & 0x1Fu;
    }
    if ((c & 7u) == 5u) {
        q[1] = 4u;
        q[0] = (c >> 3) & 3u;
    } else {
        q[1] = (c >> 3) & 3u;
        q[0] = c & 7u;
    }
    return q[j];
}

// Value i of a sequence of `range` whose bit k is block bit start + k, the
// sequence `length` bits long (C.2.12).
static uint appgl_astc_ise_value(thread const uint* w, int start, int length, uint range, uint i) {
    const int limit = start + length;
    const uint n = appgl_astc_bitcount[range];
    const int in = int(n);
    if (appgl_astc_trits[range] != 0u) {
        const uint j = i % 5u;
        const int base = start + int(i / 5u) * (8 + 5 * in);
        int moff = 0;
        if (j == 1u) moff = in + 2;
        if (j == 2u) moff = 2 * in + 4;
        if (j == 3u) moff = 3 * in + 5;
        if (j == 4u) moff = 4 * in + 7;
        const uint m = appgl_astc_read(w, base + moff, in, limit);
        const uint t8 = appgl_astc_read(w, base + in, 2, limit) |
                        (appgl_astc_read(w, base + 2 * in + 2, 2, limit) << 2) |
                        (appgl_astc_read(w, base + 3 * in + 4, 1, limit) << 4) |
                        (appgl_astc_read(w, base + 4 * in + 5, 2, limit) << 5) |
                        (appgl_astc_read(w, base + 5 * in + 7, 1, limit) << 7);
        return (appgl_astc_trit(t8, j) << n) | m;
    }
    if (appgl_astc_quints[range] != 0u) {
        const uint j = i % 3u;
        const int base = start + int(i / 3u) * (7 + 3 * in);
        int moff = 0;
        if (j == 1u) moff = in + 3;
        if (j == 2u) moff = 2 * in + 5;
        const uint m = appgl_astc_read(w, base + moff, in, limit);
        const uint q7 = appgl_astc_read(w, base + in, 3, limit) |
                        (appgl_astc_read(w, base + 2 * in + 3, 2, limit) << 3) |
                        (appgl_astc_read(w, base + 3 * in + 5, 2, limit) << 5);
        return (appgl_astc_quint(q7, j) << n) | m;
    }
    return appgl_astc_read(w, start + int(i * n), in, limit);
}

// Colour endpoint unquantization to 0..255 (C.2.13).
static uint appgl_astc_unquant_color(uint range, uint v) {
    const uint n = appgl_astc_bitcount[range];
    if (appgl_astc_trits[range] == 0u && appgl_astc_quints[range] == 0u) {
        const uint x = v << (8u - n);
        uint out = x;
        for (uint s = n; s < 8u; s += n) {
            out |= x >> s;
        }
        return out & 0xFFu;
    }
    const uint m = v & ((1u << n) - 1u);
    const uint d = v >> n;
    const uint a = m & 1u;
    const uint b = (m >> 1) & 1u;
    const uint c = (m >> 2) & 1u;
    const uint e = (m >> 3) & 1u;
    const uint f = (m >> 4) & 1u;
    const uint g = (m >> 5) & 1u;
    const uint aa = a != 0u ? 0x1FFu : 0u;
    uint bb = 0u;
    uint cc = 0u;
    if (range == 4u) { cc = 204u; }
    if (range == 6u) { cc = 113u; }
    if (range == 7u) { bb = (b << 8) | (b << 4) | (b << 2) | (b << 1); cc = 93u; }
    if (range == 9u) { bb = (b << 8) | (b << 3) | (b << 2); cc = 54u; }
    if (range == 10u) { bb = (c << 8) | (b << 7) | (c << 3) | (b << 2) | (c << 1) | b; cc = 44u; }
    if (range == 12u) { bb = (c << 8) | (b << 7) | (c << 2) | (b << 1) | c; cc = 26u; }
    if (range == 13u) { bb = (e << 8) | (c << 7) | (b << 6) | (e << 2) | (c << 1) | b; cc = 22u; }
    if (range == 15u) { bb = (e << 8) | (c << 7) | (b << 6) | (e << 1) | c; cc = 13u; }
    if (range == 16u) { bb = (f << 8) | (e << 7) | (c << 6) | (b << 5) | (f << 1) | e; cc = 11u; }
    if (range == 18u) { bb = (f << 8) | (e << 7) | (c << 6) | (b << 5) | f; cc = 6u; }
    if (range == 19u) { bb = (g << 8) | (f << 7) | (e << 6) | (c << 5) | (b << 4) | g; cc = 5u; }
    uint t = d * cc + bb;
    t ^= aa;
    t = (aa & 0x80u) | (t >> 2);
    return t & 0xFFu;
}

// Weight unquantization to 0..64 (C.2.17).
static uint appgl_astc_unquant_weight(uint range, uint v) {
    const uint n = appgl_astc_bitcount[range];
    uint t;
    if (appgl_astc_trits[range] == 0u && appgl_astc_quints[range] == 0u) {
        const uint x = v << (6u - n);
        uint out = x;
        for (uint s = n; s < 6u; s += n) {
            out |= x >> s;
        }
        t = out & 0x3Fu;
    } else if (n == 0u) {
        if (appgl_astc_trits[range] != 0u) {
            t = v == 0u ? 0u : (v == 1u ? 32u : 63u);
        } else {
            t = v == 0u ? 0u : (v == 1u ? 16u : (v == 2u ? 32u : (v == 3u ? 47u : 63u)));
        }
    } else {
        const uint m = v & ((1u << n) - 1u);
        const uint d = v >> n;
        const uint a = m & 1u;
        const uint b = (m >> 1) & 1u;
        const uint c = (m >> 2) & 1u;
        const uint aa = a != 0u ? 0x7Fu : 0u;
        uint bb = 0u;
        uint cc = 0u;
        if (range == 4u) { cc = 50u; }
        if (range == 6u) { cc = 28u; }
        if (range == 7u) { bb = (b << 6) | (b << 2) | b; cc = 23u; }
        if (range == 9u) { bb = (b << 6) | (b << 1); cc = 13u; }
        if (range == 10u) { bb = (c << 6) | (b << 5) | (c << 1) | b; cc = 11u; }
        t = d * cc + bb;
        t ^= aa;
        t = (aa & 0x20u) | (t >> 2);
    }
    if (t > 32u) {
        t += 1u;
    }
    return t;
}

static uint appgl_astc_hash52(uint p) {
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

// The partition of texel (x, y, z) (C.2.21).
static uint appgl_astc_partition(uint seed, uint x, uint y, uint z, uint count, bool small_block) {
    if (small_block) {
        x <<= 1;
        y <<= 1;
        z <<= 1;
    }
    seed += (count - 1u) * 1024u;
    const uint rnum = appgl_astc_hash52(seed);
    uint s1 = rnum & 0xFu;
    uint s2 = (rnum >> 4) & 0xFu;
    uint s3 = (rnum >> 8) & 0xFu;
    uint s4 = (rnum >> 12) & 0xFu;
    uint s5 = (rnum >> 16) & 0xFu;
    uint s6 = (rnum >> 20) & 0xFu;
    uint s7 = (rnum >> 24) & 0xFu;
    uint s8 = (rnum >> 28) & 0xFu;
    uint s9 = (rnum >> 18) & 0xFu;
    uint s10 = (rnum >> 22) & 0xFu;
    uint s11 = (rnum >> 26) & 0xFu;
    uint s12 = ((rnum >> 30) | (rnum << 2)) & 0xFu;
    s1 *= s1; s2 *= s2; s3 *= s3; s4 *= s4; s5 *= s5; s6 *= s6;
    s7 *= s7; s8 *= s8; s9 *= s9; s10 *= s10; s11 *= s11; s12 *= s12;
    uint sh1;
    uint sh2;
    if ((seed & 1u) != 0u) {
        sh1 = (seed & 2u) != 0u ? 4u : 5u;
        sh2 = count == 3u ? 6u : 5u;
    } else {
        sh1 = count == 3u ? 6u : 5u;
        sh2 = (seed & 2u) != 0u ? 4u : 5u;
    }
    const uint sh3 = (seed & 0x10u) != 0u ? sh1 : sh2;
    s1 >>= sh1; s2 >>= sh2; s3 >>= sh1; s4 >>= sh2;
    s5 >>= sh1; s6 >>= sh2; s7 >>= sh1; s8 >>= sh2;
    s9 >>= sh3; s10 >>= sh3; s11 >>= sh3; s12 >>= sh3;
    uint a = (s1 * x + s2 * y + s11 * z + (rnum >> 14)) & 0x3Fu;
    uint b = (s3 * x + s4 * y + s12 * z + (rnum >> 10)) & 0x3Fu;
    uint c = (s5 * x + s6 * y + s9 * z + (rnum >> 6)) & 0x3Fu;
    uint d = (s7 * x + s8 * y + s10 * z + (rnum >> 2)) & 0x3Fu;
    if (count < 4u) {
        d = 0u;
    }
    if (count < 3u) {
        c = 0u;
    }
    if (a >= b && a >= c && a >= d) {
        return 0u;
    }
    if (b >= c && b >= d) {
        return 1u;
    }
    if (c >= d) {
        return 2u;
    }
    return 3u;
}

static void appgl_astc_bit_transfer_signed(thread int* a, thread int* b) {
    *b >>= 1;
    *b |= *a & 0x80;
    *a >>= 1;
    *a &= 0x3F;
    if ((*a & 0x20) != 0) {
        *a -= 0x40;
    }
}

static int appgl_astc_clamp255(int v) {
    return v < 0 ? 0 : (v > 255 ? 255 : v);
}

// LDR colour endpoint modes (C.2.14); false for an HDR mode.
static bool appgl_astc_ldr_endpoints(uint cem, thread int* v, thread int* e0, thread int* e1) {
    if (cem == 0u) {
        e0[0] = v[0]; e0[1] = v[0]; e0[2] = v[0]; e0[3] = 0xFF;
        e1[0] = v[1]; e1[1] = v[1]; e1[2] = v[1]; e1[3] = 0xFF;
        return true;
    }
    if (cem == 1u) {
        const int lum0 = (v[0] >> 2) | (v[1] & 0xC0);
        int lum1 = lum0 + (v[1] & 0x3F);
        if (lum1 > 0xFF) {
            lum1 = 0xFF;
        }
        e0[0] = lum0; e0[1] = lum0; e0[2] = lum0; e0[3] = 0xFF;
        e1[0] = lum1; e1[1] = lum1; e1[2] = lum1; e1[3] = 0xFF;
        return true;
    }
    if (cem == 4u) {
        e0[0] = v[0]; e0[1] = v[0]; e0[2] = v[0]; e0[3] = v[2];
        e1[0] = v[1]; e1[1] = v[1]; e1[2] = v[1]; e1[3] = v[3];
        return true;
    }
    if (cem == 5u) {
        appgl_astc_bit_transfer_signed(&v[1], &v[0]);
        appgl_astc_bit_transfer_signed(&v[3], &v[2]);
        e0[0] = v[0]; e0[1] = v[0]; e0[2] = v[0]; e0[3] = v[2];
        e1[0] = v[0] + v[1]; e1[1] = v[0] + v[1]; e1[2] = v[0] + v[1]; e1[3] = v[2] + v[3];
        for (int i = 0; i < 4; ++i) {
            e0[i] = appgl_astc_clamp255(e0[i]);
            e1[i] = appgl_astc_clamp255(e1[i]);
        }
        return true;
    }
    if (cem == 6u || cem == 10u) {
        e0[0] = (v[0] * v[3]) >> 8; e0[1] = (v[1] * v[3]) >> 8; e0[2] = (v[2] * v[3]) >> 8;
        e1[0] = v[0]; e1[1] = v[1]; e1[2] = v[2];
        e0[3] = cem == 10u ? v[4] : 0xFF;
        e1[3] = cem == 10u ? v[5] : 0xFF;
        return true;
    }
    if (cem == 8u || cem == 12u) {
        const int a0 = cem == 12u ? v[6] : 0xFF;
        const int a1 = cem == 12u ? v[7] : 0xFF;
        if (v[1] + v[3] + v[5] >= v[0] + v[2] + v[4]) {
            e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = a0;
            e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = a1;
        } else {
            // blue_contract(v1, v3, v5, a1) and blue_contract(v0, v2, v4, a0)
            e0[0] = (v[1] + v[5]) >> 1; e0[1] = (v[3] + v[5]) >> 1; e0[2] = v[5]; e0[3] = a1;
            e1[0] = (v[0] + v[4]) >> 1; e1[1] = (v[2] + v[4]) >> 1; e1[2] = v[4]; e1[3] = a0;
        }
        return true;
    }
    if (cem == 9u || cem == 13u) {
        appgl_astc_bit_transfer_signed(&v[1], &v[0]);
        appgl_astc_bit_transfer_signed(&v[3], &v[2]);
        appgl_astc_bit_transfer_signed(&v[5], &v[4]);
        int a0 = 0xFF;
        int a1 = 0xFF;
        if (cem == 13u) {
            appgl_astc_bit_transfer_signed(&v[7], &v[6]);
            a0 = v[6];
            a1 = v[6] + v[7];
        }
        if (v[1] + v[3] + v[5] >= 0) {
            e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = a0;
            e1[0] = v[0] + v[1]; e1[1] = v[2] + v[3]; e1[2] = v[4] + v[5]; e1[3] = a1;
        } else {
            // blue_contract(v0+v1, v2+v3, v4+v5, a1) and blue_contract(v0, v2, v4, a0)
            const int r = v[0] + v[1];
            const int g = v[2] + v[3];
            const int b = v[4] + v[5];
            e0[0] = (r + b) >> 1; e0[1] = (g + b) >> 1; e0[2] = b; e0[3] = a1;
            e1[0] = (v[0] + v[4]) >> 1; e1[1] = (v[2] + v[4]) >> 1; e1[2] = v[4]; e1[3] = a0;
        }
        for (int i = 0; i < 4; ++i) {
            e0[i] = appgl_astc_clamp255(e0[i]);
            e1[i] = appgl_astc_clamp255(e1[i]);
        }
        return true;
    }
    return false;
}

// UNORM16 to FP16 (C.2.19): 65535 is 1.0; otherwise c / 65536 rounded
// toward zero.
static uint appgl_astc_unorm16_to_fp16(uint c) {
    if (c == 65535u) {
        return 0x3C00u;
    }
    if (c == 0u) {
        return 0u;
    }
    const uint msb = 31u - clz(c);
    if (msb < 2u) {
        return c << 8;
    }
    const uint mant = msb >= 10u ? ((c >> (msb - 10u)) & 0x3FFu) : ((c << (10u - msb)) & 0x3FFu);
    return ((msb - 1u) << 10) | mant;
}

// One plane's weight at texel (s, t, r) by the 3D simplex infill (C.2.18).
static uint appgl_astc_weight(thread const uint* rw, int length, uint range, bool dual, uint plane,
                              uint gw, uint gh, uint gd, uint bw, uint bh, uint bd,
                              uint s, uint t, uint r) {
    const uint ds = (1024u + bw / 2u) / (bw - 1u);
    const uint dt = (1024u + bh / 2u) / (bh - 1u);
    const uint dr = (1024u + bd / 2u) / (bd - 1u);
    const uint gs = (ds * s * (gw - 1u) + 32u) >> 6;
    const uint gt = (dt * t * (gh - 1u) + 32u) >> 6;
    const uint gr = (dr * r * (gd - 1u) + 32u) >> 6;
    const uint js = gs >> 4;
    const uint fs = gs & 0xFu;
    const uint jt = gt >> 4;
    const uint ft = gt & 0xFu;
    const uint jr = gr >> 4;
    const uint fr = gr & 0xFu;
    const uint plane_size = gw * gh;
    uint s1;
    uint s2;
    uint w0;
    uint w1;
    uint w2;
    uint w3;
    const bool st = fs > ft;
    const bool tr = ft > fr;
    const bool sr = fs > fr;
    if (st && tr && sr) {
        s1 = 1u; s2 = gw; w0 = 16u - fs; w1 = fs - ft; w2 = ft - fr; w3 = fr;
    } else if (!st && tr && sr) {
        s1 = gw; s2 = 1u; w0 = 16u - ft; w1 = ft - fs; w2 = fs - fr; w3 = fr;
    } else if (st && !tr && sr) {
        s1 = 1u; s2 = plane_size; w0 = 16u - fs; w1 = fs - fr; w2 = fr - ft; w3 = ft;
    } else if (st && !tr && !sr) {
        s1 = plane_size; s2 = 1u; w0 = 16u - fr; w1 = fr - fs; w2 = fs - ft; w3 = ft;
    } else if (!st && tr && !sr) {
        s1 = gw; s2 = plane_size; w0 = 16u - ft; w1 = ft - fr; w2 = fr - fs; w3 = fs;
    } else {
        s1 = plane_size; s2 = gw; w0 = 16u - fr; w1 = fr - ft; w2 = ft - fs; w3 = fs;
    }
    const uint v0 = js + jt * gw + jr * plane_size;
    uint index[4];
    uint weight[4];
    index[0] = v0;
    index[1] = v0 + s1;
    index[2] = v0 + s1 + s2;
    index[3] = v0 + plane_size + gw + 1u;
    weight[0] = w0;
    weight[1] = w1;
    weight[2] = w2;
    weight[3] = w3;
    const uint total = gw * gh * gd;
    uint sum = 0u;
    for (uint k = 0u; k < 4u; ++k) {
        // a corner of weight zero is not read: past the grid's last row,
        // column or layer it lies outside the stored weights
        if (weight[k] == 0u || index[k] >= total) {
            continue;
        }
        const uint i = dual ? (2u * index[k] + plane) : index[k];
        sum += appgl_astc_unquant_weight(range, appgl_astc_ise_value(rw, 0, length, range, i)) * weight[k];
    }
    return (sum + 8u) >> 4;
}

// Decode texel (s, t, r) of a bw x bh x bd block held in w[0..3]. out[c] is
// the FP16 bit pattern of component c, or with srgb its 8-bit value.
static void appgl_astc_decode_texel(thread const uint* w, uint bw, uint bh, uint bd,
                                    uint s, uint t, uint r, bool srgb, thread uint* out) {
    if (srgb) {
        out[0] = 0xFFu; out[1] = 0u; out[2] = 0xFFu; out[3] = 0xFFu;
    } else {
        out[0] = 0x3C00u; out[1] = 0u; out[2] = 0x3C00u; out[3] = 0x3C00u;
    }
    const uint mode = appgl_astc_read(w, 0, 11, 128);

    // Void extent (C.2.23, the 3D layout).
    if ((mode & 0x1FFu) == 0x1FCu) {
        if (((mode >> 9) & 1u) != 0u) {
            return;  // HDR void extent: the error colour in the LDR profile
        }
        const uint smin = appgl_astc_read(w, 10, 9, 128);
        const uint smax = appgl_astc_read(w, 19, 9, 128);
        const uint tmin = appgl_astc_read(w, 28, 9, 128);
        const uint tmax = appgl_astc_read(w, 37, 9, 128);
        const uint rmin = appgl_astc_read(w, 46, 9, 128);
        const uint rmax = appgl_astc_read(w, 55, 9, 128);
        const bool all_ones = smin == 0x1FFu && smax == 0x1FFu && tmin == 0x1FFu &&
                              tmax == 0x1FFu && rmin == 0x1FFu && rmax == 0x1FFu;
        if (!all_ones && (smin >= smax || tmin >= tmax || rmin >= rmax)) {
            return;
        }
        for (int c = 0; c < 4; ++c) {
            const uint value = appgl_astc_read(w, 64 + 16 * c, 16, 128);
            out[c] = srgb ? (value >> 8) : appgl_astc_unorm16_to_fp16(value);
        }
        return;
    }
    if ((mode & 0xFu) == 0u) {
        return;  // reserved
    }

    // Block mode (C.2.10, table C.2.9).
    uint range_r;
    uint high = 0u;
    uint dual = 0u;
    uint gw;
    uint gh;
    uint gd;
    if ((mode & 3u) != 0u) {
        range_r = ((mode >> 4) & 1u) | ((mode & 1u) << 1) | (((mode >> 1) & 1u) << 2);
        high = (mode >> 9) & 1u;
        dual = (mode >> 10) & 1u;
        gw = ((mode >> 5) & 3u) + 2u;
        gh = ((mode >> 7) & 3u) + 2u;
        gd = ((mode >> 2) & 3u) + 2u;
    } else {
        range_r = ((mode >> 4) & 1u) | (((mode >> 2) & 1u) << 1) | (((mode >> 3) & 1u) << 2);
        const uint fa = (mode >> 5) & 3u;
        const uint fb = (mode >> 9) & 3u;
        const uint sel = (mode >> 7) & 3u;
        if (sel == 0u) {
            gw = 6u; gh = fb + 2u; gd = fa + 2u;
        } else if (sel == 1u) {
            gw = fa + 2u; gh = 6u; gd = fb + 2u;
        } else if (sel == 2u) {
            gw = fa + 2u; gh = fb + 2u; gd = 6u;
        } else {
            high = (mode >> 9) & 1u;
            dual = (mode >> 10) & 1u;
            if (fa == 0u) {
                gw = 6u; gh = 2u; gd = 2u;
            } else if (fa == 1u) {
                gw = 2u; gh = 6u; gd = 2u;
            } else if (fa == 2u) {
                gw = 2u; gh = 2u; gd = 6u;
            } else {
                return;  // reserved
            }
        }
    }
    if (range_r < 2u || gw > bw || gh > bh || gd > bd) {
        return;
    }
    const uint wrange = (range_r - 2u) + (high != 0u ? 6u : 0u);
    const uint grid = gw * gh * gd;
    const uint total_weights = grid * (dual != 0u ? 2u : 1u);
    if (total_weights > 64u) {
        return;
    }
    const uint weight_bits = appgl_astc_ise_bits(wrange, total_weights);
    if (weight_bits < 24u || weight_bits > 96u) {
        return;
    }
    const uint partitions = appgl_astc_read(w, 11, 2, 128) + 1u;
    if (dual != 0u && partitions == 4u) {
        return;
    }

    // Colour endpoint modes (C.2.11) and the data sizes (C.2.22).
    uint cem[4];
    uint seed = 0u;
    uint config_bits;
    uint extra = 0u;
    int color_start;
    if (partitions == 1u) {
        cem[0] = appgl_astc_read(w, 13, 4, 128);
        config_bits = 17u;
        color_start = 17;
    } else {
        seed = appgl_astc_read(w, 13, 10, 128);
        uint enc = appgl_astc_read(w, 23, 6, 128);
        color_start = 29;
        if ((enc & 3u) == 0u) {
            for (uint p = 0u; p < partitions; ++p) {
                cem[p] = (enc >> 2) & 0xFu;
            }
            config_bits = 29u;
        } else {
            extra = partitions == 2u ? 2u : (partitions == 3u ? 5u : 8u);
            config_bits = 25u + 3u * partitions;
            enc |= appgl_astc_read(w, 128 - int(weight_bits) - int(extra), int(extra), 128) << 6;
            const uint base = (enc & 3u) - 1u;
            uint e = enc >> 2;
            uint cls[4];
            for (uint p = 0u; p < partitions; ++p) {
                cls[p] = e & 1u;
                e >>= 1;
            }
            for (uint p = 0u; p < partitions; ++p) {
                cem[p] = ((base + cls[p]) << 2) | (e & 3u);
                e >>= 2;
            }
        }
    }
    uint ccs = 0u;
    if (dual != 0u) {
        config_bits += 2u;
        ccs = appgl_astc_read(w, 128 - int(weight_bits) - int(extra) - 2, 2, 128);
    }
    uint ncolor = 0u;
    for (uint p = 0u; p < partitions; ++p) {
        ncolor += 2u * ((cem[p] >> 2) + 1u);
    }
    if (ncolor > 18u) {
        return;
    }
    // signed: the configuration and the weights can leave fewer than no
    // bits, an illegal encoding (C.2.24)
    const int remaining = 128 - int(config_bits) - int(weight_bits);
    uint crange = 0u;
    bool found = false;
    for (int range = 20; range >= 4 && !found; --range) {
        if (int(appgl_astc_ise_bits(uint(range), ncolor)) <= remaining) {
            crange = uint(range);
            found = true;
        }
    }
    if (!found) {
        return;
    }

    // The texel's partition and its endpoints.
    const uint part = partitions > 1u
        ? appgl_astc_partition(seed, s, t, r, partitions, bw * bh * bd < 31u)
        : 0u;
    uint first = 0u;
    for (uint p = 0u; p < part; ++p) {
        first += 2u * ((cem[p] >> 2) + 1u);
    }
    const uint nvals = 2u * ((cem[part] >> 2) + 1u);
    const int color_length = int(appgl_astc_ise_bits(crange, ncolor));
    int v[8];
    for (uint i = 0u; i < 8u; ++i) {
        v[i] = 0;
        if (i < nvals) {
            v[i] = int(appgl_astc_unquant_color(crange, appgl_astc_ise_value(w, color_start, color_length, crange, first + i)));
        }
    }
    int e0[4];
    int e1[4];
    if (!appgl_astc_ldr_endpoints(cem[part], v, e0, e1)) {
        return;  // an HDR endpoint mode: the error colour in the LDR profile
    }

    // The weights (C.2.16 to C.2.18): the stream runs down from bit 127.
    uint rw[4];
    rw[0] = reverse_bits(w[3]);
    rw[1] = reverse_bits(w[2]);
    rw[2] = reverse_bits(w[1]);
    rw[3] = reverse_bits(w[0]);
    const uint i0 = appgl_astc_weight(rw, int(weight_bits), wrange, dual != 0u, 0u, gw, gh, gd, bw, bh, bd, s, t, r);
    const uint i1 = dual != 0u
        ? appgl_astc_weight(rw, int(weight_bits), wrange, true, 1u, gw, gh, gd, bw, bh, bd, s, t, r)
        : i0;

    // Weight application (C.2.19, C.2.20).
    for (uint c = 0u; c < 4u; ++c) {
        const uint i = (dual != 0u && c == ccs) ? i1 : i0;
        uint c0 = uint(e0[c]);
        uint c1 = uint(e1[c]);
        if (srgb && c < 3u) {
            c0 = (c0 << 8) | 0x80u;
            c1 = (c1 << 8) | 0x80u;
        } else {
            c0 = (c0 << 8) | c0;
            c1 = (c1 << 8) | c1;
        }
        const uint value = (c0 * (64u - i) + c1 * i + 32u) / 64u;
        out[c] = srgb ? (value >> 8) : appgl_astc_unorm16_to_fp16(value);
    }
}
// APPGL-ASTC-CORE-END

struct AppGLAstcVolumeParams {
    uint blockWidth;
    uint blockHeight;
    uint blockDepth;
    uint blocksPerRow;
    uint blocksPerImage;
    uint width;
    uint height;
    uint depth;
    uint srgb;
};

// One thread a texel of the region: the region's texels are written in
// order (x, then y, then z), 8 bytes a texel (four FP16) or with srgb 4
// bytes (four 8-bit values).
kernel void appgl_astc_volume_decode(device const uint* blocks [[buffer(0)]],
                                     device uint* texels [[buffer(1)]],
                                     constant AppGLAstcVolumeParams& p [[buffer(2)]],
                                     uint3 gid [[thread_position_in_grid]]) {
    if (gid.x >= p.width || gid.y >= p.height || gid.z >= p.depth) {
        return;
    }
    const uint bx = gid.x / p.blockWidth;
    const uint by = gid.y / p.blockHeight;
    const uint bz = gid.z / p.blockDepth;
    const uint b = bz * p.blocksPerImage + by * p.blocksPerRow + bx;
    uint w[4];
    w[0] = blocks[4u * b];
    w[1] = blocks[4u * b + 1u];
    w[2] = blocks[4u * b + 2u];
    w[3] = blocks[4u * b + 3u];
    uint c[4];
    appgl_astc_decode_texel(w, p.blockWidth, p.blockHeight, p.blockDepth,
                            gid.x - bx * p.blockWidth, gid.y - by * p.blockHeight,
                            gid.z - bz * p.blockDepth, p.srgb != 0u, c);
    const uint texel = (gid.z * p.height + gid.y) * p.width + gid.x;
    if (p.srgb != 0u) {
        texels[texel] = c[0] | (c[1] << 8) | (c[2] << 16) | (c[3] << 24);
    } else {
        texels[2u * texel] = c[0] | (c[1] << 16);
        texels[2u * texel + 1u] = c[2] | (c[3] << 16);
    }
}
)MSL";
}

}  // namespace appgl
