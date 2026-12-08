// FXT1 blocks (3DFX_texture_compression_FXT1), decoded on the GPU when an
// image is specified.
//
// Metal has no pixel format for FXT1, so a texture of an FXT1 format holds
// its images decoded, in RGBA8Unorm, beside the blocks each level keeps for
// GetCompressedTexImage. The kernel below decodes a region of blocks into
// RGBA8 texels: one thread a texel, following the four block formats of the
// extension's appendix (CC_HI, CC_CHROMA, CC_MIXED and CC_ALPHA). The texels
// come back to the context, which keeps them as the level's image and puts
// them into the level's Metal texture as any image it specifies.
//
// The decode core between the two markers uses no vector type and no
// Metal-only function, so the same text also compiles as C++ for a host-side
// check of the kernel's arithmetic against the rules of Fxt1Codec.h.

#pragma once

#include <cstdint>

namespace appgl {

// The kernel's parameters at buffer index 2 (AppGLFxt1DecodeParams).
struct Fxt1DecodeParams {
    std::uint32_t width = 0;           // texels decoded along x
    std::uint32_t height = 0;          // texels decoded along y
    std::uint32_t layers = 0;          // images decoded
    std::uint32_t blocksPerRow = 0;    // blocks along x
    std::uint32_t blocksPerLayer = 0;  // blocks in one image
    std::uint32_t rgbOnly = 0;         // 1: an alpha of 1.0 (base format RGB)
};

inline const char* fxt1DecodeKernelName() {
    return "appgl_fxt1_decode";
}

inline const char* fxt1DecodeKernelSource() {
    return R"MSL(#include <metal_stdlib>
using namespace metal;

// APPGL-FXT1-CORE-BEGIN
// Bits [pos, pos + count) of the 128-bit block, least significant first;
// count is at most 15.
static uint appgl_fxt1_bits(thread const uint* w, uint pos, uint count) {
    const uint word = pos >> 5;
    const uint shift = pos & 31u;
    uint v = w[word] >> shift;
    if (shift + count > 32u) {
        v |= w[word + 1u] << (32u - shift);
    }
    return v & ((1u << count) - 1u);
}

// A 5- or 6-bit component widened to 8 bits by repeating its high bits.
static uint appgl_fxt1_up5(uint v) {
    v &= 31u;
    return (v << 3) | (v >> 2);
}

static uint appgl_fxt1_up6(uint v) {
    v &= 63u;
    return (v << 2) | (v >> 4);
}

// Texel t (0 to 31) of the block w: red, green, blue and alpha in out[0..3].
static void appgl_fxt1_decode_texel(thread const uint* w, uint t, bool rgbOnly,
                                    thread uint* out) {
    out[0] = 0u;
    out[1] = 0u;
    out[2] = 0u;
    out[3] = 0u;
    const uint mode = appgl_fxt1_bits(w, 125u, 3u);
    if (mode <= 1u) {
        // CC_HI: two RGB555 colours, five between them, transparent black.
        const uint index = appgl_fxt1_bits(w, 3u * t, 3u);
        if (index != 7u) {
            const uint k = index;
            uint c0[3];
            uint c1[3];
            c0[0] = appgl_fxt1_up5(appgl_fxt1_bits(w, 106u, 5u));
            c0[1] = appgl_fxt1_up5(appgl_fxt1_bits(w, 101u, 5u));
            c0[2] = appgl_fxt1_up5(appgl_fxt1_bits(w, 96u, 5u));
            c1[0] = appgl_fxt1_up5(appgl_fxt1_bits(w, 121u, 5u));
            c1[1] = appgl_fxt1_up5(appgl_fxt1_bits(w, 116u, 5u));
            c1[2] = appgl_fxt1_up5(appgl_fxt1_bits(w, 111u, 5u));
            for (uint c = 0u; c < 3u; ++c) {
                out[c] = ((6u - k) * c0[c] + k * c1[c] + 3u) / 6u;
            }
            out[3] = 255u;
        }
    } else if (mode == 2u) {
        // CC_CHROMA: four RGB555 colours for the whole block.
        const uint index = appgl_fxt1_bits(w, 2u * t, 2u);
        const uint color = appgl_fxt1_bits(w, 64u + 15u * index, 15u);
        out[0] = appgl_fxt1_up5(color >> 10);
        out[1] = appgl_fxt1_up5(color >> 5);
        out[2] = appgl_fxt1_up5(color);
        out[3] = 255u;
    } else if (mode == 3u) {
        // CC_ALPHA: three ARGB5555 colours.
        const uint index = appgl_fxt1_bits(w, 2u * t, 2u);
        if (appgl_fxt1_bits(w, 124u, 1u) != 0u) {
            // lerp = 1: colours 0 to 1 (t0 to t15) or 2 to 1 (t16 to t31).
            const uint n = t >= 16u ? 2u : 0u;
            const uint fromRgb = appgl_fxt1_bits(w, 64u + 15u * n, 15u);
            const uint toRgb = appgl_fxt1_bits(w, 79u, 15u);
            uint from[4];
            uint to[4];
            from[0] = appgl_fxt1_up5(fromRgb >> 10);
            from[1] = appgl_fxt1_up5(fromRgb >> 5);
            from[2] = appgl_fxt1_up5(fromRgb);
            from[3] = appgl_fxt1_up5(appgl_fxt1_bits(w, 109u + 5u * n, 5u));
            to[0] = appgl_fxt1_up5(toRgb >> 10);
            to[1] = appgl_fxt1_up5(toRgb >> 5);
            to[2] = appgl_fxt1_up5(toRgb);
            to[3] = appgl_fxt1_up5(appgl_fxt1_bits(w, 114u, 5u));
            for (uint c = 0u; c < 4u; ++c) {
                if (index == 0u) {
                    out[c] = from[c];
                } else if (index == 3u) {
                    out[c] = to[c];
                } else {
                    out[c] = ((3u - index) * from[c] + index * to[c] + 1u) / 3u;
                }
            }
        } else if (index != 3u) {
            // lerp = 0: the three colours, index 3 transparent black.
            const uint rgb = appgl_fxt1_bits(w, 64u + 15u * index, 15u);
            out[0] = appgl_fxt1_up5(rgb >> 10);
            out[1] = appgl_fxt1_up5(rgb >> 5);
            out[2] = appgl_fxt1_up5(rgb);
            out[3] = appgl_fxt1_up5(appgl_fxt1_bits(w, 109u + 5u * index, 5u));
        }
    } else {
        // CC_MIXED: colours 0 and 1 for t0 to t15, 2 and 3 for t16 to t31.
        const bool right = t >= 16u;
        const uint base = right ? 94u : 64u;
        const uint glsb = appgl_fxt1_bits(w, right ? 126u : 125u, 1u);
        const uint selb = appgl_fxt1_bits(w, right ? 33u : 1u, 1u);
        const uint index = appgl_fxt1_bits(w, 2u * t, 2u);
        const uint first = appgl_fxt1_bits(w, base, 15u);
        const uint second = appgl_fxt1_bits(w, base + 15u, 15u);
        uint c0[3];
        uint c1[3];
        c1[0] = appgl_fxt1_up5(second >> 10);
        c1[1] = appgl_fxt1_up6((((second >> 5) & 31u) << 1) | glsb);
        c1[2] = appgl_fxt1_up5(second);
        c0[0] = appgl_fxt1_up5(first >> 10);
        c0[2] = appgl_fxt1_up5(first);
        if (appgl_fxt1_bits(w, 124u, 1u) != 0u) {
            // alpha[0] = 1: RGB555, RGB565, their mean, transparent black.
            if (index != 3u) {
                c0[1] = appgl_fxt1_up5(first >> 5);
                for (uint c = 0u; c < 3u; ++c) {
                    if (index == 0u) {
                        out[c] = c0[c];
                    } else if (index == 2u) {
                        out[c] = c1[c];
                    } else {
                        out[c] = (c0[c] + c1[c]) / 2u;
                    }
                }
                out[3] = 255u;
            }
        } else {
            // alpha[0] = 0: two RGB565 colours and two between them; the
            // low green bit of colour 0 (2) is the high select bit of t0
            // (t16) XOR that of colour 1 (3).
            c0[1] = appgl_fxt1_up6((((first >> 5) & 31u) << 1) | (glsb ^ selb));
            for (uint c = 0u; c < 3u; ++c) {
                if (index == 0u) {
                    out[c] = c0[c];
                } else if (index == 3u) {
                    out[c] = c1[c];
                } else {
                    out[c] = ((3u - index) * c0[c] + index * c1[c] + 1u) / 3u;
                }
            }
            out[3] = 255u;
        }
    }
    if (rgbOnly) {
        out[3] = 255u;
    }
}
// APPGL-FXT1-CORE-END

struct AppGLFxt1DecodeParams {
    uint width;
    uint height;
    uint layers;
    uint blocksPerRow;
    uint blocksPerLayer;
    uint rgbOnly;
};

// One thread a texel: the texels are written in order (x, then y, then the
// image), 4 bytes a texel (red in the low byte).
kernel void appgl_fxt1_decode(device const uint* blocks [[buffer(0)]],
                              device uint* texels [[buffer(1)]],
                              constant AppGLFxt1DecodeParams& p [[buffer(2)]],
                              uint3 gid [[thread_position_in_grid]]) {
    if (gid.x >= p.width || gid.y >= p.height || gid.z >= p.layers) {
        return;
    }
    const uint b = gid.z * p.blocksPerLayer + (gid.y >> 2) * p.blocksPerRow + (gid.x >> 3);
    uint w[4];
    w[0] = blocks[4u * b];
    w[1] = blocks[4u * b + 1u];
    w[2] = blocks[4u * b + 2u];
    w[3] = blocks[4u * b + 3u];
    const uint x = gid.x & 7u;
    const uint y = gid.y & 3u;
    const uint t = x < 4u ? y * 4u + x : 16u + y * 4u + (x - 4u);
    uint c[4];
    appgl_fxt1_decode_texel(w, t, p.rgbOnly != 0u, c);
    texels[(gid.z * p.height + gid.y) * p.width + gid.x] =
        c[0] | (c[1] << 8) | (c[2] << 16) | (c[3] << 24);
}
)MSL";
}

}  // namespace appgl
