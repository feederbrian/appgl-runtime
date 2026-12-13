#include "SampleCountEmulation.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <objc/runtime.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

// The record of an emulated image, attached to its Metal texture so that it
// lives and dies with the texture: no texture can be mistaken for another
// that once had its address.
@interface AppGLEmulatedImageRecord : NSObject {
@public
    appgl::sample_emulation::ImageLayout layout;
    std::atomic<std::uint64_t> generation;
}
@end

@implementation AppGLEmulatedImageRecord
@end

namespace appgl::sample_emulation {
namespace {

// The sample tables. Each spreads the N positions of a pixel over distinct
// columns of a 1/32-pixel grid (and over as many distinct rows as the pattern
// family allows), every position on that grid inside the pixel, so that the
// averaged coverage of an edge of any slope stays close to the exact covered
// area. The programmed positions are on the 1/16 grid Metal programs and at
// most 15/16; a slice's offset moves its samples as a whole. The offsets are
// centred: each is less than half a pixel either way, and the programmed
// positions carry the rest of each position. A slice drawn with its geometry
// moved evaluates an input at its pixel's centre moved by its offset, which
// then stays inside the pixel, as GL 4.6 core section 14.3.1 asks.
constexpr SamplePattern kPatterns[] = {
    // 8 samples from slices of 4: two cells side by side, each holding the
    // device's own four-sample pattern scaled into it.
    {8, 4, 2,
     {7, 2, 11, 6, 5, 10, 9, 14},
     {-64, 0, 64, 0}},
    // 16 samples from slices of 4: a lattice of four slices.
    {16, 4, 4,
     {5, 7, 7, 11, 9, 5, 11, 9},
     {-64, -64, 64, -64, -64, 64, 64, 64}},
    // 32 samples from slices of 4: four by two cells, each holding the
    // device's four-sample pattern scaled into it.
    {32, 4, 8,
     {7, 5, 9, 7, 6, 9, 8, 11},
     {-88, -64, -24, -64, 40, -64, 104, -64,
      -88, 64, -24, 64, 40, 64, 104, 64}},
    // 16 samples from slices of 8: a lattice of two slices.
    {16, 8, 2,
     {4, 5, 5, 15, 6, 9, 7, 1, 8, 7, 9, 13, 10, 3, 11, 11},
     {-64, 0, 64, 0}},
    // 32 samples from slices of 8: a lattice of four slices.
    {32, 8, 4,
     {4, 6, 5, 11, 6, 8, 7, 4, 8, 7, 9, 10, 10, 5, 11, 9},
     {-56, -56, 72, -56, -56, 72, 72, 72}},
    // 6 samples from two slices of 4, the second holding GL samples 4 and 5
    // in its first two samples: the six positions on the 1/16 grid, in six
    // distinct columns and rows of the pixel. The second slice's last two
    // samples are no GL samples (lastSliceSamples), and one of them falls
    // outside the pixel; nothing is written to or read from them.
    {6, 4, 2,
     {8, 2, 10, 8, 5, 13, 13, 15},
     {-64, -16, 64, 32}},
};
constexpr std::uint32_t kPatternCount =
    static_cast<std::uint32_t>(sizeof(kPatterns) / sizeof(kPatterns[0]));

std::int32_t nextPowerOfTwo(std::int32_t value) {
    std::int32_t power = 1;
    while (power < value && power < (1 << 30)) {
        power <<= 1;
    }
    return power;
}

std::atomic<bool> gAnyEmulatedImage{false};
const char kImageRecordKey = 0;

AppGLEmulatedImageRecord* recordOf(const void* texture) {
    if (texture == nullptr ||
        !gAnyEmulatedImage.load(std::memory_order_acquire)) {
        return nil;
    }
    id<MTLTexture> current = (__bridge id<MTLTexture>)texture;
    for (int depth = 0; current != nil && depth < 4; ++depth) {
        id record = objc_getAssociatedObject(current, &kImageRecordKey);
        if (record != nil) {
            return (AppGLEmulatedImageRecord*)record;
        }
        current = current.parentTexture;
    }
    return nil;
}

struct RouteRefusals {
    const char* route = nullptr;
    std::uint64_t count = 0;
};

std::mutex& refusalMutex() {
    static std::mutex* mutex = new std::mutex();
    return *mutex;
}

std::vector<RouteRefusals>& refusals() {
    static std::vector<RouteRefusals>* list = new std::vector<RouteRefusals>();
    return *list;
}

void printRefusalsAtExit() {
    std::lock_guard<std::mutex> lock(refusalMutex());
    for (const RouteRefusals& entry : refusals()) {
        std::fprintf(stderr,
                     "[AppGL] sample-count emulation: %s refused %llu "
                     "draw(s) into an emulated image\n",
                     entry.route,
                     static_cast<unsigned long long>(entry.count));
    }
}

}  // namespace

StoragePlan planStorage(std::int32_t requested,
                        std::int32_t deviceMaxSamples,
                        std::int32_t offeredMaxSamples) {
    StoragePlan plan;
    if (requested <= 0) {
        plan.samples = 0;
        plan.hostSamples = 1;
        plan.layers = 1;
        return plan;
    }
    // Six samples, while the option offers counts above the device's: on a
    // device that stores four, a request of five or six is stored as
    // exactly six, two slices of four samples, the second holding GL
    // samples 4 and 5 in its first two (GL 4.6 core sections 8.8 and 9.2.4:
    // six is then the next larger supported count). A device that stores
    // eight stores such a request natively as eight, the next count it
    // supports, an image every route serves as it is (image units
    // included). Requests of seven and eight keep eight.
    if ((requested == 5 || requested == 6) &&
        offeredMaxSamples > deviceMaxSamples && deviceMaxSamples >= 4 &&
        deviceMaxSamples < 8 && samplePattern(6, 4) != nullptr) {
        plan.samples = 6;
        plan.hostSamples = 4;
        plan.layers = 2;
        return plan;
    }
    // A count the device stores: the smallest power of two that is at least
    // two and at least the request. A request of one keeps its count and is
    // stored with two samples (Metal has no multisample image of one).
    const std::int32_t stored = nextPowerOfTwo(requested < 2 ? 2 : requested);
    if (stored <= deviceMaxSamples || deviceMaxSamples < 2) {
        plan.samples = requested == 1 ? 1 : stored;
        plan.hostSamples = stored;
        plan.layers = 1;
        if (deviceMaxSamples < 2 && stored > 2) {
            plan.hostSamples = 0;
        }
        return plan;
    }
    // An emulated count: slices of the device's largest count.
    if (stored <= offeredMaxSamples && stored <= kMaxEmulatedSamples &&
        samplePattern(stored, deviceMaxSamples) != nullptr) {
        plan.samples = stored;
        plan.hostSamples = deviceMaxSamples;
        plan.layers = stored / deviceMaxSamples;
        return plan;
    }
    plan.samples = 0;
    plan.hostSamples = 0;
    plan.layers = 1;
    return plan;
}

std::uint32_t lastSliceSamples(const ImageLayout& layout) {
    if (layout.layers == 0 || layout.hostSamples == 0) {
        return 0;
    }
    const std::uint32_t before = (layout.layers - 1) * layout.hostSamples;
    if (layout.samples <= before) {
        return 0;
    }
    return std::min(layout.samples - before, layout.hostSamples);
}

std::uint32_t sliceSampleMask(const ImageLayout& layout, std::uint32_t slice) {
    const std::uint32_t samples = slice + 1 == layout.layers
        ? lastSliceSamples(layout)
        : layout.hostSamples;
    return samples >= 32 ? 0xFFFFFFFFu : ((1u << samples) - 1u);
}

const SamplePattern* samplePattern(std::int32_t samples,
                                   std::int32_t hostSamples) {
    for (const SamplePattern& pattern : kPatterns) {
        if (pattern.samples == samples && pattern.hostSamples == hostSamples) {
            return &pattern;
        }
    }
    return nullptr;
}

const SamplePattern* samplePatternById(std::uint32_t id) {
    return (id >= 1 && id <= kPatternCount) ? &kPatterns[id - 1] : nullptr;
}

std::uint32_t samplePatternId(std::int32_t samples, std::int32_t hostSamples) {
    for (std::uint32_t i = 0; i < kPatternCount; ++i) {
        if (kPatterns[i].samples == samples &&
            kPatterns[i].hostSamples == hostSamples) {
            return i + 1;
        }
    }
    return 0;
}

bool samplePosition256(const SamplePattern& pattern, std::uint32_t index,
                       std::uint32_t* x, std::uint32_t* y) {
    if (pattern.hostSamples == 0 || index >= pattern.samples) {
        return false;
    }
    const std::uint32_t slice = index / pattern.hostSamples;
    const std::uint32_t sample = index % pattern.hostSamples;
    // Every position of a table lies inside the pixel (0 to 255), whatever the
    // sign of its slice's offset.
    if (x != nullptr) {
        *x = static_cast<std::uint32_t>(
            static_cast<std::int32_t>(pattern.programmed[2 * sample]) * 16 +
            pattern.offset[2 * slice]);
    }
    if (y != nullptr) {
        *y = static_cast<std::uint32_t>(
            static_cast<std::int32_t>(pattern.programmed[2 * sample + 1]) * 16 +
            pattern.offset[2 * slice + 1]);
    }
    return true;
}

bool samplePositionGL(std::int32_t samples, std::int32_t hostSamples,
                      std::uint32_t index, float position[2]) {
    const SamplePattern* pattern = samplePattern(samples, hostSamples);
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    if (pattern == nullptr || position == nullptr ||
        !samplePosition256(*pattern, index, &x, &y)) {
        return false;
    }
    // Metal counts y down from the pixel's top edge, GL up from its bottom
    // edge, as the device's own tables are reported.
    position[0] = static_cast<float>(x) / 256.0f;
    position[1] = 1.0f - static_cast<float>(y) / 256.0f;
    return true;
}

void recordImageLayout(void* texture, const ImageLayout& layout) {
    if (texture == nullptr) {
        return;
    }
    AppGLEmulatedImageRecord* record = [[AppGLEmulatedImageRecord alloc] init];
    record->layout = layout;
    record->generation.store(0, std::memory_order_relaxed);
    objc_setAssociatedObject((__bridge id)texture, &kImageRecordKey, record,
                             OBJC_ASSOCIATION_RETAIN);
    [record release];
    gAnyEmulatedImage.store(true, std::memory_order_release);
    traceRoute("storage", texture, 0, layout.layers * layout.glLayers);
}

bool imageLayout(const void* texture, ImageLayout* layout) {
    AppGLEmulatedImageRecord* record = recordOf(texture);
    if (record == nil) {
        return false;
    }
    if (layout != nullptr) {
        *layout = record->layout;
    }
    return true;
}

bool anyEmulatedImage() {
    return gAnyEmulatedImage.load(std::memory_order_acquire);
}

void noteImageWritten(const void* texture) {
    AppGLEmulatedImageRecord* record = recordOf(texture);
    if (record != nil) {
        record->generation.fetch_add(1, std::memory_order_acq_rel);
    }
}

std::uint64_t imageGeneration(const void* texture) {
    AppGLEmulatedImageRecord* record = recordOf(texture);
    return record != nil ? record->generation.load(std::memory_order_acquire)
                         : 0;
}

AttachForm attachForm(const ImageLayout& layout, std::uint32_t glLayer,
                      std::uint32_t glLayerCount) {
    // A layered pass may start at any slice of a multisample array, and the
    // layer a vertex selects counts from that slice: each GL layer is
    // attached at its own first slice.
    AttachForm form;
    const std::uint32_t k = layout.layers > 0 ? layout.layers : 1;
    const std::uint32_t count = glLayerCount > 0 ? glLayerCount : 1;
    form.firstSlice = glLayer * k;
    form.arrayLength = count * k;
    form.layerBase = 0;
    return form;
}

void glLayerSlices(const void* texture, std::uint32_t glLayer,
                   std::uint32_t* first, std::uint32_t* count) {
    ImageLayout layout;
    if (imageLayout(texture, &layout) && layout.layers > 0) {
        if (first != nullptr) *first = glLayer * layout.layers;
        if (count != nullptr) *count = layout.layers;
        return;
    }
    if (first != nullptr) *first = glLayer;
    if (count != nullptr) *count = 1;
}

void noteRefusedRoute(const char* route) {
    if (route == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(refusalMutex());
    std::vector<RouteRefusals>& list = refusals();
    for (RouteRefusals& entry : list) {
        if (entry.route == route || std::strcmp(entry.route, route) == 0) {
            ++entry.count;
            return;
        }
    }
    if (list.empty()) {
        std::atexit(printRefusalsAtExit);
    }
    list.push_back({route, 1});
    std::fprintf(stderr,
                 "[AppGL] sample-count emulation: %s refused a draw into an "
                 "emulated image\n",
                 route);
}

std::uint64_t refusedRouteCount(const char* route) {
    if (route == nullptr) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(refusalMutex());
    for (const RouteRefusals& entry : refusals()) {
        if (entry.route == route || std::strcmp(entry.route, route) == 0) {
            return entry.count;
        }
    }
    return 0;
}

bool traceEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("APPGL_TRACE_SAMPLE_EMULATION");
        return value != nullptr && value[0] != '\0' &&
               std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

void traceRoute(const char* route, const void* texture,
                std::uint32_t firstSlice, std::uint32_t sliceCount) {
    if (!traceEnabled() || route == nullptr) {
        return;
    }
    ImageLayout layout;
    if (!imageLayout(texture, &layout)) {
        return;
    }
    std::fprintf(stderr,
                 "[APPGL_SAMPLE_EMULATION] route=%s samples=%u host=%u "
                 "slices=%u+%u\n",
                 route, layout.samples, layout.hostSamples, firstSlice,
                 sliceCount);
}

}  // namespace appgl::sample_emulation
