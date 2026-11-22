#include "FragmentShadingRateModule.h"
#include "RasterizationRateMap.h"

#include "../ExtensionContext.h"
#include "../ExtensionRegistry.h"
#include "../../caps/GLCapabilities.h"
#include "../../objects/GLObjectStore.h"
#include "../../state/GLStateTracker.h"
#include "../../runtime/AppGLFeatureFlags.h"
#include "../../../include/AppGL/extensions/fragment_shading_rate.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#import <Metal/Metal.h>

namespace appgl::extensions::fragment_shading_rate {
namespace {

bool gActive = false;

std::mutex& stateMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<const GLContext*, State>& contextStates() {
    static std::unordered_map<const GLContext*, State> states;
    return states;
}

State& stateForLocked(ExtensionContext& ctx) {
    return contextStates()[&ctx.context()];
}

bool envFlagEnabled(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') {
        return false;
    }
    return std::strcmp(value, "0") != 0 &&
           std::strcmp(value, "false") != 0 &&
           std::strcmp(value, "FALSE") != 0 &&
           std::strcmp(value, "no") != 0 &&
           std::strcmp(value, "NO") != 0;
}

bool primitiveForceAdvertiseForMeasurement() {
    return envFlagEnabled("APPGL_FSR_PRIMITIVE_FORCE_ADVERTISE");
}

bool primitiveShadingRatePipelineProbe(ExtensionContext& ctx) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)ctx.metalDevice();
    if (device == nil) {
        return false;
    }

    static std::mutex probeMutex;
    static std::unordered_map<std::uint64_t, bool> probeResults;
    static std::unordered_map<std::string, bool> probeResultsByName;
    std::uint64_t key = [device registryID];
    std::string nameKey;
    if (device.name != nil) {
        nameKey = [device.name UTF8String];
    }
    if (key == 0) {
        key = static_cast<std::uint64_t>(
            reinterpret_cast<std::uintptr_t>((__bridge const void*)device));
    }
    {
        std::lock_guard<std::mutex> lock(probeMutex);
        auto it = probeResults.find(key);
        if (it != probeResults.end()) {
            return it->second;
        }
        if (!nameKey.empty()) {
            auto byName = probeResultsByName.find(nameKey);
            if (byName != probeResultsByName.end()) {
                probeResults[key] = byName->second;
                return byName->second;
            }
        }
    }

    static NSString* kProbeSource =
        @"#include <metal_stdlib>\n"
         "using namespace metal;\n"
         "struct VSOut {\n"
         "    float4 position [[position]];\n"
         "    uint spv_ShadingRateEXT [[primitive_shading_rate]];\n"
         "};\n"
         "struct FSIn {\n"
         "    uint spv_ShadingRateEXT [[shading_rate]];\n"
         "};\n"
         "vertex VSOut vs(uint vertexID [[vertex_id]]) {\n"
         "    float2 pos[3] = { float2(-1.0, -1.0), float2(3.0, -1.0), float2(-1.0, 3.0) };\n"
         "    VSOut out;\n"
         "    out.position = float4(pos[vertexID], 0.0, 1.0);\n"
         "    out.spv_ShadingRateEXT = 5u;\n"
         "    return out;\n"
         "}\n"
         "fragment float4 fs(FSIn in [[stage_in]]) {\n"
         "    return float4(float(in.spv_ShadingRateEXT) / 255.0, 0.0, 0.0, 1.0);\n"
         "}\n";

    bool supported = false;
    @autoreleasepool {
        MTLCompileOptions* options = [MTLCompileOptions new];
        options.languageVersion = MTLLanguageVersion2_4;
        NSError* libraryError = nil;
        id<MTLLibrary> library = [device newLibraryWithSource:kProbeSource options:options error:&libraryError];
        if (library != nil) {
            MTLRenderPipelineDescriptor* desc = [MTLRenderPipelineDescriptor new];
            desc.vertexFunction = [library newFunctionWithName:@"vs"];
            desc.fragmentFunction = [library newFunctionWithName:@"fs"];
            desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            NSError* pipelineError = nil;
            id<MTLRenderPipelineState> pipeline = [device newRenderPipelineStateWithDescriptor:desc
                                                                                         error:&pipelineError];
            supported = pipeline != nil;
        }
    }

    std::lock_guard<std::mutex> lock(probeMutex);
    probeResults[key] = supported;
    if (!nameKey.empty()) {
        probeResultsByName[nameKey] = supported;
    }
    return supported;
}

const ExtensionModuleDescriptor kDescriptor = {
    "fragment_shading_rate",
    extensionString,
    isAvailable,
    initialize,
    shutdown,
    {},
    {
        currentDrawRate,
        getFragmentShadingRates,
        shadingRate,
        shadingRateCombinerOps,
        framebufferShadingRate,
        queryBoolean,
        queryInteger,
        queryInteger64,
        queryFloat,
        queryDouble,
        attachRenderPass
    }
};

struct Registrar {
    Registrar() {
        ExtensionRegistry::registerModule(kDescriptor);
        ExtensionRegistry::registerModule({
            "fragment_shading_rate_attachment",
            attachmentExtensionString,
            isAvailable,
            nullptr,
            nullptr,
            {},
            {}
        });
        ExtensionRegistry::registerModule({
            "fragment_shading_rate_primitive",
            primitiveExtensionString,
            isPrimitiveAvailable,
            nullptr,
            nullptr,
            {},
            {}
        });
        ExtensionRegistry::registerModule({
            "ovr_multiview",
            multiviewExtensionString,
            isAvailable,
            nullptr,
            nullptr,
            {},
            {}
        });
        // Requires GL_OVR_multiview, so it is offered exactly where that is.
        ExtensionRegistry::registerModule({
            "ovr_multiview2",
            multiview2ExtensionString,
            isMultiview2Available,
            nullptr,
            nullptr,
            {},
            {}
        });
    }
};

const Registrar kRegistrar;

struct Extent {
    unsigned width = 1;
    unsigned height = 1;
};

struct AttachmentState {
    bool enabled = false;
    GLuint texture = 0;
    GLint baseLayer = 0;
    GLsizei numLayers = 0;
    GLsizei texelWidth = 0;
    GLsizei texelHeight = 0;
};

std::unordered_map<const GLContext*, std::unordered_map<GLuint, AttachmentState>>& attachmentStates() {
    static std::unordered_map<const GLContext*, std::unordered_map<GLuint, AttachmentState>> states;
    return states;
}

Extent extentForRate(GLenum rate) {
    switch (rate) {
        case GL_SHADING_RATE_1X1_PIXELS_EXT: return {1, 1};
        case GL_SHADING_RATE_1X2_PIXELS_EXT: return {1, 2};
        case GL_SHADING_RATE_1X4_PIXELS_EXT: return {1, 4};
        case GL_SHADING_RATE_2X1_PIXELS_EXT: return {2, 1};
        case GL_SHADING_RATE_2X2_PIXELS_EXT: return {2, 2};
        case GL_SHADING_RATE_2X4_PIXELS_EXT: return {2, 4};
        case GL_SHADING_RATE_4X1_PIXELS_EXT: return {4, 1};
        case GL_SHADING_RATE_4X2_PIXELS_EXT: return {4, 2};
        case GL_SHADING_RATE_4X4_PIXELS_EXT: return {4, 4};
        default: return {1, 1};
    }
}

GLenum rateForExtent(Extent extent) {
    extent.width = std::clamp(extent.width, 1u, 4u);
    extent.height = std::clamp(extent.height, 1u, 4u);
    if (extent.width <= 1) {
        if (extent.height <= 1) return GL_SHADING_RATE_1X1_PIXELS_EXT;
        if (extent.height <= 2) return GL_SHADING_RATE_1X2_PIXELS_EXT;
        return GL_SHADING_RATE_1X4_PIXELS_EXT;
    }
    if (extent.width <= 2) {
        if (extent.height <= 1) return GL_SHADING_RATE_2X1_PIXELS_EXT;
        if (extent.height <= 2) return GL_SHADING_RATE_2X2_PIXELS_EXT;
        return GL_SHADING_RATE_2X4_PIXELS_EXT;
    }
    if (extent.height <= 1) return GL_SHADING_RATE_4X1_PIXELS_EXT;
    if (extent.height <= 2) return GL_SHADING_RATE_4X2_PIXELS_EXT;
    return GL_SHADING_RATE_4X4_PIXELS_EXT;
}

GLenum combineRates(GLenum first, GLenum second, GLenum op) {
    const Extent a = extentForRate(first);
    const Extent b = extentForRate(second);
    switch (op) {
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_EXT:
            return first;
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_EXT:
            return second;
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MIN_EXT:
            return rateForExtent({std::min(a.width, b.width), std::min(a.height, b.height)});
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MAX_EXT:
            return rateForExtent({std::max(a.width, b.width), std::max(a.height, b.height)});
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MUL_EXT:
            return rateForExtent({a.width * b.width, a.height * b.height});
        default:
            return first;
    }
}

// Views whose attachment rate the draw state carries (four bits each).
constexpr std::uint32_t kPackedAttachmentViews = 8;
// The most texels of one attachment layer read for a draw: an attachment for
// a framebuffer of the largest size, at the texel size of 256, has 64 x 64.
constexpr std::size_t kMaxReadAttachmentTexels = 64 * 64;

// The rate one layer of the attachment gives every pixel of the framebuffer
// (section 14.X.3), in the encoding of gl_ShadingRateEXT: the rate of its
// texels when they all hold the same one, read from the copy of the level the
// context keeps. 0, one pixel by one, when they differ (a rate of its own for
// each region of the framebuffer is not read), when the layer has more than
// kMaxReadAttachmentTexels texels, when the texture has no such layer, or when
// the copy does not hold the texels (the GPU wrote them since). A texel gives
// the size 2^((texel / 4) & 3) by 2^(texel & 3); a side above 4 is not
// allowed and is taken as 4.
std::uint32_t uniformAttachmentLayerRate(const GLTextureObject& texture, GLint layer) {
    const auto levelIt = texture.levels.find(0);
    if (levelIt == texture.levels.end()) {
        return 0;
    }
    const GLTextureImageLevel& image = levelIt->second;
    if (!image.defined || image.metalColorNewer || image.mipShadowEvicted) {
        return 0;
    }
    const std::size_t width = static_cast<std::size_t>(std::max<GLsizei>(image.desc.width, 1));
    const std::size_t height = static_cast<std::size_t>(std::max<GLsizei>(image.desc.height, 1));
    const GLint layers = texture.target == GL_TEXTURE_2D_ARRAY
        ? std::max<GLint>(std::max<GLint>(image.desc.depth, image.desc.layers), 1)
        : 1;
    const std::size_t texels = width * height;
    if (layer < 0 || layer >= layers || texels > kMaxReadAttachmentTexels) {
        return 0;
    }
    const std::size_t needed = texels * static_cast<std::size_t>(layers);
    const std::vector<std::uint8_t>* data = nullptr;
    if (image.nativeBpp == 1 && image.nativeData.size() >= needed) {
        data = &image.nativeData;
    } else if (image.rawUploadBpp == 1 && image.rawUploadData.size() >= needed) {
        data = &image.rawUploadData;
    }
    if (data == nullptr) {
        return 0;
    }
    const std::uint8_t* texel = data->data() + static_cast<std::size_t>(layer) * texels;
    for (std::size_t i = 1; i < texels; ++i) {
        if (texel[i] != texel[0]) {
            return 0;
        }
    }
    const std::uint32_t widthLog = std::min<std::uint32_t>((texel[0] >> 2u) & 3u, 2u);
    const std::uint32_t heightLog = std::min<std::uint32_t>(texel[0] & 3u, 2u);
    return (widthLog << 2u) | heightLog;
}

// The attachment rates of a framebuffer for each view, four bits a view.
// With OVR_multiview the texel comes from the layer gl_ViewID_OVR selects
// when the attachment has several; otherwise from its first layer.
std::uint32_t packedAttachmentRatesLocked(ExtensionContext& ctx, GLuint framebuffer) {
    if (framebuffer == 0) {
        return 0;
    }
    auto contextIt = attachmentStates().find(&ctx.context());
    if (contextIt == attachmentStates().end()) {
        return 0;
    }
    auto attachmentIt = contextIt->second.find(framebuffer);
    if (attachmentIt == contextIt->second.end() || !attachmentIt->second.enabled) {
        return 0;
    }
    const AttachmentState& attachment = attachmentIt->second;
    const GLTextureObject* texture = ctx.objects().textures().get(attachment.texture);
    if (texture == nullptr) {
        return 0;
    }
    std::uint32_t packed = 0;
    std::uint32_t lastRate = 0;
    for (std::uint32_t view = 0; view < kPackedAttachmentViews; ++view) {
        if (view == 0 || static_cast<GLsizei>(view) < attachment.numLayers) {
            lastRate = uniformAttachmentLayerRate(
                *texture, attachment.baseLayer + static_cast<GLint>(view));
        }
        packed |= lastRate << (4u * view);
    }
    return packed;
}

GLenum rateForPacked(std::uint32_t packed) {
    return rateForExtent({1u << ((packed >> 2u) & 3u), 1u << (packed & 3u)});
}

GLenum attachmentRateForFramebufferLocked(ExtensionContext& ctx, GLuint framebuffer) {
    return rateForPacked(packedAttachmentRatesLocked(ctx, framebuffer) & 15u);
}

}  // namespace

const char* extensionString() {
    return APPGL_EXTENSION_EXT_FRAGMENT_SHADING_RATE;
}

const char* attachmentExtensionString() {
    return APPGL_EXTENSION_EXT_FRAGMENT_SHADING_RATE_ATTACHMENT;
}

const char* primitiveExtensionString() {
    return APPGL_EXTENSION_EXT_FRAGMENT_SHADING_RATE_PRIMITIVE;
}

const char* multiviewExtensionString() {
    return APPGL_EXTENSION_OVR_MULTIVIEW;
}

const char* multiview2ExtensionString() {
    return APPGL_EXTENSION_OVR_MULTIVIEW2;
}

bool isAvailable(ExtensionContext& ctx) {
    return isRasterizationRateMapAvailable(ctx);
}

bool isPrimitiveAvailable(ExtensionContext& ctx) {
    return isAvailable(ctx) &&
           (primitiveShadingRatePipelineProbe(ctx) ||
            primitiveForceAdvertiseForMeasurement());
}

// GL_OVR_multiview2 only lifts shader-side restrictions: outputs other than
// gl_Position, and the fragment stage, may depend on gl_ViewID_OVR. The view
// index is computed per amplified instance in the vertex function and read
// back from the render-target array index in the fragment function, so every
// stage already sees it. Default on; the flag keeps de-advertisement
// measurable on the same binary.
bool isMultiview2Available(ExtensionContext& ctx) {
    static const bool enabled = feature_flags::resolveBooleanFlag(
        "advertise-ovr-multiview2",
        {},
        {"APPGL_ADVERTISE_OVR_MULTIVIEW2"},
        true).enabled;
    return enabled && isAvailable(ctx);
}

void initialize(ExtensionContext& ctx) {
    gActive = isAvailable(ctx);
}

void shutdown() {
    gActive = false;
}

bool isActive() {
    return gActive;
}

void destroyContext(ExtensionContext& ctx) {
    clearRasterizationRateMapCache(ctx);
    std::lock_guard<std::mutex> lock(stateMutex());
    contextStates().erase(&ctx.context());
    attachmentStates().erase(&ctx.context());
}

bool isFragmentShadingRateEnum(GLenum rate) {
    switch (rate) {
        case GL_SHADING_RATE_1X1_PIXELS_EXT:
        case GL_SHADING_RATE_1X2_PIXELS_EXT:
        case GL_SHADING_RATE_1X4_PIXELS_EXT:
        case GL_SHADING_RATE_2X1_PIXELS_EXT:
        case GL_SHADING_RATE_2X2_PIXELS_EXT:
        case GL_SHADING_RATE_2X4_PIXELS_EXT:
        case GL_SHADING_RATE_4X1_PIXELS_EXT:
        case GL_SHADING_RATE_4X2_PIXELS_EXT:
        case GL_SHADING_RATE_4X4_PIXELS_EXT:
            return true;
        default:
            return false;
    }
}

bool isFragmentShadingRateCombinerOp(GLenum op) {
    switch (op) {
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_EXT:
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_EXT:
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MIN_EXT:
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MAX_EXT:
        case GL_FRAGMENT_SHADING_RATE_COMBINER_OP_MUL_EXT:
            return true;
        default:
            return false;
    }
}

bool isTrivialFragmentShadingRateCombinerOp(GLenum op) {
    return op == GL_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_EXT
        || op == GL_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_EXT;
}

State currentState(ExtensionContext& ctx) {
    std::lock_guard<std::mutex> lock(stateMutex());
    return stateForLocked(ctx);
}

GLenum currentDrawRate(ExtensionContext& ctx) {
    const GLuint framebuffer = ctx.state().boundDrawFramebuffer();
    std::lock_guard<std::mutex> lock(stateMutex());
    const State& state = stateForLocked(ctx);
    const GLenum primitiveRate = GL_SHADING_RATE_1X1_PIXELS_EXT;
    const GLenum attachmentRate = attachmentRateForFramebufferLocked(ctx, framebuffer);
    const GLenum primitiveCombined = combineRates(state.rate, primitiveRate, state.combinerOp0);
    return combineRates(primitiveCombined, attachmentRate, state.combinerOp1);
}

void setDrawRate(ExtensionContext& ctx, GLenum rate) {
    std::lock_guard<std::mutex> lock(stateMutex());
    stateForLocked(ctx).rate = rate;
}

void setCombinerOps(ExtensionContext& ctx, GLenum combinerOp0, GLenum combinerOp1) {
    std::lock_guard<std::mutex> lock(stateMutex());
    State& state = stateForLocked(ctx);
    state.combinerOp0 = combinerOp0;
    state.combinerOp1 = combinerOp1;
}

void setFramebufferAttachment(ExtensionContext& ctx,
                              GLuint framebuffer,
                              GLuint texture,
                              GLint baseLayer,
                              GLsizei numLayers,
                              GLsizei texelWidth,
                              GLsizei texelHeight) {
    std::lock_guard<std::mutex> lock(stateMutex());
    AttachmentState& state = attachmentStates()[&ctx.context()][framebuffer];
    state.enabled = true;
    state.texture = texture;
    state.baseLayer = baseLayer;
    state.numLayers = numLayers;
    state.texelWidth = texelWidth;
    state.texelHeight = texelHeight;
}

void clearFramebufferAttachment(ExtensionContext& ctx, GLuint framebuffer) {
    std::lock_guard<std::mutex> lock(stateMutex());
    auto contextIt = attachmentStates().find(&ctx.context());
    if (contextIt != attachmentStates().end()) {
        contextIt->second.erase(framebuffer);
    }
}

GLsizei maxAttachmentLayers(ExtensionContext& ctx) {
    GLint views = 1;
    if (!ctx.capabilities().queryInteger(GL_MAX_VIEWS_OVR, &views)) {
        views = 1;
    }
    return std::clamp<GLsizei>(views, 1, static_cast<GLsizei>(kPackedAttachmentViews));
}

std::uint32_t attachmentRatesForDrawFramebuffer(ExtensionContext& ctx) {
    const GLuint framebuffer = ctx.state().boundDrawFramebuffer();
    std::lock_guard<std::mutex> lock(stateMutex());
    return packedAttachmentRatesLocked(ctx, framebuffer);
}

namespace {

bool isQueryPname(GLenum pname) {
    switch (pname) {
        case GL_SHADING_RATE_EXT:
        case GL_MIN_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_WIDTH_EXT:
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_WIDTH_EXT:
        case GL_MIN_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_HEIGHT_EXT:
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_HEIGHT_EXT:
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_ASPECT_RATIO_EXT:
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_LAYERS_EXT:
        case GL_FRAGMENT_SHADING_RATE_WITH_SHADER_DEPTH_STENCIL_WRITES_SUPPORTED_EXT:
        case GL_FRAGMENT_SHADING_RATE_WITH_SAMPLE_MASK_SUPPORTED_EXT:
        case GL_FRAGMENT_SHADING_RATE_ATTACHMENT_WITH_DEFAULT_FRAMEBUFFER_SUPPORTED_EXT:
        case GL_FRAGMENT_SHADING_RATE_NON_TRIVIAL_COMBINERS_SUPPORTED_EXT:
        case GL_FRAGMENT_SHADING_RATE_PRIMITIVE_RATE_WITH_MULTI_VIEWPORT_SUPPORTED_EXT:
            return true;
        default:
            return false;
    }
}

GLint64 integerQueryValue(ExtensionContext& ctx, GLenum pname) {
    switch (pname) {
        case GL_SHADING_RATE_EXT:
            return static_cast<GLint64>(currentState(ctx).rate);
        case GL_MIN_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_WIDTH_EXT:
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_WIDTH_EXT:
        case GL_MIN_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_HEIGHT_EXT:
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_HEIGHT_EXT:
            return 256;
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_TEXEL_ASPECT_RATIO_EXT:
            return 1;
        case GL_MAX_FRAGMENT_SHADING_RATE_ATTACHMENT_LAYERS_EXT:
            return maxAttachmentLayers(ctx);
        case GL_FRAGMENT_SHADING_RATE_NON_TRIVIAL_COMBINERS_SUPPORTED_EXT:
            return 1;
        default:
            return 0;
    }
}

}  // namespace

bool queryBoolean(ExtensionContext& ctx, GLenum pname, GLboolean* data, bool& handled) {
    handled = isQueryPname(pname);
    if (!handled) {
        return true;
    }
    if (data != nullptr) {
        *data = integerQueryValue(ctx, pname) != 0 ? GL_TRUE : GL_FALSE;
    }
    return true;
}

bool queryInteger(ExtensionContext& ctx, GLenum pname, GLint* data, bool& handled) {
    handled = isQueryPname(pname);
    if (!handled) {
        return true;
    }
    if (data != nullptr) {
        *data = static_cast<GLint>(integerQueryValue(ctx, pname));
    }
    return true;
}

bool queryInteger64(ExtensionContext& ctx, GLenum pname, GLint64* data, bool& handled) {
    handled = isQueryPname(pname);
    if (!handled) {
        return true;
    }
    if (data != nullptr) {
        *data = integerQueryValue(ctx, pname);
    }
    return true;
}

bool queryFloat(ExtensionContext& ctx, GLenum pname, GLfloat* data, bool& handled) {
    handled = isQueryPname(pname);
    if (!handled) {
        return true;
    }
    if (data != nullptr) {
        *data = static_cast<GLfloat>(integerQueryValue(ctx, pname));
    }
    return true;
}

bool queryDouble(ExtensionContext& ctx, GLenum pname, GLdouble* data, bool& handled) {
    handled = isQueryPname(pname);
    if (!handled) {
        return true;
    }
    if (data != nullptr) {
        *data = static_cast<GLdouble>(integerQueryValue(ctx, pname));
    }
    return true;
}

}  // namespace appgl::extensions::fragment_shading_rate
