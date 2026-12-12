#pragma once

// The shader text of a draw into an emulated multisample image
// (SampleCountEmulation.h).
//
// An image of N samples is stored as K = N / H (rounded up) slices of H
// samples for each GL layer, and GL sample i = k * H + j is sample j of slice
// k; the last slice may hold fewer than H GL samples. A draw covers the K
// slices of a layer in one of two forms:
//
// - layered: one render pass attaches the K slices and every draw is drawn
//   K times as instances; instance k writes slice k and moves its geometry by
//   minus the slice's offset, so that the H positions the pass is programmed
//   with sample the primitive where GL's samples k * H to k * H + H - 1 lie;
// - one pass a slice: while the framebuffer's programmable sample locations
//   are enabled, slice k is drawn in a pass of its own programmed with GL's
//   locations k * H to k * H + H - 1 (GL_ARB_sample_locations).
//
// The functions here make the variants of a translated draw's vertex and
// fragment functions that a draw of either form takes: the vertex function
// of the layered form, and the fragment function that reads and writes GL's
// sample built-ins over the N samples of the image. They are plain text
// rewrites of the translator's output and of the runtime's own vertex text,
// and an empty string with a reason in *declined means the text has a form
// the rewrite does not know (the draw is then refused and reported, never
// drawn into some of the slices only).

#include <cstdint>
#include <string>

#include "SampleCountEmulation.h"

namespace appgl::sample_emulation {

struct DrawForm {
    std::uint32_t samples = 0;      // N
    std::uint32_t hostSamples = 0;  // H
    std::uint32_t layers = 0;       // K
    const SamplePattern* pattern = nullptr;
    // True for the layered form, false for one pass a slice.
    bool layered = true;
    // True when the draw writes the GL layer its vertex stage selects, in a
    // layered attachment; a layer selected for an attachment of one layer
    // is ignored (GL 4.6 core section 9.8), and the draw writes that layer.
    bool selectsLayer = false;
    // GL_MULTISAMPLE: while it is disabled every sample of a slice sits at
    // the pixel's centre, no slice is moved, and gl_SampleID and
    // gl_SampleMaskIn keep the single-sample values the translator's own
    // rewrite gives them (GL 4.6 core sections 14.3.1 and 15.2.2).
    bool multisampleRasterization = true;
    // True when the draw shades every sample (GL_SAMPLE_SHADING): the build
    // gives every input of the fragment function the sample qualifier, and
    // each is evaluated at the slice's sample, the GL sample's own position.
    bool perSampleShading = false;
    // True when the draw's primitives are points. A pipeline whose vertex
    // function writes the render target array index names the class of its
    // primitives, and Metal builds one that names lines or triangles only
    // when the function does not write a point size.
    bool pointPrimitives = false;
};

// The vertex text of a draw in the layered form: the instance index of the
// draw selects the slice (the draw's instance count is multiplied by K, and
// every read of the instance index gives GL's instance back), the position
// the function returns is moved by minus the slice's offset, and the render
// target array index is the slice: layer * K + k where the draw selects a
// layer (DrawForm::selectsLayer), k otherwise. A point size the function
// writes for a draw of lines or triangles, which GL rasterizes without it, is
// written to an output no fragment function reads (DrawForm::pointPrimitives).
// `scaleSlot` is the vertex buffer at
// which the draw binds LayeredShiftScale. Empty, with *declined set, for a
// text whose entry function, position output or returns are not found, or
// that selects a viewport.
std::string layeredVertexMsl(const std::string& vertexMsl, const DrawForm& form,
                             std::uint32_t scaleSlot, const char** declined);

// What a draw in the layered form binds at `scaleSlot`: 2 / the viewport's
// width and 2 / its height, the factors that turn a move in pixels into one
// in normalized device coordinates; zero while multisample rasterization is
// disabled, when no slice is moved.
struct LayeredShiftScale {
    float x = 0.0f;
    float y = 0.0f;
};

// A vertex buffer slot that a vertex text names nowhere and that the serial
// encoder binds nothing else at: not the vertex buffers of the draw's vertex
// layout, 0 to `layoutBuffers`, nor the runtime's own vertex values. -1 when
// none is free.
std::int32_t freeVertexBufferSlot(const std::string& vertexMsl,
                                  std::uint32_t layoutBuffers);

// The fragment text of a draw into an emulated image with GL's sample
// inputs: gl_SampleID, gl_SampleMaskIn, gl_SamplePosition, the sample count
// and interpolation at a sample count the N samples of the image (GL 4.6
// core section 15.2.2, GLSL 4.60 section 8.13.2). The function learns its
// slice from the render target array index in the layered form, and from
// the value the draw binds at fragment buffer `sliceSlot` in the form of one
// pass a slice. In the layered form with multisample rasterization, every
// input the function evaluates at the pixel's centre (one without the flat,
// centroid or sample qualifier) is evaluated at the GL pixel's centre, and
// an interpolation at an offset at that offset from the GL pixel: slice k's
// primitive is moved by minus the slice's offset, so the centre of its own
// pixel lies at the GL pixel's centre plus the offset, which may be outside
// the GL pixel (GL 4.6 core section 14.3.1). Not while the draw shades every
// sample (DrawForm::perSampleShading). Empty, with *declined set, for a text
// whose entry function is not found or whose coverage input asks for the
// coverage after the early tests.
std::string fragmentMslWithEmulatedSampleInputs(const std::string& fragmentMsl,
                                                const DrawForm& form,
                                                std::int32_t sliceSlot,
                                                const char** declined);

// The fragment text whose sample mask output, gl_SampleMask or the mask the
// translator adds for SAMPLE_MASK and SAMPLE_COVERAGE, an N-bit GL mask, is
// written to the H samples of the invocation's slice: bits k * H to
// k * H + H - 1. The last rewrite of a fragment function made by
// fragmentMslWithEmulatedSampleInputs, after every rewrite that writes the
// mask. A function without a sample mask output is returned as it is,
// except where the last slice holds fewer GL samples than it has samples
// (N not a multiple of H): there every function writes the samples of its
// slice that hold GL samples and no others (one without a mask output gets
// one, one that returns nothing returns it), and the invocation of a
// function that runs once a sample does nothing for the slice's other
// samples.
std::string fragmentMslWithEmulatedSampleMask(const std::string& fragmentMsl,
                                              const DrawForm& form,
                                              const char** declined);

}  // namespace appgl::sample_emulation
