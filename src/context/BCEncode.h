#pragma once

// CPU encoders for the BC4, BC5, BC6H and BC7 block formats: RGTC
// (ARB_texture_compression_rgtc), LATC (EXT_texture_compression_latc), the
// LUMINANCE_ALPHA 3DC format (ATI_texture_compression_3dc) and BPTC
// (ARB_texture_compression_bptc).
//
// glTexImage* with one of these internal formats leaves the choice of the
// compressed encoding to the implementation (GL 4.6 section 8.5), and
// glGetCompressedTexImage returns the image in that encoding (section
// 8.11.4). As for the S3TC formats (S3TCEncode.h), the level keeps sampling
// the uncompressed image it was specified with (in 8-bit RGBA, or in the
// signed or floating-point storage described below); these encoders produce
// the blocks that query returns, from that same image.
//
// Block layouts, from the extension specifications:
//   * BC4 (RGTC1, LATC1): two 8-bit endpoints red0 and red1, then sixteen
//     3-bit codes in x-major order. red0 > red1 selects the eight-value
//     palette (codes 2..7 interpolate in sevenths); otherwise the six-value
//     palette with the MIN and MAX codes. Signed endpoints are two's
//     complement bytes read as x / 127 (-128 reads -1.0). Measured on two
//     Apple GPU generations: the device interpolates the eight-value
//     palette with the 6-bit weights 9, 18, 27, 37, 46 and 55 of 64 in
//     place of exact sevenths, so an interior entry can read up to one
//     8-bit code away from the extension's value; a block whose endpoints
//     are equal decodes exactly, and the nearest-entry choice below uses
//     the extension's palette, which is within that tolerance.
//   * BC5 (RGTC2, LATC2, 3DC): two BC4 blocks, the first for red (LATC2 and
//     3DC: luminance), the second for green (LATC2 and 3DC: alpha).
//   * BC7 (BPTC unorm): mode 5 here - one subset, two rotation bits, 7-bit
//     color and 8-bit alpha endpoints, 2-bit color and 2-bit alpha indices.
//     Endpoints are the high bits of a byte with their top bits replicated
//     below; texel 0 is the anchor and stores each index with one bit less.
//   * BC6H (BPTC float): mode 3 here - one subset, untransformed 10-bit
//     endpoints (sign-extended for the signed format), 4-bit indices with
//     the anchor's top bit dropped.
// BPTC interpolates two endpoints e0 and e1 with a 6-bit weight w from the
// tables {0, 21, 43, 64} (2-bit indices) and {0, 4, 9, ..., 60, 64} (4-bit
// indices); this encoder assumes the result ((64 - w) * e0 + w * e1 + 32)
// / 64, rounded down, a rounding the BPTC text does not spell out. The float
// formats interpolate unquantized endpoints and scale the result by 31/64
// (unsigned) or 31/32 (signed, on the magnitude) into a half float.
//
// A block whose sixteen texels are one value - which is what a test image
// expanded to 4x4 blocks is made of: BC4 stores it as both endpoints,
// which the RGTC decode returns as they are; BC7 and BC6H store, per
// channel, two endpoints whose weight-21 interpolation (index 1 of the
// 2-bit table, index 5 of the 4-bit table) is that value under the
// rounding above (BC6H: when such a pair is in range; otherwise the block
// takes the general path). Any other block takes the bounding box of its
// texels as the endpoints, oriented along the channel with the widest
// range, and gives each texel the nearest palette entry.
//
// A level of a signed RGTC or LATC format or of a BPTC float format keeps its
// image in signed or floating-point storage, 8-bit signed codes or half
// floats, and its blocks are encoded from that stored image
// (encodeStoredImage): a code is a signed BC4 endpoint as it is, except -128,
// which decodes as -127 does and is written as -127, so that no block holds
// the endpoint pair -127, -128 whose order the RGTC text leaves undefined;
// a half float is the value BC6H mode 3 encodes. Where that storage is not
// built (a pixel type the native upload does not convert), the signed formats
// are encoded from the RGBA8 image, whose values are never negative: a
// component c becomes the signed value (127 * c + 127) / 255, rounded down.

#include "../../include/AppGL/glcorearb.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

// The LATC and 3DC tokens are compatibility-profile names that the core
// header does not carry.
#ifndef GL_COMPRESSED_LUMINANCE_LATC1_EXT
#define GL_COMPRESSED_LUMINANCE_LATC1_EXT 0x8C70
#endif
#ifndef GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT
#define GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT 0x8C71
#endif
#ifndef GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT
#define GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT 0x8C72
#endif
#ifndef GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT
#define GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT 0x8C73
#endif
#ifndef GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI
#define GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI 0x8837
#endif

namespace appgl {
namespace bcn {

enum class BlockLayout {
    None,
    OneChannel,   // BC4
    TwoChannel,   // BC5
    BptcUnorm,    // BC7
    BptcFloat,    // BC6H
};

struct EncodableFormat {
    BlockLayout layout = BlockLayout::None;
    bool isSigned = false;
    std::size_t blockBytes = 0;
    // The RGBA8 lanes the one- and two-channel blocks are taken from.
    unsigned firstLane = 0;
    unsigned secondLane = 0;
};

inline EncodableFormat encodableFormat(GLenum internalFormat) {
    switch (internalFormat) {
        case GL_COMPRESSED_RED_RGTC1:
            return {BlockLayout::OneChannel, false, 8u, 0u, 0u};
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
            return {BlockLayout::OneChannel, true, 8u, 0u, 0u};
        case GL_COMPRESSED_RG_RGTC2:
            return {BlockLayout::TwoChannel, false, 16u, 0u, 1u};
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
            return {BlockLayout::TwoChannel, true, 16u, 0u, 1u};
        // The RGBA8 image of a luminance texture holds (L, L, L, A).
        case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
            return {BlockLayout::OneChannel, false, 8u, 0u, 0u};
        case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
            return {BlockLayout::OneChannel, true, 8u, 0u, 0u};
        case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
            return {BlockLayout::TwoChannel, false, 16u, 0u, 3u};
        case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
            return {BlockLayout::TwoChannel, true, 16u, 0u, 3u};
        case GL_COMPRESSED_RGBA_BPTC_UNORM:
        case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM:
            return {BlockLayout::BptcUnorm, false, 16u, 0u, 0u};
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT:
            return {BlockLayout::BptcFloat, false, 16u, 0u, 0u};
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
            return {BlockLayout::BptcFloat, true, 16u, 0u, 0u};
        default:
            return {};
    }
}

inline bool isEncodableFormat(GLenum internalFormat) {
    return encodableFormat(internalFormat).layout != BlockLayout::None;
}

namespace detail {

// Writes fields least significant bit first, as the BPTC blocks are read.
struct BlockBitWriter {
    std::uint8_t* out;
    unsigned position = 0;

    explicit BlockBitWriter(std::uint8_t* destination, std::size_t bytes)
        : out(destination) {
        std::memset(out, 0, bytes);
    }

    void put(std::uint32_t value, unsigned bits) {
        for (unsigned i = 0; i < bits; ++i, ++position) {
            if ((value >> i) & 1u) {
                out[position >> 3] =
                    static_cast<std::uint8_t>(out[position >> 3] | (1u << (position & 7u)));
            }
        }
    }
};

inline int interpolate(int e0, int e1, int weight) {
    return ((64 - weight) * e0 + weight * e1 + 32) >> 6;
}

inline constexpr int kWeights2[4] = {0, 21, 43, 64};
inline constexpr int kWeights4[16] = {0, 4, 9, 13, 17, 21, 26, 30,
                                      34, 38, 43, 47, 51, 55, 60, 64};

inline int signedFromUnitByte(int c) {
    return (127 * c + 127) / 255;
}

// Endpoints from a bounding box lie on one of its diagonals: the channel with
// the widest range (the first on a tie) is the reference, and every channel
// that falls while the reference rises has its box corners swapped.
inline void orientBox(const int values[16][3], int lo[3], int hi[3]) {
    int reference = 0;
    for (int c = 1; c < 3; ++c) {
        if (hi[c] - lo[c] > hi[reference] - lo[reference]) {
            reference = c;
        }
    }
    long long sums[3] = {0, 0, 0};
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 3; ++c) {
            sums[c] += values[i][c];
        }
    }
    for (int c = 0; c < 3; ++c) {
        if (c == reference) {
            continue;
        }
        long long covariance = 0;
        for (int i = 0; i < 16; ++i) {
            covariance += (16LL * values[i][c] - sums[c]) *
                          (16LL * values[i][reference] - sums[reference]);
        }
        if (covariance < 0) {
            std::swap(lo[c], hi[c]);
        }
    }
}

// ---------------------------------------------------------------- BC4 / BC5

// One BC4 block from sixteen values (texel (x, y) at 4 * y + x): 0..255, or
// -127..127 for a signed block.
inline void encodeChannelBlock(const int values[16], bool isSigned,
                               std::uint8_t out[8]) {
    int lo = values[0];
    int hi = values[0];
    for (int i = 1; i < 16; ++i) {
        lo = std::min(lo, values[i]);
        hi = std::max(hi, values[i]);
    }
    std::memset(out, 0, 8);
    out[0] = static_cast<std::uint8_t>(hi & 0xFF);
    out[1] = static_cast<std::uint8_t>(lo & 0xFF);
    if (lo == hi) {
        return;  // every code 0: red0
    }
    // red0 = hi > red1 = lo: the eight-value palette. In sevenths: code 0 is
    // red0, code 1 red1, code k + 1 is ((7 - k) red0 + k red1) for k = 1..6.
    int palette[8];
    palette[0] = hi * 7;
    palette[1] = lo * 7;
    for (int k = 1; k <= 6; ++k) {
        palette[k + 1] = (7 - k) * hi + k * lo;
    }
    std::uint64_t codes = 0;
    for (int i = 0; i < 16; ++i) {
        int best = 0;
        int bestError = std::abs(palette[0] - values[i] * 7);
        for (int code = 1; code < 8; ++code) {
            const int error = std::abs(palette[code] - values[i] * 7);
            if (error < bestError) {
                best = code;
                bestError = error;
            }
        }
        codes |= static_cast<std::uint64_t>(best) << (3 * i);
    }
    for (int b = 0; b < 6; ++b) {
        out[2 + b] = static_cast<std::uint8_t>(codes >> (8 * b));
    }
}

// ---------------------------------------------------------------- BC7 mode 5

inline int expand7(int x) {
    return (x << 1) | (x >> 6);
}

struct FlatEndpointTable {
    std::uint8_t first[256];
    std::uint8_t second[256];
};

// For every byte value, the two 7-bit endpoints closest to each other (then
// the lowest first endpoint) whose weight-21 interpolation is that value.
// Every byte value has such a pair.
inline const FlatEndpointTable& flatEndpointTable() {
    static const FlatEndpointTable table = [] {
        FlatEndpointTable t{};
        int bestKey[256];
        for (int& key : bestKey) {
            key = 1 << 30;
        }
        for (int x0 = 0; x0 < 128; ++x0) {
            for (int x1 = 0; x1 < 128; ++x1) {
                const int value = interpolate(expand7(x0), expand7(x1), 21);
                const int key = std::abs(x0 - x1) * 16384 + x0 * 128 + x1;
                if (key < bestKey[value]) {
                    bestKey[value] = key;
                    t.first[value] = static_cast<std::uint8_t>(x0);
                    t.second[value] = static_cast<std::uint8_t>(x1);
                }
            }
        }
        return t;
    }();
    return table;
}

inline int nearestEndpoint7(int value) {
    int best = 0;
    int bestError = std::abs(expand7(0) - value);
    for (int x = 1; x < 128; ++x) {
        const int error = std::abs(expand7(x) - value);
        if (error < bestError) {
            best = x;
            bestError = error;
        }
    }
    return best;
}

inline void encodeUnormBlock(const std::uint8_t texels[16][4],
                             std::uint8_t out[16]) {
    bool flat = true;
    for (int i = 1; i < 16 && flat; ++i) {
        flat = std::memcmp(texels[i], texels[0], 4) == 0;
    }
    int color[3][2];
    int alpha[2];
    int colorIndex[16];
    int alphaIndex[16];
    if (flat) {
        const FlatEndpointTable& table = flatEndpointTable();
        for (int c = 0; c < 3; ++c) {
            color[c][0] = table.first[texels[0][c]];
            color[c][1] = table.second[texels[0][c]];
        }
        alpha[0] = alpha[1] = texels[0][3];
        for (int i = 0; i < 16; ++i) {
            colorIndex[i] = 1;
            alphaIndex[i] = 0;
        }
    } else {
        int values[16][3];
        int lo[3];
        int hi[3];
        int alphaLo = texels[0][3];
        int alphaHi = texels[0][3];
        for (int c = 0; c < 3; ++c) {
            lo[c] = hi[c] = texels[0][c];
        }
        for (int i = 0; i < 16; ++i) {
            for (int c = 0; c < 3; ++c) {
                values[i][c] = texels[i][c];
                lo[c] = std::min(lo[c], values[i][c]);
                hi[c] = std::max(hi[c], values[i][c]);
            }
            alphaLo = std::min(alphaLo, static_cast<int>(texels[i][3]));
            alphaHi = std::max(alphaHi, static_cast<int>(texels[i][3]));
        }
        orientBox(values, lo, hi);
        for (int c = 0; c < 3; ++c) {
            color[c][0] = nearestEndpoint7(lo[c]);
            color[c][1] = nearestEndpoint7(hi[c]);
        }
        alpha[0] = alphaLo;
        alpha[1] = alphaHi;
        int palette[4][3];
        int alphaPalette[4];
        for (int k = 0; k < 4; ++k) {
            for (int c = 0; c < 3; ++c) {
                palette[k][c] = interpolate(expand7(color[c][0]),
                                            expand7(color[c][1]), kWeights2[k]);
            }
            alphaPalette[k] = interpolate(alpha[0], alpha[1], kWeights2[k]);
        }
        for (int i = 0; i < 16; ++i) {
            int best = 0;
            int bestError = -1;
            for (int k = 0; k < 4; ++k) {
                int error = 0;
                for (int c = 0; c < 3; ++c) {
                    const int d = palette[k][c] - values[i][c];
                    error += d * d;
                }
                if (bestError < 0 || error < bestError) {
                    best = k;
                    bestError = error;
                }
            }
            colorIndex[i] = best;
            int bestAlpha = 0;
            int bestAlphaError = std::abs(alphaPalette[0] - texels[i][3]);
            for (int k = 1; k < 4; ++k) {
                const int error = std::abs(alphaPalette[k] - texels[i][3]);
                if (error < bestAlphaError) {
                    bestAlpha = k;
                    bestAlphaError = error;
                }
            }
            alphaIndex[i] = bestAlpha;
        }
        // The anchor (texel 0) keeps one bit of each index: an index of 2 or
        // 3 there swaps the endpoints and mirrors every index of that set.
        if (colorIndex[0] >= 2) {
            for (int c = 0; c < 3; ++c) {
                std::swap(color[c][0], color[c][1]);
            }
            for (int i = 0; i < 16; ++i) {
                colorIndex[i] = 3 - colorIndex[i];
            }
        }
        if (alphaIndex[0] >= 2) {
            std::swap(alpha[0], alpha[1]);
            for (int i = 0; i < 16; ++i) {
                alphaIndex[i] = 3 - alphaIndex[i];
            }
        }
    }
    BlockBitWriter writer(out, 16);
    writer.put(1u << 5, 6);  // mode 5: five zero bits, then a one
    writer.put(0u, 2);       // rotation: none
    for (int c = 0; c < 3; ++c) {
        for (int e = 0; e < 2; ++e) {
            writer.put(static_cast<std::uint32_t>(color[c][e]), 7);
        }
    }
    for (int e = 0; e < 2; ++e) {
        writer.put(static_cast<std::uint32_t>(alpha[e]), 8);
    }
    for (int i = 0; i < 16; ++i) {
        writer.put(static_cast<std::uint32_t>(colorIndex[i]), i == 0 ? 1u : 2u);
    }
    for (int i = 0; i < 16; ++i) {
        writer.put(static_cast<std::uint32_t>(alphaIndex[i]), i == 0 ? 1u : 2u);
    }
}

// ---------------------------------------------------------------- BC6H mode 3

// The half-float bit pattern nearest to a finite value of magnitude below
// 65520 (ties to even).
inline std::uint16_t halfBitsFromDouble(double value) {
    std::uint16_t sign = 0;
    if (value < 0.0) {
        sign = 0x8000u;
        value = -value;
    }
    if (value == 0.0) {
        return sign;
    }
    int exponent = 0;
    const double fraction = std::frexp(value, &exponent);  // value = fraction * 2^exponent
    const int biased = exponent - 1 + 15;
    if (biased >= 1) {
        double mantissa = std::nearbyint((2.0 * fraction - 1.0) * 1024.0);
        int field = biased;
        if (mantissa >= 1024.0) {
            mantissa = 0.0;
            ++field;
        }
        if (field >= 31) {
            return static_cast<std::uint16_t>(sign | 0x7C00u);
        }
        return static_cast<std::uint16_t>(
            sign | (field << 10) | static_cast<int>(mantissa));
    }
    // Subnormal: units of 2^-24.
    const double units = std::nearbyint(std::ldexp(value, 24));
    return static_cast<std::uint16_t>(sign | static_cast<int>(units));
}

inline int unquantizeFloatEndpoint(int x, bool isSigned) {
    // Ten endpoint bits (mode 3), as the specification unquantizes them.
    if (!isSigned) {
        if (x == 0) return 0;
        if (x == (1 << 10) - 1) return 0xFFFF;
        return ((x << 15) + 0x4000) >> 9;
    }
    const bool negative = x < 0;
    const int magnitude = negative ? -x : x;
    int unq = 0;
    if (magnitude == 0) {
        unq = 0;
    } else if (magnitude >= (1 << 9) - 1) {
        unq = 0x7FFF;
    } else {
        unq = ((magnitude << 15) + 0x4000) >> 9;
    }
    return negative ? -unq : unq;
}

// The interpolation-domain value whose final scaling is nearest to the half
// pattern h: unsigned, h = U * 31 / 64 rounded down, so U = ceil(64 h / 31);
// signed, |h| = |S| * 31 / 32 rounded down with the sign or-ed back, so
// |S| = ceil(32 |h| / 31). Infinities and NaNs clamp to the largest finite
// half; the unsigned format clamps negative values to zero.
inline int floatTarget(std::uint16_t h, bool isSigned) {
    if (isSigned) {
        const bool negative = (h & 0x8000u) != 0;
        const int magnitude = std::min<int>(h & 0x7FFF, 0x7BFF);
        const int s = (magnitude * 32 + 30) / 31;
        return negative ? -s : s;
    }
    if (h & 0x8000u) {
        return 0;
    }
    const int magnitude = std::min<int>(h, 0x7BFF);
    return (magnitude * 64 + 30) / 31;
}

inline int nearestFloatEndpoint(int target, bool isSigned) {
    const int limit = isSigned ? 511 : 1023;
    const int lowest = isSigned ? -limit : 0;
    int guess = std::abs(target) / 64;
    if (target < 0) {
        guess = -guess;
    }
    int best = 0;
    long long bestError = -1;
    for (int x = guess - 2; x <= guess + 2; ++x) {
        if (x < lowest || x > limit) {
            continue;
        }
        const long long error =
            std::llabs(static_cast<long long>(unquantizeFloatEndpoint(x, isSigned)) - target);
        if (bestError < 0 || error < bestError) {
            best = x;
            bestError = error;
        }
    }
    return best;
}

// Endpoints (x0, x1) of one channel of a flat block read at weight 21 (index
// 5): with unq(x) = 64 x + 32 the weight-21 interpolation is
// 43 x0 + 21 x1 + 32 = 64 x0 + 21 d + 32 with d = x1 - x0, so for every
// interpolated value S that scales to h, d = (S - 32) * 61 mod 64 (61 is the
// inverse of 21 modulo 64) taken in [-31, 32] and x0 = (S - 32 - 21 d) / 64.
// The pair closest together wins. False when no pair is in range.
inline bool flatFloatEndpoints(std::uint16_t h, bool isSigned, int& x0, int& x1) {
    const bool negative = isSigned && (h & 0x8000u) != 0;
    const int magnitude = isSigned ? (h & 0x7FFF) : h;
    if (magnitude == 0) {
        x0 = x1 = 0;
        return true;
    }
    const int limit = isSigned ? 510 : 1022;
    const int shift = isSigned ? 5 : 6;
    bool found = false;
    int bestDistance = 0;
    int bestFirst = 0;
    int bestSecond = 0;
    for (int s = ((magnitude << shift) + 30) / 31; ((s * 31) >> shift) == magnitude; ++s) {
        int d = (((s - 32) * 61) % 64 + 64) % 64;
        if (d > 32) {
            d -= 64;
        }
        const int first = (s - 32 - 21 * d) / 64;
        const int second = first + d;
        if (first < 1 || first > limit || second < 1 || second > limit) {
            continue;
        }
        const int distance = std::abs(d);
        if (!found || distance < bestDistance ||
            (distance == bestDistance &&
             (first < bestFirst || (first == bestFirst && second < bestSecond)))) {
            found = true;
            bestDistance = distance;
            bestFirst = first;
            bestSecond = second;
        }
    }
    if (!found) {
        return false;
    }
    x0 = negative ? -bestFirst : bestFirst;
    x1 = negative ? -bestSecond : bestSecond;
    return true;
}

inline void encodeFloatBlock(const std::uint16_t texels[16][3], bool isSigned,
                             std::uint8_t out[16]) {
    bool flat = true;
    for (int i = 1; i < 16 && flat; ++i) {
        flat = std::memcmp(texels[i], texels[0], sizeof(texels[0])) == 0;
    }
    int e0[3];
    int e1[3];
    int index[16];
    bool flatDone = false;
    if (flat) {
        flatDone = true;
        for (int c = 0; c < 3 && flatDone; ++c) {
            flatDone = flatFloatEndpoints(texels[0][c], isSigned, e0[c], e1[c]);
        }
        if (flatDone) {
            for (int i = 0; i < 16; ++i) {
                index[i] = 5;
            }
        }
    }
    if (!flatDone) {
        int values[16][3];
        int lo[3];
        int hi[3];
        for (int i = 0; i < 16; ++i) {
            for (int c = 0; c < 3; ++c) {
                values[i][c] = floatTarget(texels[i][c], isSigned);
            }
        }
        for (int c = 0; c < 3; ++c) {
            lo[c] = hi[c] = values[0][c];
            for (int i = 1; i < 16; ++i) {
                lo[c] = std::min(lo[c], values[i][c]);
                hi[c] = std::max(hi[c], values[i][c]);
            }
        }
        orientBox(values, lo, hi);
        for (int c = 0; c < 3; ++c) {
            e0[c] = nearestFloatEndpoint(lo[c], isSigned);
            e1[c] = nearestFloatEndpoint(hi[c], isSigned);
        }
        int palette[16][3];
        for (int k = 0; k < 16; ++k) {
            for (int c = 0; c < 3; ++c) {
                palette[k][c] = interpolate(unquantizeFloatEndpoint(e0[c], isSigned),
                                            unquantizeFloatEndpoint(e1[c], isSigned),
                                            kWeights4[k]);
            }
        }
        for (int i = 0; i < 16; ++i) {
            int best = 0;
            long long bestError = -1;
            for (int k = 0; k < 16; ++k) {
                long long error = 0;
                for (int c = 0; c < 3; ++c) {
                    const long long d = static_cast<long long>(palette[k][c]) - values[i][c];
                    error += d * d;
                }
                if (bestError < 0 || error < bestError) {
                    best = k;
                    bestError = error;
                }
            }
            index[i] = best;
        }
        // The anchor (texel 0) stores three index bits: an index of 8 or more
        // there swaps the endpoints and mirrors every index.
        if (index[0] >= 8) {
            for (int c = 0; c < 3; ++c) {
                std::swap(e0[c], e1[c]);
            }
            for (int i = 0; i < 16; ++i) {
                index[i] = 15 - index[i];
            }
        }
    }
    BlockBitWriter writer(out, 16);
    writer.put(3u, 5);  // mode 3
    for (int c = 0; c < 3; ++c) {
        writer.put(static_cast<std::uint32_t>(e0[c]) & 0x3FFu, 10);
    }
    for (int c = 0; c < 3; ++c) {
        writer.put(static_cast<std::uint32_t>(e1[c]) & 0x3FFu, 10);
    }
    for (int i = 0; i < 16; ++i) {
        writer.put(static_cast<std::uint32_t>(index[i]), i == 0 ? 3u : 4u);
    }
}

}  // namespace detail

// Compresses a tightly packed RGBA8 image (Impl::buildRGBA8Upload's layout)
// into the blocks of internalFormat. Slices follow each other, each a
// row-major grid of 4x4 blocks; an edge block repeats the last texel of its
// row and column. False for a format these encoders do not handle.
inline bool encodeImage(GLenum internalFormat,
                        const std::uint8_t* rgba8,
                        std::size_t width,
                        std::size_t height,
                        std::size_t depth,
                        std::vector<std::uint8_t>& out) {
    const EncodableFormat format = encodableFormat(internalFormat);
    if (rgba8 == nullptr || format.layout == BlockLayout::None) return false;
    if (width == 0u || height == 0u || depth == 0u) return false;

    const std::size_t blocksX = (width + 3u) / 4u;
    const std::size_t blocksY = (height + 3u) / 4u;
    out.assign(blocksX * blocksY * depth * format.blockBytes, 0u);

    std::uint16_t halfOfByte[256];
    if (format.layout == BlockLayout::BptcFloat) {
        for (int b = 0; b < 256; ++b) {
            halfOfByte[b] = detail::halfBitsFromDouble(b / 255.0);
        }
    }

    for (std::size_t z = 0; z < depth; ++z) {
        const std::uint8_t* slice = rgba8 + z * width * height * 4u;
        std::uint8_t* dstSlice =
            out.data() + z * blocksX * blocksY * format.blockBytes;
        for (std::size_t by = 0; by < blocksY; ++by) {
            for (std::size_t bx = 0; bx < blocksX; ++bx) {
                std::uint8_t texels[16][4];
                for (std::size_t ty = 0; ty < 4u; ++ty) {
                    const std::size_t sy = std::min(by * 4u + ty, height - 1u);
                    for (std::size_t tx = 0; tx < 4u; ++tx) {
                        const std::size_t sx = std::min(bx * 4u + tx, width - 1u);
                        std::memcpy(texels[ty * 4u + tx],
                                    slice + (sy * width + sx) * 4u, 4u);
                    }
                }
                std::uint8_t* dst =
                    dstSlice + (by * blocksX + bx) * format.blockBytes;
                switch (format.layout) {
                    case BlockLayout::OneChannel:
                    case BlockLayout::TwoChannel: {
                        const unsigned lanes[2] = {format.firstLane, format.secondLane};
                        const int blocks =
                            format.layout == BlockLayout::TwoChannel ? 2 : 1;
                        for (int b = 0; b < blocks; ++b) {
                            int values[16];
                            for (int i = 0; i < 16; ++i) {
                                const int c = texels[i][lanes[b]];
                                values[i] = format.isSigned
                                    ? detail::signedFromUnitByte(c)
                                    : c;
                            }
                            detail::encodeChannelBlock(values, format.isSigned,
                                                       dst + 8 * b);
                        }
                        break;
                    }
                    case BlockLayout::BptcUnorm:
                        detail::encodeUnormBlock(texels, dst);
                        break;
                    case BlockLayout::BptcFloat: {
                        std::uint16_t halves[16][3];
                        for (int i = 0; i < 16; ++i) {
                            for (int c = 0; c < 3; ++c) {
                                halves[i][c] = halfOfByte[texels[i][c]];
                            }
                        }
                        detail::encodeFloatBlock(halves, format.isSigned, dst);
                        break;
                    }
                    case BlockLayout::None:
                        return false;
                }
            }
        }
    }
    return true;
}

// The bytes per texel of the stored image a format's blocks are encoded from
// when it is not the RGBA8 image: one or two 8-bit signed codes (red, green)
// for the signed RGTC formats, four in the lanes of the luminance expansion
// (L, L, L, A) for the signed LATC formats, four half floats (red, green,
// blue, alpha) for the BPTC float formats; zero for every other format.
inline std::size_t storedTexelBytes(GLenum internalFormat) {
    switch (internalFormat) {
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
            return 1u;
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
            return 2u;
        case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
            return 4u;
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT:
            return 8u;
        default:
            return 0u;
    }
}

// Compresses a tightly packed stored image (texelBytes bytes per texel, as
// storedTexelBytes gives them, imageBytes in all) into the blocks of
// internalFormat, laid out as encodeImage lays them out. False for a format
// without such storage or an image of another layout.
inline bool encodeStoredImage(GLenum internalFormat,
                              const std::uint8_t* image,
                              std::size_t texelBytes,
                              std::size_t imageBytes,
                              std::size_t width,
                              std::size_t height,
                              std::size_t depth,
                              std::vector<std::uint8_t>& out) {
    const EncodableFormat format = encodableFormat(internalFormat);
    const std::size_t expected = storedTexelBytes(internalFormat);
    if (image == nullptr || expected == 0u || texelBytes != expected) {
        return false;
    }
    if (width == 0u || height == 0u || depth == 0u ||
        imageBytes < width * height * depth * texelBytes) {
        return false;
    }
    const unsigned lanes[2] = {format.firstLane, format.secondLane};
    if (format.layout != BlockLayout::BptcFloat &&
        (lanes[0] >= texelBytes || lanes[1] >= texelBytes)) {
        return false;
    }

    const std::size_t blocksX = (width + 3u) / 4u;
    const std::size_t blocksY = (height + 3u) / 4u;
    std::vector<std::uint8_t> blocks(blocksX * blocksY * depth * format.blockBytes, 0u);
    for (std::size_t z = 0; z < depth; ++z) {
        const std::uint8_t* slice = image + z * width * height * texelBytes;
        std::uint8_t* dstSlice =
            blocks.data() + z * blocksX * blocksY * format.blockBytes;
        for (std::size_t by = 0; by < blocksY; ++by) {
            for (std::size_t bx = 0; bx < blocksX; ++bx) {
                const std::uint8_t* texels[16];
                for (std::size_t ty = 0; ty < 4u; ++ty) {
                    const std::size_t sy = std::min(by * 4u + ty, height - 1u);
                    for (std::size_t tx = 0; tx < 4u; ++tx) {
                        const std::size_t sx = std::min(bx * 4u + tx, width - 1u);
                        texels[ty * 4u + tx] = slice + (sy * width + sx) * texelBytes;
                    }
                }
                std::uint8_t* dst =
                    dstSlice + (by * blocksX + bx) * format.blockBytes;
                if (format.layout == BlockLayout::BptcFloat) {
                    std::uint16_t halves[16][3];
                    for (int i = 0; i < 16; ++i) {
                        std::memcpy(halves[i], texels[i], sizeof(halves[i]));
                    }
                    detail::encodeFloatBlock(halves, format.isSigned, dst);
                    continue;
                }
                const int channelBlocks =
                    format.layout == BlockLayout::TwoChannel ? 2 : 1;
                for (int b = 0; b < channelBlocks; ++b) {
                    int values[16];
                    for (int i = 0; i < 16; ++i) {
                        std::int8_t code = 0;
                        std::memcpy(&code, texels[i] + lanes[b], 1u);
                        values[i] = std::max<int>(code, -127);
                    }
                    detail::encodeChannelBlock(values, true, dst + 8 * b);
                }
            }
        }
    }
    out = std::move(blocks);
    return true;
}

}  // namespace bcn
}  // namespace appgl
