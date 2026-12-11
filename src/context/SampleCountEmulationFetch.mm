#include "SampleCountEmulationFetch.h"

#include "MetalFrameGraph.h"
#include "SampleCountEmulation.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <objc/runtime.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <tuple>

// The sample planes of an emulated image, attached to the image's Metal
// texture so that they live and die with it. Nothing here refers back to
// that texture.
@interface AppGLSamplePlanesRecord : NSObject {
@public
    id<MTLTexture> planes;
    int kind;
    // The planes seen with a binding's swizzle or sRGB pixel format.
    id<MTLTexture> view;
    MTLPixelFormat viewFormat;
    MTLTextureSwizzleChannels viewSwizzle;
    // The image's write count the planes hold a copy of.
    std::uint64_t writes;
    bool copied;
}
@end

@implementation AppGLSamplePlanesRecord
- (void)dealloc {
    [view release];
    [planes release];
    [super dealloc];
}
@end

namespace appgl::sample_emulation {
namespace {

const char kSamplePlanesKey = 0;

// The kernel that copies the samples of an image of `source` pixel format
// and the pixel format of its planes. A depth image's planes hold its depth
// in a single-channel float format; a format a compute function may not
// write, and an sRGB format (whose texels the kernel reads decoded), keep
// their values in a four-channel 32-bit float format. False for a format
// whose samples the kernel cannot read (stencil).
bool planesFormatFor(MTLPixelFormat source, int* kind, MTLPixelFormat* format) {
    switch (source) {
        case MTLPixelFormatDepth16Unorm:
        case MTLPixelFormatDepth32Float:
        case MTLPixelFormatDepth32Float_Stencil8:
            *kind = MetalFrameGraph::kSamplePlanesDepth;
            *format = MTLPixelFormatR32Float;
            return true;
        case MTLPixelFormatStencil8:
        case MTLPixelFormatX32_Stencil8:
            return false;
        case MTLPixelFormatR8Uint:
        case MTLPixelFormatR16Uint:
        case MTLPixelFormatR32Uint:
        case MTLPixelFormatRG8Uint:
        case MTLPixelFormatRG16Uint:
        case MTLPixelFormatRG32Uint:
        case MTLPixelFormatRGBA8Uint:
        case MTLPixelFormatRGBA16Uint:
        case MTLPixelFormatRGBA32Uint:
        case MTLPixelFormatRGB10A2Uint:
            *kind = MetalFrameGraph::kSamplePlanesUint;
            *format = source;
            return true;
        case MTLPixelFormatR8Sint:
        case MTLPixelFormatR16Sint:
        case MTLPixelFormatR32Sint:
        case MTLPixelFormatRG8Sint:
        case MTLPixelFormatRG16Sint:
        case MTLPixelFormatRG32Sint:
        case MTLPixelFormatRGBA8Sint:
        case MTLPixelFormatRGBA16Sint:
        case MTLPixelFormatRGBA32Sint:
            *kind = MetalFrameGraph::kSamplePlanesInt;
            *format = source;
            return true;
        case MTLPixelFormatB5G6R5Unorm:
        case MTLPixelFormatA1BGR5Unorm:
        case MTLPixelFormatABGR4Unorm:
        case MTLPixelFormatBGR5A1Unorm:
        case MTLPixelFormatRGB9E5Float:
        case MTLPixelFormatR8Unorm_sRGB:
        case MTLPixelFormatRG8Unorm_sRGB:
        case MTLPixelFormatRGBA8Unorm_sRGB:
        case MTLPixelFormatBGRA8Unorm_sRGB:
            *kind = MetalFrameGraph::kSamplePlanesFloat;
            *format = MTLPixelFormatRGBA32Float;
            return true;
        default:
            *kind = MetalFrameGraph::kSamplePlanesFloat;
            *format = source;
            return true;
    }
}

// The format without the sRGB decode of an sRGB colour format, else Invalid.
MTLPixelFormat linearFormatOf(MTLPixelFormat format) {
    switch (format) {
        case MTLPixelFormatR8Unorm_sRGB: return MTLPixelFormatR8Unorm;
        case MTLPixelFormatRG8Unorm_sRGB: return MTLPixelFormatRG8Unorm;
        case MTLPixelFormatRGBA8Unorm_sRGB: return MTLPixelFormatRGBA8Unorm;
        case MTLPixelFormatBGRA8Unorm_sRGB: return MTLPixelFormatBGRA8Unorm;
        default: return MTLPixelFormatInvalid;
    }
}

bool sameSwizzle(MTLTextureSwizzleChannels a, MTLTextureSwizzleChannels b) {
    return a.red == b.red && a.green == b.green && a.blue == b.blue &&
           a.alpha == b.alpha;
}

bool identitySwizzle(MTLTextureSwizzleChannels s) {
    return s.red == MTLTextureSwizzleRed && s.green == MTLTextureSwizzleGreen &&
           s.blue == MTLTextureSwizzleBlue && s.alpha == MTLTextureSwizzleAlpha;
}

// The image's write count: its own record's and, for a view of an emulated
// image with a record of its own, its storage's.
std::uint64_t writeCount(id<MTLTexture> storage) {
    std::uint64_t count = imageGeneration((__bridge const void*)storage);
    id<MTLTexture> root = storage;
    for (int depth = 0; root.parentTexture != nil && depth < 4; ++depth) {
        root = root.parentTexture;
    }
    if (root != storage) {
        count += imageGeneration((__bridge const void*)root);
    }
    return count;
}

// A two-dimensional multisample texture of `format` and `samples` for a
// sampler's slot (the shader reads none of its texels while a count is
// published): one per device, format and count, kept for the process.
id<MTLTexture> standInTexture(id<MTLDevice> device, MTLPixelFormat format,
                              NSUInteger samples) {
    static std::mutex* mutex = new std::mutex();
    static auto* textures =
        new std::map<std::tuple<const void*, NSUInteger, NSUInteger>,
                     id<MTLTexture>>();
    std::lock_guard<std::mutex> lock(*mutex);
    const auto key = std::make_tuple((__bridge const void*)device,
                                     static_cast<NSUInteger>(format), samples);
    auto it = textures->find(key);
    if (it != textures->end()) {
        return it->second;
    }
    MTLTextureDescriptor* descriptor = [[MTLTextureDescriptor alloc] init];
    descriptor.textureType = MTLTextureType2DMultisample;
    descriptor.pixelFormat = format;
    descriptor.width = 1;
    descriptor.height = 1;
    descriptor.sampleCount = samples;
    descriptor.storageMode = MTLStorageModePrivate;
    descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor];
    [descriptor release];
    if (texture != nil) {
        (*textures)[key] = texture;
    }
    return texture;
}

void reportUnreadable(const ImageLayout& layout, MTLPixelFormat format) {
    static std::atomic<bool> reported{false};
    if (!reported.exchange(true)) {
        std::fprintf(stderr,
                     "[AppGL] sample-count emulation: a shader reads a "
                     "multisample texture of %u samples whose pixel format "
                     "(%lu) has no sample copy; its texel fetches and size "
                     "queries are not defined\n",
                     layout.samples, static_cast<unsigned long>(format));
    }
}

AppGLSamplePlanesRecord* planesRecordOf(id<MTLTexture> storage) {
    AppGLSamplePlanesRecord* record =
        objc_getAssociatedObject(storage, &kSamplePlanesKey);
    if (record == nil) {
        record = [[AppGLSamplePlanesRecord alloc] init];
        objc_setAssociatedObject(storage, &kSamplePlanesKey, record,
                                 OBJC_ASSOCIATION_RETAIN);
        [record release];
    }
    return record;
}

// The texture the companion slot takes: the planes, or a view of them with
// the binding's swizzle and its sRGB form of the planes' pixel format.
id<MTLTexture> planesFor(AppGLSamplePlanesRecord* record, id<MTLTexture> bound) {
    id<MTLTexture> planes = record->planes;
    MTLPixelFormat format = planes.pixelFormat;
    if (bound.pixelFormat != planes.pixelFormat &&
        linearFormatOf(bound.pixelFormat) == planes.pixelFormat) {
        format = bound.pixelFormat;
    }
    const MTLTextureSwizzleChannels swizzle = bound.swizzle;
    if (format == planes.pixelFormat && identitySwizzle(swizzle)) {
        return planes;
    }
    if (record->view != nil && record->viewFormat == format &&
        sameSwizzle(record->viewSwizzle, swizzle)) {
        return record->view;
    }
    id<MTLTexture> view =
        [planes newTextureViewWithPixelFormat:format
                                  textureType:MTLTextureType2DArray
                                       levels:NSMakeRange(0, 1)
                                       slices:NSMakeRange(0, planes.arrayLength)
                                      swizzle:swizzle];
    if (view == nil) {
        return planes;
    }
    [record->view release];
    record->view = view;
    record->viewFormat = format;
    record->viewSwizzle = swizzle;
    return view;
}

}  // namespace

bool bindSampledImage(MetalFrameGraph& frameGraph, void* storageRaw,
                      void* boundRaw, bool arrayed, bool readsStencil,
                      SampledImageBinding* out) {
    if (out == nullptr) {
        return false;
    }
    *out = SampledImageBinding{};
    ImageLayout layout;
    if (storageRaw == nullptr || !imageLayout(storageRaw, &layout) ||
        layout.layers == 0 || layout.glLayers == 0) {
        return false;
    }
    id<MTLTexture> storage = (__bridge id<MTLTexture>)storageRaw;
    id<MTLTexture> bound =
        boundRaw != nullptr ? (__bridge id<MTLTexture>)boundRaw : storage;
    out->standIn = arrayed
        ? (__bridge void*)bound
        : (__bridge void*)standInTexture(storage.device, storage.pixelFormat,
                                         storage.sampleCount);

    int kind = 0;
    MTLPixelFormat planesFormat = MTLPixelFormatInvalid;
    if (readsStencil ||
        !planesFormatFor(storage.pixelFormat, &kind, &planesFormat)) {
        reportUnreadable(layout, storage.pixelFormat);
        return true;
    }
    AppGLSamplePlanesRecord* record = planesRecordOf(storage);
    if (record->planes == nil) {
        MTLTextureDescriptor* descriptor = [[MTLTextureDescriptor alloc] init];
        descriptor.textureType = MTLTextureType2DArray;
        descriptor.pixelFormat = planesFormat;
        descriptor.width = storage.width;
        descriptor.height = storage.height;
        descriptor.arrayLength =
            static_cast<NSUInteger>(layout.samples) * layout.glLayers;
        descriptor.storageMode = MTLStorageModePrivate;
        descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite |
                           MTLTextureUsagePixelFormatView;
        record->planes = [storage.device newTextureWithDescriptor:descriptor];
        [descriptor release];
        record->kind = kind;
        record->copied = false;
        if (record->planes == nil) {
            reportUnreadable(layout, storage.pixelFormat);
            return true;
        }
    }

    // A clear of the image still waiting for its pass is encoded now, and a
    // render pass still open on the image draws into it: what either writes
    // comes before this read.
    (void)frameGraph.materializePendingFboClearsForTexture(storageRaw);
    if (frameGraph.currentRenderEncoderTargetsTexture(storageRaw)) {
        noteImageWritten(storageRaw);
    }
    const std::uint64_t writes = writeCount(storage);
    if (!record->copied || record->writes != writes) {
        if (!frameGraph.encodeEmulatedSamplePlanes(
                storageRaw, (__bridge void*)record->planes, record->kind)) {
            reportUnreadable(layout, storage.pixelFormat);
            return true;
        }
        record->copied = true;
        record->writes = writes;
    }
    out->planes = (__bridge void*)planesFor(record, bound);
    out->samples = layout.samples;
    traceRoute("sampled-read", storageRaw, 0u, layout.layers * layout.glLayers);
    return true;
}

}  // namespace appgl::sample_emulation
