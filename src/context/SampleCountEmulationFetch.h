#pragma once

// A shader's reads of an emulated multisample image (SampleCountEmulation.h).
//
// The texel fetches of a sampled multisample texture read the texture bound
// at the sampler's slot while the sample count published for the slot
// (appgl_ms_storage_image_samples) is zero; otherwise they read slice
// layer * count + sample of the two-dimensional array texture bound at the
// slot's companion (the slot plus 64), and textureSamples and textureSize
// read the count and that texture's size (ShaderTranslator.cpp). An emulated
// image is read that way: the companion is its sample planes, N slices for
// each GL layer, slice l * N + i holding GL sample i of layer l with the rows
// in GL's order; the count is N; and the slot takes a texture of the type
// the shader declares, which none of these reads touches.
//
// The planes are made at the image's first read and copied from it again,
// in order with the draws, at the first read after the image was written
// (its write count, SampleCountEmulation.h's imageGeneration, moved): every
// route that writes an emulated image notes the write.

#include <cstdint>

namespace appgl {
class MetalFrameGraph;
}

namespace appgl::sample_emulation {

struct SampledImageBinding {
    // The texture for the sampler's slot: of the declared type, never read.
    void* standIn = nullptr;
    // The texture for the companion slot; null when the image cannot be
    // read this way (reported once), which leaves the count at zero.
    void* planes = nullptr;
    // N, the count published for the slot.
    std::uint32_t samples = 0;
};

// What a shader stage that reads `storage`, the Metal texture of a GL
// multisample texture (an id<MTLTexture>), binds for it. `bound` is the
// texture the binding takes otherwise: `storage` or a view of it that
// carries the texture's swizzle and its sampling pixel format, which the
// planes' binding carries too. `arrayed` is true for a multisample array
// sampler; `readsStencil` when the lookup returns the stencil index of a
// depth-stencil texture (DEPTH_STENCIL_TEXTURE_MODE). False when `storage`
// is not an emulated image (nothing to bind differently).
bool bindSampledImage(MetalFrameGraph& frameGraph, void* storage, void* bound,
                      bool arrayed, bool readsStencil,
                      SampledImageBinding* out);

}  // namespace appgl::sample_emulation
