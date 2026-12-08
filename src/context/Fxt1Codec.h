#pragma once

// 3DFX_texture_compression_FXT1: the block formats of the extension's
// appendix and the encoder that compresses an image specified uncompressed
// with an FXT1 internal format.
//
// An FXT1 block holds 8x4 texels in 128 bits, stored least significant byte
// first, in one of four formats: CC_HI (mode bits [127:126] = 00), CC_CHROMA
// ([127:125] = 010), CC_ALPHA ([127:125] = 011) and CC_MIXED ([127] = 1).
// Its 32 texels are two 4x4 sub-blocks: t0 to t15 the left one and t16 to
// t31 the right one, each row by row. An image is ceil(width / 8) by
// ceil(height / 4) blocks, row by row; a layer of an array texture or a
// cube face is one such image.
//
// The texels a texture holds are the blocks' decoded values, which the GPU
// computes (Fxt1Decode.h). decodeTexel below follows the same rules: the
// encoder measures each candidate block by what it decodes to.
//
// The extension leaves the choice of format and colours to the encoder. The
// one here is deterministic and works block by block: for each block it
// builds one candidate in every format that can hold the block's texels and
// keeps the one whose decoded texels are nearest to them (the sum of the
// squared differences of the components, alpha left out for the RGB
// format), so a block that one of the formats holds exactly, a block of up
// to four colours for example, is kept exactly, up to the formats' 5- and
// 6-bit colour components. The blocks of a region depend on that region's
// texels alone, so a sub-image whose edges lie on block edges encodes to the
// blocks the same texels give inside a whole image.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace appgl {
namespace fxt1 {

inline constexpr std::size_t kBlockWidth = 8u;
inline constexpr std::size_t kBlockHeight = 4u;
inline constexpr std::size_t kBlockBytes = 16u;
inline constexpr std::size_t kBlockTexels = 32u;

// The bytes of an image of `width` x `height` texels in each of `layers`
// layers.
inline std::size_t imageBytes(std::size_t width, std::size_t height, std::size_t layers) {
    return ((width + kBlockWidth - 1u) / kBlockWidth) *
           ((height + kBlockHeight - 1u) / kBlockHeight) * layers * kBlockBytes;
}

// The texel index t of the texel at (x, y) of a block, 0 <= x < 8, 0 <= y < 4.
inline unsigned texelIndex(unsigned x, unsigned y) {
    return x < 4u ? y * 4u + x : 16u + y * 4u + (x - 4u);
}

namespace detail {

inline std::uint32_t readBits(const std::uint8_t block[16], unsigned pos, unsigned count) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned bit = pos + i;
        value |= static_cast<std::uint32_t>((block[bit >> 3] >> (bit & 7u)) & 1u) << i;
    }
    return value;
}

inline void writeBits(std::uint8_t block[16], unsigned pos, unsigned count, std::uint32_t value) {
    for (unsigned i = 0; i < count; ++i) {
        const unsigned bit = pos + i;
        const std::uint8_t mask = static_cast<std::uint8_t>(1u << (bit & 7u));
        if (((value >> i) & 1u) != 0u) {
            block[bit >> 3] = static_cast<std::uint8_t>(block[bit >> 3] | mask);
        } else {
            block[bit >> 3] = static_cast<std::uint8_t>(block[bit >> 3] & ~mask);
        }
    }
}

// A 5- or 6-bit component widened to 8 bits by repeating its high bits.
inline int up5(std::uint32_t v) {
    v &= 31u;
    return static_cast<int>((v << 3) | (v >> 2));
}

inline int up6(std::uint32_t v) {
    v &= 63u;
    return static_cast<int>((v << 2) | (v >> 4));
}

// The 5- or 6-bit component whose widened value is nearest to `v`.
inline std::uint32_t nearest5(int v) {
    std::uint32_t best = 0;
    int bestError = 1 << 30;
    const int guess = (std::clamp(v, 0, 255) * 31 + 127) / 255;
    for (int q = std::max(guess - 1, 0); q <= std::min(guess + 1, 31); ++q) {
        const int error = std::abs(up5(static_cast<std::uint32_t>(q)) - v);
        if (error < bestError) {
            bestError = error;
            best = static_cast<std::uint32_t>(q);
        }
    }
    return best;
}

inline std::uint32_t nearest6(int v) {
    std::uint32_t best = 0;
    int bestError = 1 << 30;
    const int guess = (std::clamp(v, 0, 255) * 63 + 127) / 255;
    for (int q = std::max(guess - 1, 0); q <= std::min(guess + 1, 63); ++q) {
        const int error = std::abs(up6(static_cast<std::uint32_t>(q)) - v);
        if (error < bestError) {
            bestError = error;
            best = static_cast<std::uint32_t>(q);
        }
    }
    return best;
}

}  // namespace detail

// The decoded value of texel t (0 to 31) of a block, as the extension's
// appendix defines it: red, green, blue and alpha in out[0..3]. With
// `rgbOnly` (COMPRESSED_RGB_FXT1_3DFX, whose base internal format is RGB)
// the alpha is 1.0 whatever the block holds.
inline void decodeTexel(const std::uint8_t block[16], unsigned t, bool rgbOnly, int out[4]) {
    using detail::readBits;
    using detail::up5;
    using detail::up6;
    const std::uint32_t mode = readBits(block, 125, 3);
    out[0] = out[1] = out[2] = out[3] = 0;
    if (mode <= 1u) {
        // CC_HI: two RGB555 colours, five colours between them, and
        // transparent black; a 3-bit index a texel.
        const std::uint32_t index = readBits(block, 3u * t, 3);
        if (index != 7u) {
            const int c0[3] = {up5(readBits(block, 106, 5)), up5(readBits(block, 101, 5)),
                               up5(readBits(block, 96, 5))};
            const int c1[3] = {up5(readBits(block, 121, 5)), up5(readBits(block, 116, 5)),
                               up5(readBits(block, 111, 5))};
            const int k = static_cast<int>(index);
            for (int c = 0; c < 3; ++c) {
                out[c] = ((6 - k) * c0[c] + k * c1[c] + 3) / 6;
            }
            out[3] = 255;
        }
    } else if (mode == 2u) {
        // CC_CHROMA: four RGB555 colours for the whole block.
        const std::uint32_t index = readBits(block, 2u * t, 2);
        const std::uint32_t color = readBits(block, 64u + 15u * index, 15);
        out[0] = up5(color >> 10);
        out[1] = up5(color >> 5);
        out[2] = up5(color);
        out[3] = 255;
    } else if (mode == 3u) {
        // CC_ALPHA: three ARGB5555 colours.
        const std::uint32_t index = readBits(block, 2u * t, 2);
        const auto color = [&](unsigned n, int argb[4]) {
            const std::uint32_t rgb = readBits(block, 64u + 15u * n, 15);
            argb[0] = up5(rgb >> 10);
            argb[1] = up5(rgb >> 5);
            argb[2] = up5(rgb);
            argb[3] = up5(readBits(block, 109u + 5u * n, 5));
        };
        if (readBits(block, 124, 1) != 0u) {
            // lerp = 1: colours 0 and 1 for t0 to t15, colours 2 and 1 for
            // t16 to t31, each with two colours between.
            int from[4];
            int to[4];
            color(t >= 16u ? 2u : 0u, from);
            color(1u, to);
            const int k = static_cast<int>(index);
            for (int c = 0; c < 4; ++c) {
                out[c] = k == 0 ? from[c]
                       : k == 3 ? to[c]
                                : ((3 - k) * from[c] + k * to[c] + 1) / 3;
            }
        } else if (index != 3u) {
            // lerp = 0: the three colours and transparent black.
            color(index, out);
        }
    } else {
        // CC_MIXED: two colours for each sub-block, colours 0 and 1 for t0
        // to t15 and colours 2 and 3 for t16 to t31.
        const bool right = t >= 16u;
        const unsigned base = right ? 94u : 64u;
        const std::uint32_t glsb = readBits(block, right ? 126u : 125u, 1);
        const std::uint32_t selb = readBits(block, right ? 33u : 1u, 1);
        const std::uint32_t index = readBits(block, 2u * t, 2);
        const std::uint32_t first = readBits(block, base, 15);
        const std::uint32_t second = readBits(block, base + 15u, 15);
        int c0[3];
        int c1[3];
        c1[0] = up5(second >> 10);
        c1[1] = up6(((second >> 5) & 31u) << 1 | glsb);
        c1[2] = up5(second);
        c0[0] = up5(first >> 10);
        c0[2] = up5(first);
        if (readBits(block, 124, 1) != 0u) {
            // alpha[0] = 1: colour 0 (or 2) in RGB555, colour 1 (or 3) in
            // RGB565, their mean, and transparent black.
            if (index != 3u) {
                c0[1] = up5(first >> 5);
                for (int c = 0; c < 3; ++c) {
                    out[c] = index == 0u ? c0[c] : index == 2u ? c1[c] : (c0[c] + c1[c]) / 2;
                }
                out[3] = 255;
            }
        } else {
            // alpha[0] = 0: both colours RGB565, colour 0's (or 2's) green
            // low bit being the texel's high select bit of t0 (or t16) XOR
            // the other colour's; two colours between.
            c0[1] = up6(((first >> 5) & 31u) << 1 | (glsb ^ selb));
            const int k = static_cast<int>(index);
            for (int c = 0; c < 3; ++c) {
                out[c] = k == 0 ? c0[c] : k == 3 ? c1[c] : ((3 - k) * c0[c] + k * c1[c] + 1) / 3;
            }
            out[3] = 255;
        }
    }
    if (rgbOnly) {
        out[3] = 255;
    }
}

namespace detail {

using Texels = std::array<std::array<int, 4>, kBlockTexels>;

// The error a block is measured by: the sum over its 32 texels of the
// squared differences of their components, alpha left out with rgbOnly.
inline std::int64_t blockError(const std::uint8_t block[16], const Texels& texels, bool rgbOnly) {
    std::int64_t error = 0;
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        int decoded[4];
        decodeTexel(block, t, rgbOnly, decoded);
        for (int c = 0; c < (rgbOnly ? 3 : 4); ++c) {
            const std::int64_t d = decoded[c] - texels[t][c];
            error += d * d;
        }
    }
    return error;
}

inline std::int64_t colorDistance(const int a[4], const int b[4], int channels) {
    std::int64_t sum = 0;
    for (int c = 0; c < channels; ++c) {
        const std::int64_t d = a[c] - b[c];
        sum += d * d;
    }
    return sum;
}

// Two end points for the texels of `members` (indices into texels) along
// their spread: per channel the least and the greatest value, the ends of
// each channel paired as the channel varies with the channel of the widest
// spread (the sign of their covariance). Integer arithmetic only.
inline void endpoints(const Texels& texels, const std::vector<unsigned>& members, int channels,
                      int lo[4], int hi[4]) {
    for (int c = 0; c < 4; ++c) {
        lo[c] = 0;
        hi[c] = 0;
    }
    if (members.empty()) {
        return;
    }
    int minimum[4] = {255, 255, 255, 255};
    int maximum[4] = {0, 0, 0, 0};
    std::int64_t sum[4] = {0, 0, 0, 0};
    for (unsigned t : members) {
        for (int c = 0; c < channels; ++c) {
            minimum[c] = std::min(minimum[c], texels[t][c]);
            maximum[c] = std::max(maximum[c], texels[t][c]);
            sum[c] += texels[t][c];
        }
    }
    int major = 0;
    for (int c = 1; c < channels; ++c) {
        if (maximum[c] - minimum[c] > maximum[major] - minimum[major]) {
            major = c;
        }
    }
    const std::int64_t n = static_cast<std::int64_t>(members.size());
    for (int c = 0; c < channels; ++c) {
        std::int64_t covariance = 0;
        for (unsigned t : members) {
            covariance += (static_cast<std::int64_t>(texels[t][c]) * n - sum[c]) *
                          (static_cast<std::int64_t>(texels[t][major]) * n - sum[major]);
        }
        if (covariance < 0) {
            lo[c] = maximum[c];
            hi[c] = minimum[c];
        } else {
            lo[c] = minimum[c];
            hi[c] = maximum[c];
        }
    }
}

// Up to `count` representative colours of the texels of `members` (Lloyd's
// method from far-apart seeds, three rounds), each passed through `quantize`
// (which returns the colour a block can hold); duplicates removed. Integer
// arithmetic only.
template <typename Quantize>
inline std::vector<std::array<int, 4>> clusterColors(const Texels& texels,
                                                     const std::vector<unsigned>& members,
                                                     int channels, std::size_t count,
                                                     Quantize quantize) {
    std::vector<std::array<int, 4>> palette;
    if (members.empty() || count == 0) {
        return palette;
    }
    // The distinct colours the block can hold, in the order of their first
    // texel: when there are no more than `count`, they are the palette.
    std::vector<std::array<int, 4>> distinct;
    for (unsigned t : members) {
        std::array<int, 4> q = quantize(texels[t]);
        if (std::find(distinct.begin(), distinct.end(), q) == distinct.end()) {
            distinct.push_back(q);
        }
    }
    if (distinct.size() <= count) {
        return distinct;
    }
    // Seeds: the first member's colour, then each time the member farthest
    // from every seed so far (the first such member on a tie).
    palette.push_back(quantize(texels[members.front()]));
    while (palette.size() < count) {
        std::int64_t farthest = -1;
        unsigned pick = members.front();
        for (unsigned t : members) {
            std::int64_t nearest = -1;
            for (const auto& p : palette) {
                const std::int64_t d = colorDistance(texels[t].data(), p.data(), channels);
                if (nearest < 0 || d < nearest) {
                    nearest = d;
                }
            }
            if (nearest > farthest) {
                farthest = nearest;
                pick = t;
            }
        }
        palette.push_back(quantize(texels[pick]));
    }
    for (int round = 0; round < 3; ++round) {
        std::vector<std::array<std::int64_t, 4>> sums(palette.size(), {0, 0, 0, 0});
        std::vector<std::int64_t> counts(palette.size(), 0);
        for (unsigned t : members) {
            std::size_t best = 0;
            std::int64_t bestDistance = -1;
            for (std::size_t p = 0; p < palette.size(); ++p) {
                const std::int64_t d = colorDistance(texels[t].data(), palette[p].data(), channels);
                if (bestDistance < 0 || d < bestDistance) {
                    bestDistance = d;
                    best = p;
                }
            }
            for (int c = 0; c < 4; ++c) {
                sums[best][c] += texels[t][c];
            }
            counts[best] += 1;
        }
        for (std::size_t p = 0; p < palette.size(); ++p) {
            if (counts[p] == 0) {
                continue;
            }
            std::array<int, 4> mean{};
            for (int c = 0; c < 4; ++c) {
                mean[c] = static_cast<int>((sums[p][c] * 2 + counts[p]) / (counts[p] * 2));
            }
            palette[p] = quantize(mean);
        }
    }
    std::vector<std::array<int, 4>> unique;
    for (const auto& p : palette) {
        if (std::find(unique.begin(), unique.end(), p) == unique.end()) {
            unique.push_back(p);
        }
    }
    return unique;
}

// The indices of the texels for a palette of decoded colours: each texel
// the nearest entry, the first on a tie.
inline unsigned nearestEntry(const std::array<int, 4>& texel, const int palette[][4],
                             unsigned entries, int channels) {
    unsigned best = 0;
    std::int64_t bestDistance = -1;
    for (unsigned e = 0; e < entries; ++e) {
        const std::int64_t d = colorDistance(texel.data(), palette[e], channels);
        if (bestDistance < 0 || d < bestDistance) {
            bestDistance = d;
            best = e;
        }
    }
    return best;
}

inline std::uint32_t pack555(const int rgb[3]) {
    return (nearest5(rgb[0]) << 10) | (nearest5(rgb[1]) << 5) | nearest5(rgb[2]);
}

// CC_CHROMA: four colours for the block, opaque.
inline void encodeChroma(const Texels& texels, std::uint8_t out[16]) {
    std::memset(out, 0, 16);
    std::vector<unsigned> all(kBlockTexels);
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        all[t] = t;
    }
    const auto quantize = [](const std::array<int, 4>& c) {
        return std::array<int, 4>{up5(nearest5(c[0])), up5(nearest5(c[1])), up5(nearest5(c[2])),
                                  255};
    };
    std::vector<std::array<int, 4>> colors = clusterColors(texels, all, 3, 4, quantize);
    while (colors.size() < 4) {
        colors.push_back(colors.front());
    }
    int palette[4][4];
    for (unsigned n = 0; n < 4; ++n) {
        const int rgb[3] = {colors[n][0], colors[n][1], colors[n][2]};
        writeBits(out, 64u + 15u * n, 15, pack555(rgb));
        for (int c = 0; c < 4; ++c) {
            palette[n][c] = colors[n][c];
        }
    }
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        writeBits(out, 2u * t, 2, nearestEntry(texels[t], palette, 4, 3));
    }
    writeBits(out, 125, 3, 2u);
}

// CC_HI: two colours for the block, the five between them, and transparent
// black for the texels whose alpha is below one half (none with rgbOnly).
inline void encodeHi(const Texels& texels, bool rgbOnly, std::uint8_t out[16]) {
    std::memset(out, 0, 16);
    std::vector<unsigned> opaque;
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        if (rgbOnly || texels[t][3] >= 128) {
            opaque.push_back(t);
        }
    }
    int lo[4];
    int hi[4];
    endpoints(texels, opaque, 3, lo, hi);
    const int c0[3] = {lo[0], lo[1], lo[2]};
    const int c1[3] = {hi[0], hi[1], hi[2]};
    writeBits(out, 96, 15, pack555(c0));
    writeBits(out, 111, 15, pack555(c1));
    // The eight entries as the stored colours decode.
    int palette[8][4];
    const int q0[3] = {up5(readBits(out, 106, 5)), up5(readBits(out, 101, 5)),
                       up5(readBits(out, 96, 5))};
    const int q1[3] = {up5(readBits(out, 121, 5)), up5(readBits(out, 116, 5)),
                       up5(readBits(out, 111, 5))};
    for (int k = 0; k < 7; ++k) {
        for (int c = 0; c < 3; ++c) {
            palette[k][c] = ((6 - k) * q0[c] + k * q1[c] + 3) / 6;
        }
        palette[k][3] = 255;
    }
    palette[7][0] = palette[7][1] = palette[7][2] = 0;
    palette[7][3] = rgbOnly ? 255 : 0;
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        writeBits(out, 3u * t, 3, nearestEntry(texels[t], palette, 8, rgbOnly ? 3 : 4));
    }
    writeBits(out, 126, 2, 0u);
}

// CC_MIXED with alpha[0] = 0: for each sub-block two RGB565 colours and the
// two between, opaque. The low green bit of colour 0 (2) is not stored: it
// is the high select bit of t0 (t16) XOR the low green bit of colour 1 (3),
// so the colours are exchanged and the indices turned over when it would
// differ from the colour's (the extension's method), which keeps the decoded
// texels.
inline void encodeMixedOpaque(const Texels& texels, std::uint8_t out[16]) {
    std::memset(out, 0, 16);
    for (unsigned half = 0; half < 2; ++half) {
        std::vector<unsigned> members;
        for (unsigned t = half * 16u; t < half * 16u + 16u; ++t) {
            members.push_back(t);
        }
        int lo[4];
        int hi[4];
        endpoints(texels, members, 3, lo, hi);
        std::uint32_t e0[3] = {nearest5(lo[0]), nearest6(lo[1]), nearest5(lo[2])};
        std::uint32_t e1[3] = {nearest5(hi[0]), nearest6(hi[1]), nearest5(hi[2])};
        int palette[4][4];
        const auto fill = [&]() {
            const int c0[3] = {up5(e0[0]), up6(e0[1]), up5(e0[2])};
            const int c1[3] = {up5(e1[0]), up6(e1[1]), up5(e1[2])};
            for (int k = 0; k < 4; ++k) {
                for (int c = 0; c < 3; ++c) {
                    palette[k][c] = k == 0 ? c0[c] : k == 3 ? c1[c]
                                                            : ((3 - k) * c0[c] + k * c1[c] + 1) / 3;
                }
                palette[k][3] = 255;
            }
        };
        fill();
        unsigned indices[16];
        for (unsigned i = 0; i < 16; ++i) {
            indices[i] = nearestEntry(texels[half * 16u + i], palette, 4, 3);
        }
        const std::uint32_t glsb = e1[1] & 1u;
        if (((indices[0] >> 1) ^ glsb) != (e0[1] & 1u)) {
            std::swap(e0, e1);
            for (unsigned i = 0; i < 16; ++i) {
                indices[i] = 3u - indices[i];
            }
        }
        const unsigned base = half == 0 ? 64u : 94u;
        writeBits(out, base, 15, (e0[0] << 10) | ((e0[1] >> 1) << 5) | e0[2]);
        writeBits(out, base + 15u, 15, (e1[0] << 10) | ((e1[1] >> 1) << 5) | e1[2]);
        writeBits(out, half == 0 ? 125u : 126u, 1, e1[1] & 1u);
        for (unsigned i = 0; i < 16; ++i) {
            writeBits(out, 2u * (half * 16u + i), 2, indices[i]);
        }
    }
    writeBits(out, 124, 1, 0u);
    writeBits(out, 127, 1, 1u);
}

// CC_MIXED with alpha[0] = 1: for each sub-block an RGB555 and an RGB565
// colour, their mean, and transparent black for the texels whose alpha is
// below one half.
inline void encodeMixedPunchThrough(const Texels& texels, std::uint8_t out[16]) {
    std::memset(out, 0, 16);
    for (unsigned half = 0; half < 2; ++half) {
        std::vector<unsigned> opaque;
        for (unsigned t = half * 16u; t < half * 16u + 16u; ++t) {
            if (texels[t][3] >= 128) {
                opaque.push_back(t);
            }
        }
        int lo[4];
        int hi[4];
        endpoints(texels, opaque, 3, lo, hi);
        const std::uint32_t e0[3] = {nearest5(lo[0]), nearest5(lo[1]), nearest5(lo[2])};
        const std::uint32_t e1[3] = {nearest5(hi[0]), nearest6(hi[1]), nearest5(hi[2])};
        const int c0[3] = {up5(e0[0]), up5(e0[1]), up5(e0[2])};
        const int c1[3] = {up5(e1[0]), up6(e1[1]), up5(e1[2])};
        int palette[4][4];
        for (int c = 0; c < 3; ++c) {
            palette[0][c] = c0[c];
            palette[1][c] = (c0[c] + c1[c]) / 2;
            palette[2][c] = c1[c];
            palette[3][c] = 0;
        }
        palette[0][3] = palette[1][3] = palette[2][3] = 255;
        palette[3][3] = 0;
        const unsigned base = half == 0 ? 64u : 94u;
        writeBits(out, base, 15, (e0[0] << 10) | (e0[1] << 5) | e0[2]);
        writeBits(out, base + 15u, 15, (e1[0] << 10) | ((e1[1] >> 1) << 5) | e1[2]);
        writeBits(out, half == 0 ? 125u : 126u, 1, e1[1] & 1u);
        for (unsigned i = 0; i < 16; ++i) {
            writeBits(out, 2u * (half * 16u + i), 2,
                      nearestEntry(texels[half * 16u + i], palette, 4, 4));
        }
    }
    writeBits(out, 124, 1, 1u);
    writeBits(out, 127, 1, 1u);
}

inline std::array<int, 4> quantize5555(const std::array<int, 4>& c) {
    return {up5(nearest5(c[0])), up5(nearest5(c[1])), up5(nearest5(c[2])), up5(nearest5(c[3]))};
}

inline void writeAlphaColor(std::uint8_t out[16], unsigned n, const std::array<int, 4>& argb) {
    const int rgb[3] = {argb[0], argb[1], argb[2]};
    writeBits(out, 64u + 15u * n, 15, pack555(rgb));
    writeBits(out, 109u + 5u * n, 5, nearest5(argb[3]));
}

// CC_ALPHA with lerp = 0: three ARGB5555 colours for the block and
// transparent black.
inline void encodeAlphaPalette(const Texels& texels, std::uint8_t out[16]) {
    std::memset(out, 0, 16);
    std::vector<unsigned> members;
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        const bool transparentBlack =
            texels[t][0] == 0 && texels[t][1] == 0 && texels[t][2] == 0 && texels[t][3] == 0;
        if (!transparentBlack) {
            members.push_back(t);
        }
    }
    std::vector<std::array<int, 4>> colors = clusterColors(texels, members, 4, 3, quantize5555);
    if (colors.empty()) {
        colors.push_back({0, 0, 0, 0});
    }
    while (colors.size() < 3) {
        colors.push_back(colors.front());
    }
    int palette[4][4];
    for (unsigned n = 0; n < 3; ++n) {
        writeAlphaColor(out, n, colors[n]);
        for (int c = 0; c < 4; ++c) {
            palette[n][c] = colors[n][c];
        }
    }
    palette[3][0] = palette[3][1] = palette[3][2] = palette[3][3] = 0;
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        writeBits(out, 2u * t, 2, nearestEntry(texels[t], palette, 4, 4));
    }
    writeBits(out, 124, 1, 0u);
    writeBits(out, 125, 3, 3u);
}

// CC_ALPHA with lerp = 1: ARGB5555 colours 0 to 1 for t0 to t15 and 2 to 1
// for t16 to t31, each with two colours between. Of the four ways to share
// colour 1 between the two sub-blocks' end points the one that decodes
// nearest is kept.
inline void encodeAlphaLerp(const Texels& texels, std::uint8_t out[16]) {
    std::memset(out, 0, 16);
    std::vector<unsigned> left;
    std::vector<unsigned> right;
    for (unsigned t = 0; t < 16u; ++t) {
        left.push_back(t);
        right.push_back(t + 16u);
    }
    int leftLo[4];
    int leftHi[4];
    int rightLo[4];
    int rightHi[4];
    endpoints(texels, left, 4, leftLo, leftHi);
    endpoints(texels, right, 4, rightLo, rightHi);
    std::int64_t bestError = -1;
    std::uint8_t best[16] = {};
    for (unsigned choice = 0; choice < 4; ++choice) {
        const int* leftShared = (choice & 1u) != 0 ? leftLo : leftHi;
        const int* leftOwn = (choice & 1u) != 0 ? leftHi : leftLo;
        const int* rightShared = (choice & 2u) != 0 ? rightLo : rightHi;
        const int* rightOwn = (choice & 2u) != 0 ? rightHi : rightLo;
        std::array<int, 4> c0{};
        std::array<int, 4> c1{};
        std::array<int, 4> c2{};
        for (int c = 0; c < 4; ++c) {
            c0[c] = leftOwn[c];
            c2[c] = rightOwn[c];
            c1[c] = (leftShared[c] + rightShared[c] + 1) / 2;
        }
        std::uint8_t candidate[16] = {};
        writeAlphaColor(candidate, 0, c0);
        writeAlphaColor(candidate, 1, c1);
        writeAlphaColor(candidate, 2, c2);
        writeBits(candidate, 124, 1, 1u);
        writeBits(candidate, 125, 3, 3u);
        // The palette of each sub-block, from the colours as stored.
        const auto stored = [&](unsigned n, int argb[4]) {
            const std::uint32_t rgb = readBits(candidate, 64u + 15u * n, 15);
            argb[0] = up5(rgb >> 10);
            argb[1] = up5(rgb >> 5);
            argb[2] = up5(rgb);
            argb[3] = up5(readBits(candidate, 109u + 5u * n, 5));
        };
        for (unsigned half = 0; half < 2; ++half) {
            int palette[4][4];
            int from[4];
            int to[4];
            stored(half == 0 ? 0u : 2u, from);
            stored(1u, to);
            for (int k = 0; k < 4; ++k) {
                for (int c = 0; c < 4; ++c) {
                    palette[k][c] = k == 0 ? from[c] : k == 3 ? to[c]
                                                              : ((3 - k) * from[c] + k * to[c] + 1) / 3;
                }
            }
            for (unsigned i = 0; i < 16; ++i) {
                writeBits(candidate, 2u * (half * 16u + i), 2,
                          nearestEntry(texels[half * 16u + i], palette, 4, 4));
            }
        }
        const std::int64_t error = blockError(candidate, texels, false);
        if (bestError < 0 || error < bestError) {
            bestError = error;
            std::memcpy(best, candidate, 16);
        }
    }
    std::memcpy(out, best, 16);
}

}  // namespace detail

// Encodes one block of 32 texels, given as RGBA8 in the order t0 to t31.
// With rgbOnly (COMPRESSED_RGB_FXT1_3DFX) the alpha is not encoded: the
// format's texels have an alpha of 1.0.
inline void encodeBlock(const std::uint8_t rgba[kBlockTexels][4], bool rgbOnly, std::uint8_t out[16]) {
    detail::Texels texels{};
    bool opaque = true;
    for (unsigned t = 0; t < kBlockTexels; ++t) {
        for (int c = 0; c < 4; ++c) {
            texels[t][c] = rgba[t][c];
        }
        if (rgbOnly) {
            texels[t][3] = 255;
        }
        opaque = opaque && texels[t][3] == 255;
    }
    // The candidates in the order that breaks a tie: the first nearest wins.
    std::uint8_t candidates[6][16] = {};
    unsigned count = 0;
    detail::encodeChroma(texels, candidates[count++]);
    detail::encodeMixedOpaque(texels, candidates[count++]);
    detail::encodeHi(texels, rgbOnly, candidates[count++]);
    if (!opaque) {
        detail::encodeAlphaPalette(texels, candidates[count++]);
        detail::encodeAlphaLerp(texels, candidates[count++]);
        detail::encodeMixedPunchThrough(texels, candidates[count++]);
    }
    unsigned best = 0;
    std::int64_t bestError = -1;
    for (unsigned n = 0; n < count; ++n) {
        const std::int64_t error = detail::blockError(candidates[n], texels, rgbOnly);
        if (bestError < 0 || error < bestError) {
            bestError = error;
            best = n;
        }
    }
    std::memcpy(out, candidates[best], 16);
}

// Compresses an image of `layers` layers of `width` x `height` RGBA8 texels,
// tightly packed (x, then y, then the layer), into its blocks, layer by
// layer and row by row. A block past the right or bottom edge repeats the
// last texel of the row or column (the extension's appendix).
inline bool encodeImage(const std::uint8_t* rgba8, std::size_t width, std::size_t height,
                        std::size_t layers, bool rgbOnly, std::vector<std::uint8_t>& out) {
    if (rgba8 == nullptr || width == 0 || height == 0 || layers == 0) {
        return false;
    }
    const std::size_t blocksX = (width + kBlockWidth - 1u) / kBlockWidth;
    const std::size_t blocksY = (height + kBlockHeight - 1u) / kBlockHeight;
    out.assign(blocksX * blocksY * layers * kBlockBytes, 0u);
    for (std::size_t z = 0; z < layers; ++z) {
        const std::uint8_t* layer = rgba8 + z * width * height * 4u;
        std::uint8_t* blocks = out.data() + z * blocksX * blocksY * kBlockBytes;
        for (std::size_t by = 0; by < blocksY; ++by) {
            for (std::size_t bx = 0; bx < blocksX; ++bx) {
                std::uint8_t texels[kBlockTexels][4];
                for (unsigned y = 0; y < kBlockHeight; ++y) {
                    const std::size_t sy = std::min(by * kBlockHeight + y, height - 1u);
                    for (unsigned x = 0; x < kBlockWidth; ++x) {
                        const std::size_t sx = std::min(bx * kBlockWidth + x, width - 1u);
                        std::memcpy(texels[texelIndex(x, y)], layer + (sy * width + sx) * 4u, 4);
                    }
                }
                encodeBlock(texels, rgbOnly, blocks + (by * blocksX + bx) * kBlockBytes);
            }
        }
    }
    return true;
}

// The block whose 32 texels decode to transparent black (0, 0, 0, 0): CC_HI
// with every index 7. The blocks of an image of unspecified contents.
inline std::array<std::uint8_t, kBlockBytes> transparentBlackBlock() {
    std::array<std::uint8_t, kBlockBytes> block{};
    for (unsigned i = 0; i < 12; ++i) {
        block[i] = 0xFFu;
    }
    return block;
}

}  // namespace fxt1
}  // namespace appgl
