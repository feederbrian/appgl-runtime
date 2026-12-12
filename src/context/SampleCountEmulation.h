#pragma once

// Sample counts above the device's own.
//
// A device stores multisample images of a few sample counts (powers of two up
// to a largest, H). With the sample-count-emulation option the runtime also
// offers larger powers of two up to 32: an image of N > H samples is a Metal
// multisample array of K = N / H slices of H samples for each GL layer, GL
// layer l at slices l * K to l * K + K - 1, and GL sample i = k * H + j is
// sample j of slice l * K + k. Every pass that draws into, clears, copies or
// resolves a GL layer of such an image covers its K slices.
//
// A count that is not a multiple of the slices' count keeps its last slice
// partly unused: an image of N samples has K = N / H rounded up slices, and
// the last holds N - (K - 1) * H of its GL samples, its first ones. The
// slice's other samples hold no GL sample: a draw leaves them unwritten (its
// fragments' sample mask excludes them), and nothing that reads the image
// (resolves, sample copies, texel fetches) counts them.
//
// This header is plain C++: the capabilities, the state queries and the
// frame graph all read it. The record of each emulated image, the sample
// tables and the attach form are defined in SampleCountEmulation.mm.

#include <cstddef>
#include <cstdint>

namespace appgl::sample_emulation {

// The largest sample count the option offers.
inline constexpr std::int32_t kMaxEmulatedSamples = 32;

// The storage of a multisample image asked for with `samples` samples (GL 4.6
// core sections 8.8 and 9.2.4: at least the request and no more than the next
// larger supported count; zero asks for a single-sample renderbuffer).
struct StoragePlan {
    // The count GL reports (TEXTURE_SAMPLES, RENDERBUFFER_SAMPLES, SAMPLES):
    // the request when it is 1 or a count the plan stores, else the next
    // larger such count; 0 for a single-sample image.
    std::int32_t samples = 0;
    // The sample count of the Metal texture: 1 for a single-sample image, 2 for
    // an image of one sample, 0 when the request is refused.
    std::int32_t hostSamples = 0;
    // The Metal slices of each GL layer: 1 for an image the device stores,
    // samples / hostSamples rounded up for an emulated one.
    std::int32_t layers = 1;

    bool accepted() const { return hostSamples > 0; }
    bool emulated() const { return layers > 1; }
};

// The plan for `requested` samples on a device whose largest stored count is
// `deviceMaxSamples` (the device stores every power of two from 2 up to it)
// when counts up to `offeredMaxSamples` are offered. A request the device
// stores keeps the device's storage; a larger one up to the offered maximum is
// emulated with K slices of deviceMaxSamples samples; any other is refused.
// While counts above the device's are offered, a request of 5 or 6 is stored
// as exactly 6 samples, two slices of 4 whose second holds 2 GL samples,
// whatever the device's largest count.
StoragePlan planStorage(std::int32_t requested,
                        std::int32_t deviceMaxSamples,
                        std::int32_t offeredMaxSamples);

// The sample positions of an emulated count. Every slice of a GL layer is
// drawn in one pass programmed with the same H positions; slice k's samples
// sit at those positions moved by the slice's offset, so GL sample k * H + j
// is at programmed[j] + offset[k].
struct SamplePattern {
    std::uint8_t samples = 0;      // N
    std::uint8_t hostSamples = 0;  // H
    std::uint8_t layers = 0;       // K = N / H, rounded up
    // The H positions each pass is programmed with, x and y pairs in
    // sixteenths of a pixel from the pixel's top-left corner, as Metal
    // counts them (0 to 15).
    std::uint8_t programmed[2 * 8] = {};
    // The offset of slice k's samples from the programmed positions, x and y
    // pairs in 1/256 pixel, x to the right and y down, each less than half a
    // pixel either way. A pass draws slice k's geometry moved by the negated
    // offset.
    std::int16_t offset[2 * 8] = {};
};

// The pattern of the emulated count `samples` stored with `hostSamples`
// samples a slice; null for a pair with no pattern.
const SamplePattern* samplePattern(std::int32_t samples, std::int32_t hostSamples);
// The pattern of an id (ImageLayout::pattern); null for 0 or an unknown id.
const SamplePattern* samplePatternById(std::uint32_t id);
// The id of the pattern of (samples, hostSamples), 0 when there is none.
std::uint32_t samplePatternId(std::int32_t samples, std::int32_t hostSamples);

// Sample `index` of `pattern` in 1/256 pixel from the pixel's top-left
// corner (x right, y down). False for an index past the pattern's samples.
bool samplePosition256(const SamplePattern& pattern, std::uint32_t index,
                       std::uint32_t* x, std::uint32_t* y);
// Sample `index` of the emulated count `samples` stored with `hostSamples`
// samples a slice, as SAMPLE_POSITION reports it: x from the pixel's left
// edge, y from its bottom edge, both in [0, 1] (GL 4.6 core section
// 14.3.1). False for a pair with no pattern or an index past its samples.
bool samplePositionGL(std::int32_t samples, std::int32_t hostSamples,
                      std::uint32_t index, float position[2]);

// The record of an emulated image, kept with its Metal texture.
struct ImageLayout {
    std::uint32_t samples = 0;      // N, the image's GL sample count
    std::uint32_t hostSamples = 0;  // H, the Metal texture's sample count
    std::uint32_t layers = 0;       // K, Metal slices a GL layer
                                    // (N / H rounded up)
    std::uint32_t glLayers = 0;     // L, GL layers of the image (1 for a
                                    // renderbuffer or a two-dimensional image)
    std::uint32_t pattern = 0;      // samplePatternId(samples, hostSamples)
};

// The GL samples the last slice of a GL layer of `layout` holds, its first
// ones: hostSamples when the count fills every slice, fewer when it leaves
// the last slice partly unused; 0 for a layout of no slices.
std::uint32_t lastSliceSamples(const ImageLayout& layout);
// The samples of slice `slice` of a GL layer (counted within the layer, 0
// to K - 1) that hold GL samples, as a mask of the slice's own samples.
std::uint32_t sliceSampleMask(const ImageLayout& layout, std::uint32_t slice);

// Records `layout` for the Metal texture `texture` (an id<MTLTexture>) for as
// long as the texture lives. A texture view made over every slice of the
// texture is found with it; a view of some of its layers records its own.
void recordImageLayout(void* texture, const ImageLayout& layout);
// The record of `texture`, or of the texture it is a view of. False for a
// texture with no record, which is every texture while no emulated image has
// been made in the process.
bool imageLayout(const void* texture, ImageLayout* layout);
// True once any emulated image has been made in the process.
bool anyEmulatedImage();
// The emulated image of `texture` was written (drawn, cleared, copied into):
// its generation advances. Nothing for a texture with no record.
void noteImageWritten(const void* texture);
// The number of writes noted for the emulated image of `texture`; 0 for a
// texture with no record.
std::uint64_t imageGeneration(const void* texture);

// The slices of a render pass that draws into GL layers [glLayer, glLayer +
// glLayerCount) of an emulated image: the pass attaches the texture at
// firstSlice with renderTargetArrayLength arrayLength, and slice k of GL layer
// glLayer + m is the pass's layer layerBase + m * K + k.
struct AttachForm {
    std::uint32_t firstSlice = 0;
    std::uint32_t arrayLength = 0;
    std::uint32_t layerBase = 0;
};
AttachForm attachForm(const ImageLayout& layout, std::uint32_t glLayer,
                      std::uint32_t glLayerCount);

// The Metal slices of GL layer `glLayer` of `texture`: [*first, *first +
// *count). For an image with no record, the one slice glLayer.
void glLayerSlices(const void* texture, std::uint32_t glLayer,
                   std::uint32_t* first, std::uint32_t* count);

// A route that does not draw the layers of an emulated image refuses a draw
// into one and reports it: the first refusal of each route is printed to
// stderr, every one is counted, and the counts are printed when the process
// exits. `route` is a constant string naming the route.
void noteRefusedRoute(const char* route);
// The refusals noted for `route` so far.
std::uint64_t refusedRouteCount(const char* route);

// While APPGL_TRACE_SAMPLE_EMULATION is set (read once), each operation on
// an emulated image prints one line to stderr:
//   [APPGL_SAMPLE_EMULATION] route=<route> samples=<N> host=<H>
//   slices=<first>+<count>
// `route` names the operation and the slices are those it covers; nothing is
// printed for a texture with no record.
bool traceEnabled();
void traceRoute(const char* route, const void* texture,
                std::uint32_t firstSlice, std::uint32_t sliceCount);

}  // namespace appgl::sample_emulation
