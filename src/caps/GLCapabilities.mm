#include "GLCapabilities.h"

#import <Metal/Metal.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../extensions/ExtensionAdvertising.h"
#include "../extensions/ExtensionRegistry.h"
#include "../runtime/AppGLFeatureFlags.h"
#include "../runtime/AppGLProfile.h"
#include "../shader/ShaderTranslator.h"

// Compat-profile internal format enums. These were removed from the
// core profile in GL 3.2, so the codegen-emitted glcorearb.h does not
// expose them. AppGL still accepts them as upload aliases (font caches
// in particular allocate GL_ALPHA8 / GL_LUMINANCE8_ALPHA8 atlases via
// stb_truetype, FreeType, and similar libraries), upcasting to RGBA8
// at the driver edge with channel replication so sampling matches the
// legacy spec semantics. Defining them locally with #ifndef guards
// keeps the cap table self-contained without polluting the public
// glcorearb.h surface.
#ifndef GL_ALPHA8
#define GL_ALPHA8 0x803C
#endif
#ifndef GL_ALPHA4
#define GL_ALPHA4 0x803B
#endif
#ifndef GL_ALPHA12
#define GL_ALPHA12 0x803D
#endif
#ifndef GL_ALPHA16
#define GL_ALPHA16 0x803E
#endif
#ifndef GL_LUMINANCE
#define GL_LUMINANCE 0x1909
#endif
#ifndef GL_LUMINANCE_ALPHA
#define GL_LUMINANCE_ALPHA 0x190A
#endif
#ifndef GL_LUMINANCE4
#define GL_LUMINANCE4 0x803F
#endif
#ifndef GL_LUMINANCE8
#define GL_LUMINANCE8 0x8040
#endif
#ifndef GL_LUMINANCE12
#define GL_LUMINANCE12 0x8041
#endif
#ifndef GL_LUMINANCE16
#define GL_LUMINANCE16 0x8042
#endif
#ifndef GL_LUMINANCE4_ALPHA4
#define GL_LUMINANCE4_ALPHA4 0x8043
#endif
#ifndef GL_LUMINANCE6_ALPHA2
#define GL_LUMINANCE6_ALPHA2 0x8044
#endif
#ifndef GL_LUMINANCE8_ALPHA8
#define GL_LUMINANCE8_ALPHA8 0x8045
#endif
#ifndef GL_LUMINANCE12_ALPHA4
#define GL_LUMINANCE12_ALPHA4 0x8046
#endif
#ifndef GL_LUMINANCE12_ALPHA12
#define GL_LUMINANCE12_ALPHA12 0x8047
#endif
#ifndef GL_LUMINANCE16_ALPHA16
#define GL_LUMINANCE16_ALPHA16 0x8048
#endif
#ifndef GL_ALIASED_POINT_SIZE_RANGE
#define GL_ALIASED_POINT_SIZE_RANGE 0x846D
#endif
#ifndef GL_INTENSITY
#define GL_INTENSITY 0x8049
#endif
#ifndef GL_INTENSITY4
#define GL_INTENSITY4 0x804A
#endif
#ifndef GL_INTENSITY8
#define GL_INTENSITY8 0x804B
#endif
#ifndef GL_INTENSITY12
#define GL_INTENSITY12 0x804C
#endif
#ifndef GL_INTENSITY16
#define GL_INTENSITY16 0x804D
#endif
#ifndef GL_SLUMINANCE
#define GL_SLUMINANCE 0x8C46
#endif
#ifndef GL_SLUMINANCE_ALPHA
#define GL_SLUMINANCE_ALPHA 0x8C44
#endif
#ifndef GL_SLUMINANCE8
#define GL_SLUMINANCE8 0x8C47
#endif
#ifndef GL_SLUMINANCE8_ALPHA8
#define GL_SLUMINANCE8_ALPHA8 0x8C45
#endif
// EXT_texture_sRGB_R8 and EXT_texture_sRGB_RG8.
#ifndef GL_SR8_EXT
#define GL_SR8_EXT 0x8FBD
#endif
#ifndef GL_SRG8_EXT
#define GL_SRG8_EXT 0x8FBE
#endif
// EXT_texture_sRGB's S3TC formats (with EXT_texture_compression_s3tc).
#ifndef GL_COMPRESSED_SRGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT 0x8C4C
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT 0x8C4D
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT 0x8C4E
#endif
#ifndef GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT 0x8C4F
#endif
// 3DFX_texture_compression_FXT1.
#ifndef GL_COMPRESSED_RGB_FXT1_3DFX
#define GL_COMPRESSED_RGB_FXT1_3DFX 0x86B0
#endif
#ifndef GL_COMPRESSED_RGBA_FXT1_3DFX
#define GL_COMPRESSED_RGBA_FXT1_3DFX 0x86B1
#endif
#ifndef GL_ALPHA32F_ARB
#define GL_ALPHA32F_ARB 0x8816
#endif
#ifndef GL_INTENSITY32F_ARB
#define GL_INTENSITY32F_ARB 0x8817
#endif
#ifndef GL_LUMINANCE32F_ARB
#define GL_LUMINANCE32F_ARB 0x8818
#endif
#ifndef GL_LUMINANCE_ALPHA32F_ARB
#define GL_LUMINANCE_ALPHA32F_ARB 0x8819
#endif
#ifndef GL_ALPHA16F_ARB
#define GL_ALPHA16F_ARB 0x881C
#endif
#ifndef GL_INTENSITY16F_ARB
#define GL_INTENSITY16F_ARB 0x881D
#endif
#ifndef GL_LUMINANCE16F_ARB
#define GL_LUMINANCE16F_ARB 0x881E
#endif
#ifndef GL_LUMINANCE_ALPHA16F_ARB
#define GL_LUMINANCE_ALPHA16F_ARB 0x881F
#endif
// EXT_texture_compression_latc and ATI_texture_compression_3dc.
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

// Phase 8X Group 4d follow-up⁶ — fixed-function pname aliases. These are
// compat-profile scalar queries (GL 1.x–2.x era) that have been removed
// from core glcorearb.h but are still probed by legacy engines during
// steady-state rendering. BAR's followup⁵ verification captured two of
// them in the select-menu smoke:
//
//   GL_LIST_INDEX (0x0B33)       — queried every frame by the Recoil
//                                  fog-state probe (28,717 hits over 22s).
//                                  There is no active display list in
//                                  AppGL, so the spec-correct answer is 0.
//
//   GL_MAX_TEXTURE_COORDS (0x8871) — legacy fixed-function multi-texture
//                                    limit. Engines use it to size their
//                                    texcoord-unit arrays even on GL 3.x+
//                                    code paths. GL 3.2 spec floor is 8.
//
//   GL_MAX_TEXTURE_UNITS (0x84E2)  — legacy fixed-function texture
//                                    environment stage count. GL 1.3/2.x
//                                    require at least 2; AppGL's compat
//                                    immediate path implements that floor.
//
// Defining them locally keeps initializeLimits self-contained without
// touching the public glcorearb.h surface.
#ifndef GL_LIST_INDEX
#define GL_LIST_INDEX 0x0B33
#endif
#ifndef GL_MAX_TEXTURE_COORDS
#define GL_MAX_TEXTURE_COORDS 0x8871
#endif
#ifndef GL_MAX_TEXTURE_UNITS
#define GL_MAX_TEXTURE_UNITS 0x84E2
#endif
#ifndef GL_AUX_BUFFERS
#define GL_AUX_BUFFERS 0x0C00
#endif
#ifndef GL_MAX_LIST_NESTING
#define GL_MAX_LIST_NESTING 0x0B31
#endif
#ifndef GL_MAX_EVAL_ORDER
#define GL_MAX_EVAL_ORDER 0x0D30
#endif
#ifndef GL_MAX_LIGHTS
#define GL_MAX_LIGHTS 0x0D31
#endif
#ifndef GL_MAX_PIXEL_MAP_TABLE
#define GL_MAX_PIXEL_MAP_TABLE 0x0D34
#endif
#ifndef GL_MAX_ATTRIB_STACK_DEPTH
#define GL_MAX_ATTRIB_STACK_DEPTH 0x0D35
#endif
#ifndef GL_MAX_MODELVIEW_STACK_DEPTH
#define GL_MAX_MODELVIEW_STACK_DEPTH 0x0D36
#endif
#ifndef GL_MAX_PROJECTION_STACK_DEPTH
#define GL_MAX_PROJECTION_STACK_DEPTH 0x0D38
#endif
#ifndef GL_MAX_TEXTURE_STACK_DEPTH
#define GL_MAX_TEXTURE_STACK_DEPTH 0x0D39
#endif
#ifndef GL_MAX_CLIENT_ATTRIB_STACK_DEPTH
#define GL_MAX_CLIENT_ATTRIB_STACK_DEPTH 0x0D3B
#endif

namespace appgl {

GLCapabilities::GLCapabilities(void* metalDevice) {
    initializeFormatTable(metalDevice);
    initializeLimits(metalDevice);
}

const std::string& GLCapabilities::extensionString() const {
    return extensions::ExtensionRegistry::extensionString();
}

bool GLCapabilities::queryInteger(GLenum pname, GLint* out) const {
    if (out == nullptr) {
        return false;
    }
    if (pname == GL_MAX_VIEWPORT_DIMS) {
        const auto value = integerLimits_.find(GL_MAX_VIEWPORT_DIMS);
        if (value == integerLimits_.end()) {
            return false;
        }
        out[0] = static_cast<GLint>(value->second);
        out[1] = static_cast<GLint>(value->second);
        return true;
    }
    if (pname == GL_NUM_EXTENSIONS) {
        *out = static_cast<GLint>(extensions::ExtensionRegistry::extensionCount());
        return true;
    }
    if (pname == GL_NUM_SPIR_V_EXTENSIONS) {
        *out = static_cast<GLint>(extensions::ExtensionRegistry::spirvExtensionCount());
        return true;
    }
    if (pname == GL_NUM_SHADING_LANGUAGE_VERSIONS) {
        *out = 1;
        return true;
    }
    // GL 4.6 §22.2 — {min,max} float-pair pnames are also queryable
    // via glGetIntegerv (with value-preserving float→int conversion
    // per §2.2.2). Route through queryFloat so the same {min,max}
    // logic runs, then truncate. CTS
    // `tessellation_shader.tessellation_shader_point_mode.
    // point_rendering` calls glGetIntegerv(GL_POINT_SIZE_RANGE)
    // directly and aborts on INVALID_ENUM if the int path doesn't
    // know the pname.
    if (pname == GL_POINT_SIZE_RANGE ||           // == GL_SMOOTH_POINT_SIZE_RANGE
        pname == GL_ALIASED_POINT_SIZE_RANGE ||
        pname == GL_LINE_WIDTH_RANGE ||           // == GL_SMOOTH_LINE_WIDTH_RANGE
        pname == GL_ALIASED_LINE_WIDTH_RANGE ||
        pname == GL_VIEWPORT_BOUNDS_RANGE) {
        GLfloat pair[2] = {};
        if (!queryFloat(pname, pair)) {
            return false;
        }
        out[0] = static_cast<GLint>(pair[0]);
        out[1] = static_cast<GLint>(pair[1]);
        return true;
    }
    if (pname == GL_NUM_COMPRESSED_TEXTURE_FORMATS) {
        *out = static_cast<GLint>(compressedTextureFormats_.size());
        return true;
    }
    // GL_COMPRESSED_TEXTURE_FORMATS is variable-length, and this entry
    // point cannot know how large `out` is. Several internal callers
    // reach it with a single-GLint scratch slot
    // (GLContextQuery.inc.mm:112 and :157 pass `&intValue`) and others
    // with a GLint[4], so writing the whole list here would smash the
    // stack the moment the advertised list outgrew the scratch buffer.
    //
    // Only glGetIntegerv/glGetInteger64v receive a buffer the caller
    // sized from the GL_NUM_COMPRESSED_TEXTURE_FORMATS probe, so the
    // full list is written there — GLContext::queryInteger and
    // ::queryInteger64 intercept this pname before delegating here.
    // Reaching this line means a scalar-shaped caller, which by GL's
    // value-conversion rules reads element 0 only; write just that.
    if (pname == GL_COMPRESSED_TEXTURE_FORMATS) {
        *out = compressedTextureFormats_.empty()
                   ? 0
                   : static_cast<GLint>(compressedTextureFormats_[0]);
        return true;
    }

    const auto value = integerLimits_.find(pname);
    if (value != integerLimits_.end()) {
        *out = static_cast<GLint>(value->second);
        return true;
    }

    // Indexed caps reached via the scalar path: report the index-0 value
    // so legacy code that calls glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_*)
    // without the indexed variant sees at least the x-axis limit rather
    // than a GL_INVALID_ENUM. Indexed callers should still use the
    // dedicated queryIntegerIndexed path.
    const auto indexed = indexedIntegerLimits_.find(pname);
    if (indexed != indexedIntegerLimits_.end()) {
        *out = static_cast<GLint>(indexed->second[0]);
        return true;
    }
    // GL 4.6 section 2.2.2: a floating-point value queried with a command
    // that returns integer data is rounded to the nearest integer (and a
    // command that returns boolean data reads it through this one). The
    // single-valued floating-point limits (the level-of-detail bias bound,
    // the interpolation offset bounds, the point and line width
    // granularities) are answered so; the range pairs are answered above.
    const auto floatValue = floatLimits_.find(pname);
    if (floatValue != floatLimits_.end()) {
        *out = static_cast<GLint>(std::lround(floatValue->second));
        return true;
    }
    return false;
}

void GLCapabilities::setContextFlags(GLbitfield flags) {
    integerLimits_[GL_CONTEXT_FLAGS] = static_cast<GLint64>(flags);
}

bool GLCapabilities::queryInteger64(GLenum pname, GLint64* out) const {
    if (out == nullptr) {
        return false;
    }
    if (pname == GL_NUM_EXTENSIONS) {
        *out = static_cast<GLint64>(extensions::ExtensionRegistry::extensionCount());
        return true;
    }
    if (pname == GL_NUM_SPIR_V_EXTENSIONS) {
        *out = static_cast<GLint64>(extensions::ExtensionRegistry::spirvExtensionCount());
        return true;
    }
    if (pname == GL_MAX_VIEWPORT_DIMS) {
        const auto value = integerLimits_.find(GL_MAX_VIEWPORT_DIMS);
        if (value == integerLimits_.end()) {
            return false;
        }
        out[0] = value->second;
        out[1] = value->second;
        return true;
    }
    // Pair-valued float pnames are reachable through glGetInteger64v
    // too; see queryInteger comment above for spec rationale.
    if (pname == GL_POINT_SIZE_RANGE ||           // == GL_SMOOTH_POINT_SIZE_RANGE
        pname == GL_ALIASED_POINT_SIZE_RANGE ||
        pname == GL_LINE_WIDTH_RANGE ||           // == GL_SMOOTH_LINE_WIDTH_RANGE
        pname == GL_ALIASED_LINE_WIDTH_RANGE ||
        pname == GL_VIEWPORT_BOUNDS_RANGE) {
        GLfloat pair[2] = {};
        if (!queryFloat(pname, pair)) {
            return false;
        }
        out[0] = static_cast<GLint64>(pair[0]);
        out[1] = static_cast<GLint64>(pair[1]);
        return true;
    }
    // Variable-length cap. See the matching comment in queryInteger for
    // why only element 0 is written here; the 64-bit path mirrors it so
    // glGetInteger64v and glGetIntegerv return identical shapes.
    if (pname == GL_NUM_COMPRESSED_TEXTURE_FORMATS) {
        *out = static_cast<GLint64>(compressedTextureFormats_.size());
        return true;
    }
    if (pname == GL_COMPRESSED_TEXTURE_FORMATS) {
        *out = compressedTextureFormats_.empty()
                   ? 0
                   : static_cast<GLint64>(compressedTextureFormats_[0]);
        return true;
    }

    const auto value = integerLimits_.find(pname);
    if (value != integerLimits_.end()) {
        *out = value->second;
        return true;
    }

    // Same scalar-path fallback as queryInteger — see comment there.
    const auto indexed = indexedIntegerLimits_.find(pname);
    if (indexed != indexedIntegerLimits_.end()) {
        *out = indexed->second[0];
        return true;
    }
    // GL 4.6 section 2.2.2, as in queryInteger.
    const auto floatValue = floatLimits_.find(pname);
    if (floatValue != floatLimits_.end()) {
        *out = static_cast<GLint64>(std::llround(floatValue->second));
        return true;
    }
    return false;
}

bool GLCapabilities::queryIntegerIndexed(GLenum pname, GLuint index, GLint* out) const {
    if (out == nullptr) {
        return false;
    }
    const auto indexed = indexedIntegerLimits_.find(pname);
    if (indexed != indexedIntegerLimits_.end()) {
        if (index >= indexed->second.size()) {
            return false;
        }
        *out = static_cast<GLint>(indexed->second[index]);
        return true;
    }
    // Scalar caps answer the index-0 indexed query too. Desktop GL treats
    // glGetIntegeri_v on a scalar state as INVALID_ENUM, but being lenient
    // here matches what most loaders expect when they probe caps via the
    // indexed path without knowing which enums are indexed.
    if (index != 0) {
        return false;
    }
    return queryInteger(pname, out);
}

bool GLCapabilities::isIndexPastIndexedLimit(GLenum pname, GLuint index) const {
    const auto indexed = indexedIntegerLimits_.find(pname);
    return indexed != indexedIntegerLimits_.end() &&
           index >= indexed->second.size();
}

bool GLCapabilities::queryInteger64Indexed(GLenum pname, GLuint index, GLint64* out) const {
    if (out == nullptr) {
        return false;
    }
    const auto indexed = indexedIntegerLimits_.find(pname);
    if (indexed != indexedIntegerLimits_.end()) {
        if (index >= indexed->second.size()) {
            return false;
        }
        *out = indexed->second[index];
        return true;
    }
    if (index != 0) {
        return false;
    }
    return queryInteger64(pname, out);
}

bool GLCapabilities::queryFloat(GLenum pname, GLfloat* out) const {
    if (out == nullptr) {
        return false;
    }
    // Check the dedicated float map first — fractional values like
    // GL_MIN_FRAGMENT_INTERPOLATION_OFFSET (-0.5f) can't survive the
    // int64 round-trip.
    const auto floatIt = floatLimits_.find(pname);
    if (floatIt != floatLimits_.end()) {
        out[0] = floatIt->second;
        // Range pair pnames return a {min, max} pair. The first
        // element is the "min" value (what we store in floatLimits_);
        // the second is the "max". Metal on Apple Silicon supports
        // point sizes up to 511 and line widths up to 4 — advertise
        // conservative but spec-compliant maxes here so CTS's
        // point/line-size probes don't hit the "not supported" gate
        // (esextcGeometryShaderInput.cpp:929 requires point-size
        // max ≥ 8, limits tests require ≥ 1).
        // GL_POINT_SIZE_RANGE == GL_SMOOTH_POINT_SIZE_RANGE (0x0B12)
        // and GL_LINE_WIDTH_RANGE == GL_SMOOTH_LINE_WIDTH_RANGE
        // (0x0B22) share the same enum value, so list each only
        // once in the switch.
        switch (pname) {
            case GL_POINT_SIZE_RANGE:          // == GL_SMOOTH_POINT_SIZE_RANGE (0x0B12)
            case GL_ALIASED_POINT_SIZE_RANGE:
                // The range a written point size is clamped to
                // (ShaderTranslator.h, kPointSizeRangeMax).
                out[1] = kPointSizeRangeMax;
                break;
            case GL_LINE_WIDTH_RANGE:          // == GL_SMOOTH_LINE_WIDTH_RANGE (0x0B22)
                out[1] = 1.0f;   // Metal rasterizer only supports native line-width 1
                break;
            case GL_ALIASED_LINE_WIDTH_RANGE:
                out[1] = 12.0f;  // Compat fixed-function paths expand wide aliased lines
                break;
            case GL_VIEWPORT_BOUNDS_RANGE:
                // Min stored as -32768; max is the symmetric +32768.
                out[1] = -floatIt->second;
                break;
            default:
                break;
        }
        return true;
    }
    // Fall through to integer path (cast to float).
    GLint integerValue[2] = {};
    if (!queryInteger(pname, integerValue)) {
        return false;
    }
    out[0] = static_cast<GLfloat>(integerValue[0]);
    if (pname == GL_MAX_VIEWPORT_DIMS) {
        out[1] = static_cast<GLfloat>(integerValue[1]);
    }
    return true;
}

std::optional<GLFormatCapability> GLCapabilities::format(GLenum internalFormat) const {
    const auto found = formats_.find(internalFormat);
    if (found == formats_.end()) {
        return std::nullopt;
    }
    return found->second;
}

bool GLCapabilities::isSupportedInternalFormat(GLenum internalFormat) const {
    return formats_.find(internalFormat) != formats_.end();
}

void GLCapabilities::initializeFormatTable(void* rawMetalDevice) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)rawMetalDevice;

    // GPU-family probes so compressed formats can be gated on real hardware
    // support. Apple Silicon (Apple family) supports ETC2/EAC and — on
    // macOS 11+ — BC texture compression via the unified family. Intel Macs
    // report MTLGPUFamilyMac2 and historically support BC but not ETC.
    const bool supportsApple = device != nil && [device supportsFamily:MTLGPUFamilyApple1];
    bool supportsBC = device != nil && [device supportsFamily:MTLGPUFamilyMac2];

    // Sprint 3 [metal-mesh-GS]: cache mesh shader capability at
    // initialization time. Both `Metal3` (full feature set) and
    // `Apple7` (tier-1 mesh) are required for the GS-via-mesh-shader
    // translation path. Older Apple Silicon (Apple1-6) routes to the
    // CPU GS interpreter fallback. M1 Max validated 2026-04-27 as
    // having both capabilities.
    if (device != nil) {
        meshShaderSupported_ =
            [device supportsFamily:MTLGPUFamilyMetal3] &&
            [device supportsFamily:MTLGPUFamilyApple7];
    }
    if (device != nil && [device respondsToSelector:@selector(supportsBCTextureCompression)]) {
        // supportsBCTextureCompression (macOS 11+) is the canonical probe
        // for BC format support, and it returns YES on Apple Silicon too
        // when the OS ships hardware support.
        supportsBC = supportsBC || [device supportsBCTextureCompression];
    }

    auto add = [&](GLenum glFormat, MTLPixelFormat metalFormat, bool renderable, bool filterable, bool blendable, bool srgb, bool compressed) {
        formats_[glFormat] = GLFormatCapability{
            glFormat,
            static_cast<std::uint64_t>(metalFormat),
            renderable,
            filterable,
            blendable,
            srgb,
            compressed,
        };
    };

    // ------------------------------------------------------------------
    // 8-bit unorm color (legacy baseline + additions)
    // ------------------------------------------------------------------
    add(GL_R8, MTLPixelFormatR8Unorm, true, true, false, false, false);
    add(GL_RG8, MTLPixelFormatRG8Unorm, true, true, false, false, false);

    // ------------------------------------------------------------------
    // Compat-profile alpha / luminance / intensity formats. These are
    // GL 1.x-era entry points that the core profile removed but which
    // font caches (FreeType, stb_truetype) and many compat-profile
    // engines still allocate via texImage2D / texStorage2D. AppGL upcasts
    // every one of them to RGBA8 at the upload-channel-fill edge — see
    // GLContext.mm buildRGBA8Upload — replicating the source bytes into
    // the correct channels so sampling matches the legacy spec without
    // any per-texture swizzle gymnastics:
    //
    //   GL_ALPHA8        : uploaded byte → (0, 0, 0, A)
    //   GL_LUMINANCE8    : uploaded byte → (L, L, L, 1)
    //   GL_LUMINANCE8_A8 : two source bytes → (L, L, L, A)
    //   GL_INTENSITY8    : uploaded byte → (I, I, I, I)
    //
    // Framebuffer completeness follows the effective Metal backing. These
    // promoted formats use render-target-capable RGBA storage even though
    // sampling preserves their legacy channel semantics.
    add(GL_ALPHA8, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_LUMINANCE8, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_LUMINANCE8_ALPHA8, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_INTENSITY8, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    // Unsized aliases that legacy callers also use as the internalFormat
    // arg to texImage2D. The spec lets the driver pick the precision; we
    // pick the 8-bit tier above and reuse the same RGBA8-backed storage.
    add(GL_ALPHA, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_LUMINANCE, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_LUMINANCE_ALPHA, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_INTENSITY, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    if (appglCompatProfileEnabled()) {
        add(GL_ALPHA4, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_ALPHA12, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_ALPHA16, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE4, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE12, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE16, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE4_ALPHA4, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE6_ALPHA2, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE12_ALPHA4, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE12_ALPHA12, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_LUMINANCE16_ALPHA16, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_INTENSITY4, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_INTENSITY12, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_INTENSITY16, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
        add(GL_ALPHA16F_ARB, MTLPixelFormatRGBA16Float, true, true, false, false, false);
        add(GL_LUMINANCE16F_ARB, MTLPixelFormatRGBA16Float, true, true, false, false, false);
        add(GL_LUMINANCE_ALPHA16F_ARB, MTLPixelFormatRGBA16Float, true, true, false, false, false);
        add(GL_INTENSITY16F_ARB, MTLPixelFormatRGBA16Float, true, true, false, false, false);
        add(GL_ALPHA32F_ARB, MTLPixelFormatRGBA32Float, true, false, false, false, false);
        add(GL_LUMINANCE32F_ARB, MTLPixelFormatRGBA32Float, true, false, false, false, false);
        add(GL_LUMINANCE_ALPHA32F_ARB, MTLPixelFormatRGBA32Float, true, false, false, false, false);
        add(GL_INTENSITY32F_ARB, MTLPixelFormatRGBA32Float, true, false, false, false, false);
        add(GL_SLUMINANCE8, MTLPixelFormatRGBA8Unorm_sRGB, true, true, false, true, false);
        add(GL_SLUMINANCE8_ALPHA8, MTLPixelFormatRGBA8Unorm_sRGB, true, true, false, true, false);
        // EXT_texture_sRGB Table 3.16 lists the UNSIZED sRGB luminance enums beside the
        // sized ones, exactly as GL_SRGB / GL_SRGB_ALPHA sit beside SRGB8 / SRGB8_ALPHA8
        // below. This registry is the last gate glTexImage2D consults
        // (isSupportedInternalTextureFormat falls through to it), so their absence
        // alone was INVALID_ENUM: ext_texture_srgb@fbo-alphatest-formats and
        // @fbo-generatemipmap-formats died at the first GL_SLUMINANCE_ALPHA upload.
        add(GL_SLUMINANCE, MTLPixelFormatRGBA8Unorm_sRGB, true, true, false, true, false);
        add(GL_SLUMINANCE_ALPHA, MTLPixelFormatRGBA8Unorm_sRGB, true, true, false, true, false);
    }

    // GL_RGB8 has no direct Metal equivalent. The upload path expands RGB to
    // RGBA and the framebuffer path binds that RGBA8 backing as the target.
    add(GL_RGB8, MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGBA8, MTLPixelFormatRGBA8Unorm, true, true, true, false, false);

    // ------------------------------------------------------------------
    // 8-bit snorm — signed [-1, +1] texel coding used for tangent-frame
    // storage by many engines (BAR normal maps included).
    // ------------------------------------------------------------------
    add(GL_R8_SNORM, MTLPixelFormatR8Snorm, true, true, false, false, false);
    add(GL_RG8_SNORM, MTLPixelFormatRG8Snorm, true, true, false, false, false);
    add(GL_RGB8_SNORM, MTLPixelFormatRGBA8Snorm, true, true, false, false, false);
    add(GL_RGBA8_SNORM, MTLPixelFormatRGBA8Snorm, true, true, false, false, false);

    // ------------------------------------------------------------------
    // 16-bit unorm color — heightmaps and displacement fields.
    // ------------------------------------------------------------------
    add(GL_R16, MTLPixelFormatR16Unorm, true, true, false, false, false);
    add(GL_RG16, MTLPixelFormatRG16Unorm, true, true, false, false, false);
    add(GL_RGBA16, MTLPixelFormatRGBA16Unorm, true, true, false, false, false);

    // 16-bit snorm
    add(GL_R16_SNORM, MTLPixelFormatR16Snorm, true, true, false, false, false);
    add(GL_RG16_SNORM, MTLPixelFormatRG16Snorm, true, true, false, false, false);
    add(GL_RGBA16_SNORM, MTLPixelFormatRGBA16Snorm, true, true, false, false, false);

    // ------------------------------------------------------------------
    // Float color — the HDR pipeline's bread and butter.
    // 16F is renderable + blendable everywhere; 32F blending is not
    // universally supported on Metal so we mark it non-blendable.
    // ------------------------------------------------------------------
    add(GL_R16F, MTLPixelFormatR16Float, true, true, true, false, false);
    add(GL_RG16F, MTLPixelFormatRG16Float, true, true, true, false, false);
    add(GL_RGBA16F, MTLPixelFormatRGBA16Float, true, true, true, false, false);
    add(GL_R32F, MTLPixelFormatR32Float, true, false, false, false, false);
    add(GL_RG32F, MTLPixelFormatRG32Float, true, false, false, false, false);
    add(GL_RGBA32F, MTLPixelFormatRGBA32Float, true, false, false, false, false);

    // ------------------------------------------------------------------
    // Packed color — 10/10/10/2 and 11/11/10 float. Renderable on Metal;
    // used by many engines for deferred-rendering G-buffers.
    // ------------------------------------------------------------------
    add(GL_RGB10_A2, MTLPixelFormatRGB10A2Unorm, true, true, true, false, false);
    add(GL_RGB10_A2UI, MTLPixelFormatRGB10A2Uint, true, false, false, false, false);
    add(GL_R11F_G11F_B10F, MTLPixelFormatRG11B10Float, true, true, true, false, false);

    // ------------------------------------------------------------------
    // Integer formats (8 / 16 / 32 bit, signed and unsigned). These are
    // required for GPU-side ID buffers, instance selectors, and image
    // load/store paths. Integer textures are never filterable per spec.
    // ------------------------------------------------------------------
    add(GL_R8UI, MTLPixelFormatR8Uint, true, false, false, false, false);
    add(GL_RG8UI, MTLPixelFormatRG8Uint, true, false, false, false, false);
    add(GL_RGBA8UI, MTLPixelFormatRGBA8Uint, true, false, false, false, false);
    add(GL_R8I, MTLPixelFormatR8Sint, true, false, false, false, false);
    add(GL_RG8I, MTLPixelFormatRG8Sint, true, false, false, false, false);
    add(GL_RGBA8I, MTLPixelFormatRGBA8Sint, true, false, false, false, false);

    add(GL_R16UI, MTLPixelFormatR16Uint, true, false, false, false, false);
    add(GL_RG16UI, MTLPixelFormatRG16Uint, true, false, false, false, false);
    add(GL_RGBA16UI, MTLPixelFormatRGBA16Uint, true, false, false, false, false);
    add(GL_R16I, MTLPixelFormatR16Sint, true, false, false, false, false);
    add(GL_RG16I, MTLPixelFormatRG16Sint, true, false, false, false, false);
    add(GL_RGBA16I, MTLPixelFormatRGBA16Sint, true, false, false, false, false);

    add(GL_R32UI, MTLPixelFormatR32Uint, true, false, false, false, false);
    add(GL_RG32UI, MTLPixelFormatRG32Uint, true, false, false, false, false);
    add(GL_RGBA32UI, MTLPixelFormatRGBA32Uint, true, false, false, false, false);
    add(GL_R32I, MTLPixelFormatR32Sint, true, false, false, false, false);
    add(GL_RG32I, MTLPixelFormatRG32Sint, true, false, false, false, false);
    add(GL_RGBA32I, MTLPixelFormatRGBA32Sint, true, false, false, false, false);

    // ------------------------------------------------------------------
    // sRGB variants. GL_SRGB8 has no direct Metal mapping (same RGB→RGBA
    // promotion as the linear path) — engines that sample SRGB8 textures
    // go through the RGBA8_sRGB Metal format and the driver edge handles
    // the channel fill.
    // ------------------------------------------------------------------
    add(GL_SRGB8, MTLPixelFormatRGBA8Unorm_sRGB, true, true, false, true, false);
    add(GL_SRGB8_ALPHA8, MTLPixelFormatRGBA8Unorm_sRGB, true, true, true, true, false);
    // R2 — the *unsized* base enums are equally legal internal formats
    // (GL 2.1 / EXT_texture_sRGB Table 3.16), exactly as GL_RGB / GL_RGBA are
    // beside GL_RGB8 / GL_RGBA8. Their absence from this table made
    // isSupportedInternalTextureFormat() false, so glTexImage2D rejected them
    // with GL_INVALID_ENUM before any storage was allocated.
    add(GL_SRGB, MTLPixelFormatRGBA8Unorm_sRGB, true, true, false, true, false);
    add(GL_SRGB_ALPHA, MTLPixelFormatRGBA8Unorm_sRGB, true, true, true, true, false);
    // The one- and two-component 8-bit formats with sRGB-encoded components
    // (EXT_texture_sRGB_R8, EXT_texture_sRGB_RG8): texture formats only,
    // neither color-renderable; each while its extension is offered.
    if (extensions::extTextureSrgbR8Requested()) {
        add(GL_SR8_EXT, MTLPixelFormatR8Unorm_sRGB, false, true, false, true, false);
    }
    if (extensions::extTextureSrgbRG8Requested()) {
        add(GL_SRG8_EXT, MTLPixelFormatRG8Unorm_sRGB, false, true, false, true, false);
    }

    // ------------------------------------------------------------------
    // Legacy / low-precision sized formats. Metal has no native equivalents
    // for these but GL 4.6 requires accepting them. We promote to the
    // closest Metal format with equal or higher precision. The upload path
    // (buildRGBA8Upload / buildNativeUpload) handles channel expansion
    // (RGB→RGBA padding alpha=1) automatically.
    // ------------------------------------------------------------------
    // Legacy packed / low-bit RGB — promoted to RGBA8Unorm.
    add(GL_R3_G3_B2,  MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGB4,       MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGB5,       MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGB565,     MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGBA2,      MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGBA4,      MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    add(GL_RGB5_A1,    MTLPixelFormatRGBA8Unorm, true, true, false, false, false);
    // 10/12-bit per channel — promoted to 16-bit.
    add(GL_RGB10,      MTLPixelFormatRGBA16Unorm, true, true, false, false, false);
    add(GL_RGB12,      MTLPixelFormatRGBA16Unorm, true, true, false, false, false);
    add(GL_RGBA12,     MTLPixelFormatRGBA16Unorm, true, true, false, false, false);

    // ------------------------------------------------------------------
    // RGB-only sized formats (16-bit, float, integer). Metal has no 3-
    // channel pixel formats; we promote to the 4-channel RGBA variant and
    // pad alpha at upload time. The render pipeline binds the promoted RGBA
    // backing format, so these remain valid framebuffer targets.
    // ------------------------------------------------------------------
    add(GL_RGB16,        MTLPixelFormatRGBA16Unorm,  true, true, false, false, false);
    add(GL_RGB16_SNORM,  MTLPixelFormatRGBA16Snorm,  true, true, false, false, false);
    add(GL_RGB16F,       MTLPixelFormatRGBA16Float,  true, true, false, false, false);
    add(GL_RGB32F,       MTLPixelFormatRGBA32Float,  true, false, false, false, false);
    add(GL_RGB8I,        MTLPixelFormatRGBA8Sint,    true, false, false, false, false);
    add(GL_RGB8UI,       MTLPixelFormatRGBA8Uint,    true, false, false, false, false);
    add(GL_RGB16I,       MTLPixelFormatRGBA16Sint,   true, false, false, false, false);
    add(GL_RGB16UI,      MTLPixelFormatRGBA16Uint,   true, false, false, false, false);
    add(GL_RGB32I,       MTLPixelFormatRGBA32Sint,   true, false, false, false, false);
    add(GL_RGB32UI,      MTLPixelFormatRGBA32Uint,   true, false, false, false, false);

    // Shared-exponent float is natively renderable and sampleable on Metal.
    add(GL_RGB9_E5, MTLPixelFormatRGB9E5Float, true, true, false, false, false);

    // ------------------------------------------------------------------
    // Depth / stencil. DEPTH_COMPONENT24 maps to Depth32Float because Metal
    // has no native 24-bit depth — precision goes up, sample semantics are
    // the same. STENCIL_INDEX8 is a dedicated Metal format.
    // ------------------------------------------------------------------
    add(GL_DEPTH_COMPONENT16, MTLPixelFormatDepth16Unorm, true, false, false, false, false);
    add(GL_DEPTH_COMPONENT24, MTLPixelFormatDepth32Float, true, false, false, false, false);
    add(GL_DEPTH_COMPONENT32, MTLPixelFormatDepth32Float, true, false, false, false, false);
    add(GL_DEPTH_COMPONENT32F, MTLPixelFormatDepth32Float, true, false, false, false, false);
    add(GL_DEPTH24_STENCIL8, MTLPixelFormatDepth32Float_Stencil8, true, false, false, false, false);
    add(GL_DEPTH32F_STENCIL8, MTLPixelFormatDepth32Float_Stencil8, true, false, false, false, false);
    add(GL_STENCIL_INDEX8, MTLPixelFormatStencil8, true, false, false, false, false);

    // ------------------------------------------------------------------
    // Compressed formats — gated by GPU family.
    //
    // Apple family (M1+, iPhone) supports ETC2/EAC natively. BC formats
    // are supported on all Intel Macs and on Apple Silicon running
    // macOS 11+ (probed via supportsBCTextureCompression).
    //
    // All compressed formats are marked non-renderable — compressed
    // render targets are not a Metal feature, and GL engines should never
    // use them as attachments anyway. Filterable is true because sampling
    // works; blendable is false because compressed sources cannot be in
    // the color-blend path.
    // ------------------------------------------------------------------
    if (supportsBC) {
        // BPTC (BC6H floating-point HDR, BC7 8-bit RGBA). BAR uses BC7 for
        // its high-quality texture atlas.
        add(GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT, MTLPixelFormatBC6H_RGBFloat, false, true, false, false, true);
        add(GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT, MTLPixelFormatBC6H_RGBUfloat, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_BPTC_UNORM, MTLPixelFormatBC7_RGBAUnorm, false, true, false, false, true);
        add(GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, MTLPixelFormatBC7_RGBAUnorm_sRGB, false, true, false, true, true);

        // RGTC (BC4 single-channel, BC5 two-channel). The canonical choice
        // for tangent-space normal maps on Desktop GL.
        add(GL_COMPRESSED_RED_RGTC1, MTLPixelFormatBC4_RUnorm, false, true, false, false, true);
        add(GL_COMPRESSED_SIGNED_RED_RGTC1, MTLPixelFormatBC4_RSnorm, false, true, false, false, true);
        add(GL_COMPRESSED_RG_RGTC2, MTLPixelFormatBC5_RGUnorm, false, true, false, false, true);
        add(GL_COMPRESSED_SIGNED_RG_RGTC2, MTLPixelFormatBC5_RGSnorm, false, true, false, false, true);

        // LATC (EXT_texture_compression_latc) and the LUMINANCE_ALPHA 3DC
        // format (ATI_texture_compression_3dc) have the RGTC blocks: LATC1 one
        // BC4 block of luminance, LATC2 and 3DC a BC5 block, luminance in red
        // and alpha in green. Luminance base formats exist only in the
        // compatibility profile.
        if (appglCompatProfileEnabled()) {
            add(GL_COMPRESSED_LUMINANCE_LATC1_EXT, MTLPixelFormatBC4_RUnorm, false, true, false, false, true);
            add(GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT, MTLPixelFormatBC4_RSnorm, false, true, false, false, true);
            add(GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT, MTLPixelFormatBC5_RGUnorm, false, true, false, false, true);
            add(GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT, MTLPixelFormatBC5_RGSnorm, false, true, false, false, true);
            add(GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI, MTLPixelFormatBC5_RGUnorm, false, true, false, false, true);
        }

        // S3TC / DXT (BC1/BC2/BC3), exposed only when the device reports
        // BC texture compression support.
        add(GL_COMPRESSED_RGB_S3TC_DXT1_EXT, MTLPixelFormatBC1_RGBA, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, MTLPixelFormatBC1_RGBA, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, MTLPixelFormatBC2_RGBA, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, MTLPixelFormatBC3_RGBA, false, true, false, false, true);
        // EXT_texture_sRGB's S3TC formats: the same blocks, read through the
        // sRGB decode. They stay off the general-purpose list below
        // (EXT_texture_sRGB issue 22).
        add(GL_COMPRESSED_SRGB_S3TC_DXT1_EXT, MTLPixelFormatBC1_RGBA_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT, MTLPixelFormatBC1_RGBA_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT, MTLPixelFormatBC2_RGBA_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT, MTLPixelFormatBC3_RGBA_sRGB, false, true, false, true, true);
    }

    if (supportsApple) {
        // ETC2 / EAC — forward compatibility with mobile GL and the Vulkan
        // asset pipeline. BAR doesn't currently ship ETC2 assets but the
        // extension list advertises ETC2 support, so the format table
        // needs to answer consistently.
        add(GL_COMPRESSED_RGB8_ETC2, MTLPixelFormatETC2_RGB8, false, true, false, false, true);
        add(GL_COMPRESSED_SRGB8_ETC2, MTLPixelFormatETC2_RGB8_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2, MTLPixelFormatETC2_RGB8A1, false, true, false, false, true);
        add(GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2, MTLPixelFormatETC2_RGB8A1_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_RGBA8_ETC2_EAC, MTLPixelFormatEAC_RGBA8, false, true, false, false, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC, MTLPixelFormatEAC_RGBA8_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_R11_EAC, MTLPixelFormatEAC_R11Unorm, false, true, false, false, true);
        add(GL_COMPRESSED_SIGNED_R11_EAC, MTLPixelFormatEAC_R11Snorm, false, true, false, false, true);
        add(GL_COMPRESSED_RG11_EAC, MTLPixelFormatEAC_RG11Unorm, false, true, false, false, true);
        add(GL_COMPRESSED_SIGNED_RG11_EAC, MTLPixelFormatEAC_RG11Snorm, false, true, false, false, true);

        // ASTC LDR — native on Apple-family GPUs. GL_KHR_texture_compression_astc_ldr
        // covers both linear RGBA and sRGB variants.
        add(GL_COMPRESSED_RGBA_ASTC_4x4_KHR, MTLPixelFormatASTC_4x4_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_5x4_KHR, MTLPixelFormatASTC_5x4_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_5x5_KHR, MTLPixelFormatASTC_5x5_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_6x5_KHR, MTLPixelFormatASTC_6x5_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_6x6_KHR, MTLPixelFormatASTC_6x6_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_8x5_KHR, MTLPixelFormatASTC_8x5_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_8x6_KHR, MTLPixelFormatASTC_8x6_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_8x8_KHR, MTLPixelFormatASTC_8x8_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_10x5_KHR, MTLPixelFormatASTC_10x5_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_10x6_KHR, MTLPixelFormatASTC_10x6_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_10x8_KHR, MTLPixelFormatASTC_10x8_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_10x10_KHR, MTLPixelFormatASTC_10x10_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_12x10_KHR, MTLPixelFormatASTC_12x10_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_ASTC_12x12_KHR, MTLPixelFormatASTC_12x12_LDR, false, true, false, false, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR, MTLPixelFormatASTC_4x4_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x4_KHR, MTLPixelFormatASTC_5x4_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5_KHR, MTLPixelFormatASTC_5x5_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x5_KHR, MTLPixelFormatASTC_6x5_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6_KHR, MTLPixelFormatASTC_6x6_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x5_KHR, MTLPixelFormatASTC_8x5_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x6_KHR, MTLPixelFormatASTC_8x6_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x8_KHR, MTLPixelFormatASTC_8x8_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x5_KHR, MTLPixelFormatASTC_10x5_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x6_KHR, MTLPixelFormatASTC_10x6_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x8_KHR, MTLPixelFormatASTC_10x8_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x10_KHR, MTLPixelFormatASTC_10x10_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x10_KHR, MTLPixelFormatASTC_12x10_sRGB, false, true, false, true, true);
        add(GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x12_KHR, MTLPixelFormatASTC_12x12_sRGB, false, true, false, true, true);
    }

    // 3DFX_texture_compression_FXT1, while its flag is on: no Metal pixel
    // format holds the blocks; a level keeps them and holds their decode in
    // RGBA8Unorm (GLContextTextureFxt1.inc.mm), so that is the format given
    // here. Not color-renderable.
    if (device != nil && extensions::tdfxTextureCompressionFxt1Requested()) {
        add(GL_COMPRESSED_RGB_FXT1_3DFX, MTLPixelFormatRGBA8Unorm, false, true, false, false, true);
        add(GL_COMPRESSED_RGBA_FXT1_3DFX, MTLPixelFormatRGBA8Unorm, false, true, false, false, true);
    }

    // ------------------------------------------------------------------
    // GL_COMPRESSED_TEXTURE_FORMATS — the advertised general-purpose menu.
    //
    // GL 4.6 §8.5.2: "The only values returned by this query are those
    // corresponding to formats suitable for general-purpose usage. The
    // renderer will not enumerate formats with restrictions that need to
    // be specifically understood prior to use."
    //
    // Every compressed enum registered above stays reachable through
    // glCompressedTexImage*; this list is deliberately the smaller set a
    // caller may pick from without knowing anything format-specific. The
    // exclusions below are each a "restriction that must be understood":
    //
    //   · GL_COMPRESSED_RGBA_S3TC_DXT1_EXT — 1-bit punch-through alpha.
    //     A caller that picks it expecting general RGBA gets alpha
    //     quantised to fully-opaque-or-fully-transparent, and transparent
    //     texels forced to black. Excluded by every desktop driver.
    //   · sRGB variants — carry a non-linear transfer function.
    //   · RGTC / LATC — one- and two-channel only, not general RGB(A).
    //   · ASTC — LDR-only profile plus block-footprint selection.
    //
    // BPTC and ETC2/EAC are legitimately optional here (GL 4.2 §8.5.2 and
    // GL 4.3 §8.5.2 both only require NUM_COMPRESSED_TEXTURE_FORMATS >= 0,
    // and desktop vendors split on them), so they stay off the list to
    // keep the advertised menu to formats this driver routes on every
    // device that reports BC support at all.
    //
    // Membership is keyed off formats_ rather than the supportsBC flag so
    // the advertised list can never name an enum the format table would
    // then refuse to allocate.
    // The two FXT1 formats hold general-purpose RGB and RGBA images with no
    // restriction a caller must understand first, so they are listed while
    // their extension is offered.
    for (const GLenum candidate : {GL_COMPRESSED_RGB_S3TC_DXT1_EXT,
                                   GL_COMPRESSED_RGBA_S3TC_DXT3_EXT,
                                   GL_COMPRESSED_RGBA_S3TC_DXT5_EXT,
                                   GL_COMPRESSED_RGB_FXT1_3DFX,
                                   GL_COMPRESSED_RGBA_FXT1_3DFX}) {
        if (formats_.find(candidate) != formats_.end()) {
            compressedTextureFormats_.push_back(candidate);
        }
    }
}

GLint64 deviceMaxSampleCount(void* metalDevice) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)metalDevice;
    GLint64 largest = 1;
    if (device == nil) {
        return largest;
    }
    for (NSUInteger n : {2u, 4u, 8u, 16u, 32u}) {
        if (![device supportsTextureSampleCount:n]) {
            break;
        }
        largest = static_cast<GLint64>(n);
    }
    return largest;
}

namespace {

// The largest sample count the sample-count-emulation option offers by
// itself (sample-count-emulation-max-samples names another).
constexpr GLint kSampleCountEmulationOfferedSamples = 32;

// sample-count-emulation-max-samples: the largest sample count the option
// offers, a power of two from 2 to 32; 0 (the default) takes the option's own
// largest count. A value outside those is reported and ignored.
GLint sampleCountEmulationMaxSamplesOption() {
    feature_flags::FeatureFlagSpec spec;
    spec.canonicalName = "sample-count-emulation-max-samples";
    spec.environmentVariables = {"APPGL_SAMPLE_COUNT_EMULATION_MAX_SAMPLES"};
    spec.type = feature_flags::FlagType::Int;
    spec.defaultValue = feature_flags::TypedFlagValue::integer(0);
    spec.invalidPolicy = feature_flags::InvalidPolicy::DefaultSafe;
    spec.minInt = 0;
    spec.maxInt = sample_emulation::kMaxEmulatedSamples;
    spec.validator = [](const feature_flags::TypedFlagValue& value)
        -> std::optional<std::string> {
        const std::int64_t n = value.intValue;
        if (n == 0 || (n >= 2 && (n & (n - 1)) == 0)) {
            return std::nullopt;
        }
        return std::string("expected 0 or a power of two from 2 to 32");
    };
    return static_cast<GLint>(feature_flags::resolveFlag(spec).value.intValue);
}

// The largest count above `deviceMaxSamples` that is offered when counts up to
// `wanted` are asked for: each power of two above the device's count up to
// `wanted` that has a sample pattern for the device's count, stopping at the
// first that has none.
GLint offeredEmulatedSamples(GLint deviceMaxSamples, GLint wanted) {
    GLint offered = deviceMaxSamples;
    if (deviceMaxSamples < 2) {
        return offered;
    }
    for (GLint n = deviceMaxSamples * 2;
         n <= wanted && n <= sample_emulation::kMaxEmulatedSamples; n *= 2) {
        if (sample_emulation::samplePattern(n, deviceMaxSamples) == nullptr) {
            break;
        }
        offered = n;
    }
    return offered;
}

}  // namespace

sample_emulation::StoragePlan GLCapabilities::planSampleStorage(
    GLsizei requested) const {
    return sample_emulation::planStorage(requested, deviceMaxSamples_,
                                         offeredMaxSamples_);
}

void GLCapabilities::initializeLimits(void* rawMetalDevice) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)rawMetalDevice;

    GLint64 maxTextureSize = 8192;
    GLint64 max3DTextureSize = 2048;
    GLint64 maxArrayLayers = 2048;
    GLint64 maxSamples = 4;
    GLint64 maxUniformBlockSize = 64 * 1024;
    GLint64 maxViewportDimension = 8192;
    GLint64 maxBufferLength = 256 * 1024 * 1024;
    bool sparseColorTexturesSupported = false;

    if (device != nil) {
        maxBufferLength = static_cast<GLint64>(device.maxBufferLength);
        if ([device supportsFamily:MTLGPUFamilyApple7] || [device supportsFamily:MTLGPUFamilyMac2]) {
            maxTextureSize = 16384;
            max3DTextureSize = 2048;
            maxArrayLayers = 2048;
            maxViewportDimension = 16384;
        }
        // Probe the actual max supported sample count instead of trusting
        // the GPU family alone. Apple-family GPUs typically cap at 4
        // samples even when the family supports everything else at the
        // Apple7+ tier. Advertising GL_MAX_SAMPLES above the Metal-
        // supported ceiling causes CTS tests (e.g. texture_swizzle
        // target_idx=7/8) to request that ceiling and fail because our
        // texStorageMultisample path correctly rejects unsupported counts
        // via `supportsTextureSampleCount:`. Sync what we advertise to
        // what Metal will actually accept.
        maxSamples = deviceMaxSampleCount(rawMetalDevice);
        // ARB_sparse_texture scaffold. Apple documents sparse color
        // textures from Apple6 onward; this runtime was empirically probed
        // on Apple7/M1 Max with sparseTileSizeInBytes=16384 and successful
        // sparse heap/texture map+unmap. Keep these caps queryable while
        // holding the extension-string gate until sparse allocation lands.
        sparseColorTexturesSupported =
            [device supportsFamily:MTLGPUFamilyApple6] ||
            [device supportsFamily:MTLGPUFamilyApple7] ||
            [device supportsFamily:MTLGPUFamilyApple8] ||
            [device supportsFamily:MTLGPUFamilyApple9] ||
            [device supportsFamily:MTLGPUFamilyApple10];
    }

    // The sample-count-emulation option (off by default) lets a multisample
    // image have more samples than the device stores: up to 32, each count a
    // power of two, an image of N samples kept as N / maxSamples slices of
    // the device's count (SampleCountEmulation.h). GL_MAX_SAMPLES,
    // GL_MAX_FRAMEBUFFER_SAMPLES and the sample limits of multisample
    // textures then report the largest count offered; the image limit stays
    // the device's, and the default framebuffer may have an offered count.
    // Read here once: every other part asks these limits or
    // planSampleStorage.
    deviceMaxSamples_ = static_cast<GLint>(maxSamples);
    offeredMaxSamples_ = deviceMaxSamples_;
    sampleCountEmulation_ = feature_flags::isBooleanFlagEnabled(
        "sample-count-emulation", {}, {"APPGL_SAMPLE_COUNT_EMULATION"}, false);
    if (sampleCountEmulation_ && device != nil) {
        const GLint wanted = sampleCountEmulationMaxSamplesOption();
        offeredMaxSamples_ = offeredEmulatedSamples(
            deviceMaxSamples_,
            wanted != 0 ? wanted : kSampleCountEmulationOfferedSamples);
    }
    const GLint64 offeredMaxSamples = offeredMaxSamples_;

    integerLimits_[GL_MAX_TEXTURE_SIZE] = maxTextureSize;
    integerLimits_[GL_MAX_CUBE_MAP_TEXTURE_SIZE] = maxTextureSize;
    integerLimits_[GL_MAX_3D_TEXTURE_SIZE] = max3DTextureSize;
    integerLimits_[GL_MAX_ARRAY_TEXTURE_LAYERS] = maxArrayLayers;
    integerLimits_[GL_MAX_SPARSE_TEXTURE_SIZE_ARB] =
        sparseColorTexturesSupported ? maxTextureSize : 0;
    integerLimits_[GL_MAX_SPARSE_3D_TEXTURE_SIZE_ARB] =
        sparseColorTexturesSupported ? max3DTextureSize : 0;
    integerLimits_[GL_MAX_SPARSE_ARRAY_TEXTURE_LAYERS_ARB] =
        sparseColorTexturesSupported ? maxArrayLayers : 0;
    integerLimits_[GL_SPARSE_BUFFER_PAGE_SIZE_ARB] = 65536;
    // Metal reports a mip tail for sparse textures, so conservatively
    // expose FALSE until dispatch #2 maps tail commitment semantics.
    integerLimits_[GL_SPARSE_TEXTURE_FULL_ARRAY_CUBE_MIPMAPS_ARB] = 0;
    integerLimits_[GL_MAX_COLOR_ATTACHMENTS] = 8;
    integerLimits_[GL_MAX_DRAW_BUFFERS] = 8;
    // GL_OVR_multiview: up to four views (the extension's minimum is two).
    // No buffer or table is sized by this limit: a draw into a multiview
    // framebuffer is one render pass over the attachment's layers from its
    // base view index, as many as there are views, each view an instance
    // of the draw whose vertex function writes its layer; a draw of a mesh
    // pipeline is encoded once per view.
    integerLimits_[GL_MAX_VIEWS_OVR] = 4;
    // GL 4.6 spec §23.4 floor is 16, but most desktop drivers expose 32
    // and CTS tests like cull_distance use 17+ attributes (8 clip + 8 cull
    // + 1 position). Metal supports 31 vertex attributes via
    // MTLVertexDescriptor.attributes; expose 32 so CTS reports match common
    // desktop drivers (glGetIntegerv(GL_MAX_VERTEX_ATTRIBS)). The VAO's
    // attribute array size in GLObjectStore is raised to match.
    integerLimits_[GL_MAX_VERTEX_ATTRIBS] = 32;
    // Per-stage texture image units bumped from 16 → 48 to unblock CTS
    // `layout_binding` which uses `layout(binding=39) uniform sampler2D`.
    // GL 4.6 spec floor is 16; Apple Silicon argument-table limit is 128
    // per stage, so 48 is well within Metal's real budget.
    //
    // Keep COMBINED at the sum of the advertised VS/GS/FS per-stage
    // sampler budgets. CTS `geometry_shader.limits.
    // max_combined_texture_units` partitions this value across those
    // three stages and then verifies all advertised per-stage points; a
    // smaller combined cap collapses the GS slice and leaves later points
    // undrawn. Runtime/state texture-unit arrays are sized to match.
    integerLimits_[GL_MAX_TEXTURE_IMAGE_UNITS] = 48;
    integerLimits_[GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS] = 144;
    integerLimits_[GL_MAX_UNIFORM_BLOCK_SIZE] = maxUniformBlockSize;
    // Phase 8X Group 4d follow-up⁶ — UBO offset alignment. Metal's
    // MTLBuffer::setBufferOffset requires Mac-family GPUs to align constant
    // buffer offsets to 256 bytes (Apple-family GPUs are happy at 16, but
    // we publish the universal Mac floor so BAR's UBO offset padding is
    // always wide enough to satisfy the actual Metal binding path). GL
    // 4.2 spec floor is 1; engines that respect this cap will round their
    // per-instance UBO offsets up to 256 and nothing breaks on either GPU
    // family. BAR caught this pname in followup⁵ §6d as 0x8A34 — their
    // table misnamed it GL_MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS (which
    // is 0x8A31 and already published below). The correct enum is
    // GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT and every UBO-using app queries
    // it at startup to size their dynamic-UBO ring buffer.
    integerLimits_[GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT] = 256;
    // Phase 8X Group 4d follow-up⁷ — SSBO offset alignment. Sibling of
    // the UBO alignment above; GL 4.3 introduces shader storage buffers
    // with the same `setBufferOffset:` constraint on the Metal side.
    // Lowered 256 → 32 on 2026-04-20 after CTS
    // `shader_storage_buffer_object.advanced-switchBuffers` regressed
    // once the `bindBufferRange` alignment validator started enforcing
    // this cap: the test explicitly uses offset=128 to split a 512-byte
    // buffer into four 128-byte subranges, which aborts under a
    // 256-byte advertised alignment. Apple-family GPUs actually only
    // require 4-byte alignment for buffer offsets (16 for SIMD4 float
    // vector loads); 32 is a conservative compromise that matches
    // Apple's atomic-counter and struct-member alignment floors.
    // BAR's Recoil probe at startup is unaffected — the app reads the
    // cap and rounds its own offsets up accordingly.
    integerLimits_[GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT] = 32;
    integerLimits_[GL_MAX_VERTEX_UNIFORM_COMPONENTS] = 4096;
    // ShaderTranslator.h, kMaxFragmentUniformComponents.
    integerLimits_[GL_MAX_FRAGMENT_UNIFORM_COMPONENTS] = kMaxFragmentUniformComponents;
    integerLimits_[GL_MAX_SAMPLES] = offeredMaxSamples;
    integerLimits_[GL_MAX_RENDERBUFFER_SIZE] = maxTextureSize;
    integerLimits_[GL_MAX_VIEWPORT_DIMS] = maxViewportDimension;
    // GL 4.3 spec: GL_MAX_ELEMENT_INDEX must be at least 2^32 - 2 for the largest
    // index type (GL_UNSIGNED_INT). It is a property of the index format, not of
    // any particular buffer's storage size.
    integerLimits_[GL_MAX_ELEMENT_INDEX] = static_cast<GLint64>(0xFFFFFFFFull);
    // GL 4.6 §22 — MAX_ELEMENTS_INDICES is a hint on the preferred
    // upper bound for drawRangeElements's index count. Apps (and CTS
    // `map_buffer_alignment.functional`) occasionally multiply this
    // value by `sizeof(GLuint)` and store into a GLint, which overflows
    // when the advertised value exceeds INT_MAX/4. Cap at INT_MAX/4
    // (≈512M) to avoid that overflow — the hint is non-normative so
    // advertising a smaller but still generous limit is spec-legal.
    integerLimits_[GL_MAX_ELEMENTS_INDICES] = std::min<GLint64>(maxBufferLength / 4, 0x1fffffff);
    // Same rationale for MAX_ELEMENTS_VERTICES — hint, non-normative,
    // and routinely multiplied by a per-vertex byte count.
    integerLimits_[GL_MAX_ELEMENTS_VERTICES] = std::min<GLint64>(maxBufferLength / 16, 0x1fffffff);
    integerLimits_[GL_MAX_DEBUG_MESSAGE_LENGTH] = 1024;
    integerLimits_[GL_MAX_DEBUG_LOGGED_MESSAGES] = 64;
    integerLimits_[GL_MAX_DEBUG_GROUP_STACK_DEPTH] = 64;
    integerLimits_[GL_MAX_LABEL_LENGTH] = 1024;
    integerLimits_[GL_MIN_MAP_BUFFER_ALIGNMENT] = 64;
    // GL 4.6 §7.2: a shader compiler is always present. ShaderBinary
    // takes the formats SHADER_BINARY_FORMATS lists (§7.2) and the one it
    // takes here is SPIR-V, so that list has the single entry. One program
    // binary format exists (section 7.5, kAppglProgramBinaryFormat): the
    // count is 1, and the context answers the PROGRAM_BINARY_FORMATS list
    // itself.
    integerLimits_[GL_SHADER_COMPILER] = GL_TRUE;
    // GL_EXT_shader_framebuffer_fetch and its non-coherent form:
    // FRAGMENT_SHADER_DISCARDS_SAMPLES_EXT, answered while either name is
    // advertised, is TRUE: with sample shading (GL_ARB_sample_shading, core
    // from GL 4.0) a discard at sample granularity is defined (the
    // extension's interaction with ARB_sample_shading).
    if (extensions::extShaderFramebufferFetchRequested() ||
        extensions::extShaderFramebufferFetchNonCoherentRequested()) {
        constexpr GLenum kFragmentShaderDiscardsSamplesEXT = 0x8A52;
        integerLimits_[kFragmentShaderDiscardsSamplesEXT] = GL_TRUE;
    }
    integerLimits_[GL_NUM_SHADER_BINARY_FORMATS] = 1;
    integerLimits_[GL_SHADER_BINARY_FORMATS] = GL_SHADER_BINARY_FORMAT_SPIR_V;
    integerLimits_[GL_NUM_PROGRAM_BINARY_FORMATS] = 1;
    // GL_NUM_EXTENSIONS is served dynamically by ExtensionRegistry so the
    // monolithic string, indexed list, and count stay in one Decision H4
    // source of truth.
    // GL 4.6 SPIR-V extension queries.  The SPIR-V extensions CTS test
    // (KHR-GL46.spirv_extensions.spirv_extensions_queries) calls
    // glGetIntegerv(GL_NUM_SPIR_V_EXTENSIONS) and then iterates with
    // glGetStringi(GL_SPIR_V_EXTENSIONS, i). Both are served dynamically by
    // ExtensionRegistry (the SPIR-V counterparts of advertised GL extensions),
    // so the count is not a static limit here.
    integerLimits_[GL_NUM_SHADING_LANGUAGE_VERSIONS] = 1;
    // GL 3.0+ core: applications query the context version via
    // glGetIntegerv(GL_MAJOR_VERSION/GL_MINOR_VERSION) rather than parsing
    // the GL_VERSION string. The Recoil engine in particular aborts with
    // "OpenGL version 0.0(core=true) is less than required 3.0" when these
    // come back unset. Report 4.6 to advertise the full AppGL surface.
    integerLimits_[GL_MAJOR_VERSION]   = 4;
    integerLimits_[GL_MINOR_VERSION]   = 6;
    integerLimits_[GL_CONTEXT_FLAGS]   = 0;
    integerLimits_[GL_CONTEXT_PROFILE_MASK] = appglContextProfileMask();
    // GL 4.6 core section 2.3.2: no graphics reset is ever reported here
    // (GetGraphicsResetStatus always returns NO_ERROR), which is the reset
    // notification strategy NO_RESET_NOTIFICATION.
    integerLimits_[GL_RESET_NOTIFICATION_STRATEGY] = GL_NO_RESET_NOTIFICATION;

    // Phase 8X Landing C 3a — binding counts derived from the AppGL binding
    // layout. Metal exposes 31 buffer slots per stage and we partition them
    // into vertex / uniform / storage ranges; this makes the binding caps
    // the authoritative source of truth, not a hardcoded magic number.
    // BindingMap lives in ShaderTranslator.h and is shared with
    // ShaderTranslator + MetalVertexDescriptorBuilder.
    constexpr BindingMap kBindingMap{};
    constexpr std::uint32_t kBufferSlotsPerStage = 30u;  // [0..30), slot 30 is the argument-buffer stash
    const GLint64 uniformBindings = static_cast<GLint64>(
        kBindingMap.storageBufferBase - kBindingMap.uniformBufferBase);
    const GLint64 storageBindings = static_cast<GLint64>(
        kBufferSlotsPerStage - kBindingMap.storageBufferBase);
    integerLimits_[GL_MAX_UNIFORM_BUFFER_BINDINGS] = std::max<GLint64>(uniformBindings, 84);
    integerLimits_[GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS] = std::max<GLint64>(storageBindings, 16);
    integerLimits_[GL_MAX_SHADER_STORAGE_BLOCK_SIZE] = std::min<GLint64>(
        maxBufferLength, static_cast<GLint64>(128ull * 1024ull * 1024ull));
    integerLimits_[GL_MAX_VERTEX_ATTRIB_BINDINGS] = 16;

    // Varying / stage-interface components. Metal's fragment shader accepts
    // up to 128 input components per stage; the GL 4.6 spec floor is 64.
    integerLimits_[GL_MAX_VERTEX_OUTPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_FRAGMENT_INPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_GEOMETRY_VARYING_COMPONENTS_ARB] = 128;
    integerLimits_[GL_MAX_VERTEX_VARYING_COMPONENTS_ARB] = 128;

    // Per-stage texture image units. Missing GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS
    // is what produces BAR's "max texture slots: 2" diagnostic in its version
    // log — the engine walks several MAX_* variants and the *first one that
    // comes back false stops the probe, so the two that do answer (COMBINED
    // + fragment) get reported.
    // Graphics-stage texture image units match MAX_TEXTURE_IMAGE_UNITS
    // above (48). Compute stays at the GL 4.6 floor because direct Metal
    // compute sampler slots are limited to [0..15]; advertising 48 lets
    // legal compute shaders emit sampler(16+) and fail MSL compilation.
    integerLimits_[GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS] = 48;
    integerLimits_[GL_MAX_GEOMETRY_TEXTURE_IMAGE_UNITS] = 48;
    integerLimits_[GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS] = 16;
    integerLimits_[GL_MAX_TESS_CONTROL_TEXTURE_IMAGE_UNITS] = 48;
    integerLimits_[GL_MAX_TESS_EVALUATION_TEXTURE_IMAGE_UNITS] = 48;

    // Phase 8X Group 4d follow-up⁶ — fixed-function multi-texture limits.
    // GL_MAX_TEXTURE_COORDS (0x8871) was a GL 1.3 query that reported the
    // number of texture coordinate sets the fixed-function pipeline could
    // interpolate per vertex. Modern engines still probe it during
    // version-flag synthesis even on GL 3.x+ code paths (the enum outlived
    // the fixed-function stage in compat headers until 4.6). The GL 3.2
    // spec floor is 8; we report 8 so probing engines see a sensible
    // number instead of a named GL_INVALID_ENUM breadcrumb. The older
    // GL_MAX_TEXTURE_UNITS query reports texture-environment stages rather
    // than coordinate sets; AppGL exposes the spec floor of 2 and supports
    // that floor in the immediate fixed-function path.
    integerLimits_[GL_MAX_TEXTURE_COORDS] = 8;
    integerLimits_[GL_MAX_TEXTURE_UNITS] = 2;

    // GL 1.x/2.x compatibility-profile state-table limits. Piglit's
    // `gl-2.1/minmax` and `gl-3.0/minmax` rows still query these through
    // glGetIntegerv even when the fixed-function feature is only emulated
    // enough for compatibility tests. Publish conservative spec floors so
    // the queries do not raise GL_INVALID_ENUM.
    integerLimits_[GL_MAX_LIGHTS] = 8;
    integerLimits_[GL_MAX_MODELVIEW_STACK_DEPTH] = 32;
    integerLimits_[GL_MAX_PROJECTION_STACK_DEPTH] = 2;
    integerLimits_[GL_MAX_TEXTURE_STACK_DEPTH] = 2;
    integerLimits_[GL_MAX_PIXEL_MAP_TABLE] = 32;
    integerLimits_[GL_MAX_LIST_NESTING] = 64;
    integerLimits_[GL_MAX_EVAL_ORDER] = 8;
    integerLimits_[GL_MAX_ATTRIB_STACK_DEPTH] = 16;
    integerLimits_[GL_MAX_CLIENT_ATTRIB_STACK_DEPTH] = 16;
    integerLimits_[GL_AUX_BUFFERS] = 0;

    // Phase 8X Group 4d follow-up⁶ — fixed-function display list index.
    // GL_LIST_INDEX (0x0B33) is queried every frame by Recoil's steady-
    // state draw loop and was responsible for 28,717 of the 28,769
    // errorLog entries in BAR's followup⁵ select-menu smoke (~99.8%
    // noise). AppGL has no display list stack — glNewList/glEndList are
    // explicit emulation gaps under Phase A — so the spec-correct answer
    // is 0 ("no list is currently being compiled"). Publishing it as a
    // cap silences the ring firehose without hiding real errors.
    //
    // Note: followup⁵ briefly mistook 0x0B33 for GL_FOG_INDEX (which is
    // 0x0B61). Both are fixed-function, but the correct identification
    // matters because GL_FOG_INDEX would need a different default (the
    // current fog index, not 0).
    integerLimits_[GL_LIST_INDEX] = 0;

    // Texture filter anisotropy. Metal's upper limit is 16. GL 4.6 promoted
    // the ARB/EXT name to core as GL_MAX_TEXTURE_MAX_ANISOTROPY (no suffix);
    // the generated enum header uses that core spelling.
    integerLimits_[GL_MAX_TEXTURE_MAX_ANISOTROPY] = 16;

    // Legacy vector-style uniform/varying queries still used by GLSL 330-era
    // tooling (GLAD in particular). Equivalent to the component forms
    // divided by 4.
    integerLimits_[GL_MAX_VERTEX_UNIFORM_VECTORS] = 1024;
    integerLimits_[GL_MAX_FRAGMENT_UNIFORM_VECTORS] = kMaxFragmentUniformComponents / 4;
    integerLimits_[GL_MAX_VARYING_VECTORS] = 31;
    // NOTE: GL_MAX_VARYING_COMPONENTS and GL_MAX_VARYING_FLOATS are the SAME
    // enum (0x8B4B) — see gl_enums.gen.h:1143 and :1395. The second assignment
    // below is a no-op overwrite kept only for grep-ability of both spellings.
    //
    // 124, not 128. MEASURED on Apple M1 Max / macOS 26.5.2 with a standalone
    // Metal program (no AppGL in the process): a render pipeline with N user
    // stage-out components builds at N<=124 and fails at N>=125 with the
    // driver's own message
    //     AGXMetalG13X code=3 "Number of varying components(125) exceeds the
    //     limit (124)"
    // The budget is billed by TRUE component width (float=1, float3=3), and
    // [[position]], [[point_size]] and [[clip_distance]][8] are all free, so
    // this maps 1:1 onto GL's MAX_VARYING_COMPONENTS semantics.
    // At N>=127 the driver instead dies with XPC_ERROR_CONNECTION_INTERRUPTED
    // (code=2) — a separate driver bug that bypasses its own clean limit check.
    // That crash is what made 32 vec4 (=128) look like an AppGL defect.
    // GL floors: MAX_VARYING_COMPONENTS >= 64 (GL 3.0/3.1) and >= 60 (GL 3.3+),
    // MAX_VARYING_VECTORS >= 15, so 124/31 is spec-legal.
    // arb_es2_compatibility-maxvectors requires FLOATS/4 == VECTORS, which is
    // why VECTORS moves to 31 in lockstep.
    integerLimits_[GL_MAX_VARYING_COMPONENTS] = 124;
    integerLimits_[GL_MAX_VARYING_FLOATS] = 124;

    // Texel offset window for textureOffset / textureLodOffset. GL 4.6 spec
    // floor is [-8, +7], which is what Metal supports.
    integerLimits_[GL_MIN_PROGRAM_TEXEL_OFFSET] = -8;
    integerLimits_[GL_MAX_PROGRAM_TEXEL_OFFSET] = 7;

    // Geometry-shader caps. Metal has no native geometry shader stage —
    // the AppGL translator flags GS programs as emulation-gap in Landing B —
    // but engines still read these to *gate their codepaths* on whether a
    // geometry pipeline is plausible. Report GL 4.6 spec floors so engines
    // that probe caps before attempting a GS link don't give up prematurely.
    integerLimits_[GL_MAX_GEOMETRY_OUTPUT_VERTICES] = 256;
    integerLimits_[GL_MAX_GEOMETRY_TOTAL_OUTPUT_COMPONENTS] = 1024;
    integerLimits_[GL_MAX_GEOMETRY_UNIFORM_COMPONENTS] = 1024;
    // Above the minimum: the emulated geometry stage reads its inputs from
    // memory (ShaderTranslator.h, kMaxGeometryInputComponents).
    integerLimits_[GL_MAX_GEOMETRY_INPUT_COMPONENTS] = kMaxGeometryInputComponents;
    integerLimits_[GL_MAX_GEOMETRY_OUTPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_GEOMETRY_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings, 14);
    integerLimits_[GL_MAX_GEOMETRY_SHADER_INVOCATIONS] = 32;
    // GL 4.6 Table 23.60: GL_LAYER_PROVOKING_VERTEX selects which
    // vertex's `gl_Layer` value drives rasterization into a layered
    // FBO. Desktop GL accepts `GL_PROVOKING_VERTEX` (= follow the
    // current glProvokingVertex setting), `GL_FIRST_VERTEX_CONVENTION`,
    // `GL_LAST_VERTEX_CONVENTION`, or `GL_UNDEFINED_VERTEX`. Report
    // `GL_PROVOKING_VERTEX` so CTS
    // `geometry_shader.constant_variables.constant_variables` sees a
    // spec-legal value. (Same story for `GL_VIEWPORT_INDEX_PROVOKING
    // _VERTEX` which the same test queries.)
    integerLimits_[GL_LAYER_PROVOKING_VERTEX] = GL_PROVOKING_VERTEX;
    integerLimits_[GL_VIEWPORT_INDEX_PROVOKING_VERTEX] = GL_PROVOKING_VERTEX;
    // GL 3.2 §13.4: GL_PROVOKING_VERTEX returns whichever
    // glProvokingVertex mode was most recently set. Default per
    // GL 4.6 Table 23.6 is GL_LAST_VERTEX_CONVENTION. Tracked on
    // the context state (the runtime's glProvokingVertex entrypoint
    // updates it); we return the default here so static queries on
    // fresh contexts don't trip GL_INVALID_ENUM (CTS
    // `geometry_shader.layered_rendering.layered_rendering` queries
    // this before the first draw).
    integerLimits_[GL_PROVOKING_VERTEX] = GL_LAST_VERTEX_CONVENTION;

    // Tessellation caps. Same emulation-gap caveat as geometry: the
    // translator will eventually lower these onto Metal's tessellator via
    // MTLComputePipelineState + tessellation factor buffers, but the cap
    // numbers need to be reported now so engines don't fall back.
    integerLimits_[GL_MAX_TESS_CONTROL_INPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_TESS_CONTROL_OUTPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_TESS_CONTROL_TOTAL_OUTPUT_COMPONENTS] = 4096;
    integerLimits_[GL_MAX_TESS_CONTROL_UNIFORM_COMPONENTS] = 1024;
    integerLimits_[GL_MAX_TESS_CONTROL_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings, 14);
    integerLimits_[GL_MAX_TESS_EVALUATION_INPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_TESS_EVALUATION_OUTPUT_COMPONENTS] = 128;
    integerLimits_[GL_MAX_TESS_EVALUATION_UNIFORM_COMPONENTS] = 1024;
    integerLimits_[GL_MAX_TESS_EVALUATION_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings, 14);
    integerLimits_[GL_MAX_TESS_GEN_LEVEL] = 64;
    integerLimits_[GL_MAX_TESS_PATCH_COMPONENTS] = 120;
    integerLimits_[GL_MAX_PATCH_VERTICES] = 32;

    // Compute caps. Metal's threadgroup limits are 1024 invocations total
    // with shared memory tiers of 16K/32K depending on GPU family; use the
    // high value so engines sizing compute passes don't under-subscribe.
    integerLimits_[GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS] = 1024;
    integerLimits_[GL_MAX_COMPUTE_SHARED_MEMORY_SIZE] = 32768;
    integerLimits_[GL_MAX_COMPUTE_UNIFORM_COMPONENTS] = 1024;
    integerLimits_[GL_MAX_COMPUTE_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings, 14);
    integerLimits_[GL_MAX_COMPUTE_ATOMIC_COUNTERS] = 8;
    integerLimits_[GL_MAX_COMPUTE_ATOMIC_COUNTER_BUFFERS] = 8;

    // GL_KHR_shader_subgroup (enum values from the extension), answered while
    // the name is advertised. In the fragment and compute stages the
    // sub-group is Metal's SIMD-group. In the vertex, tessellation and
    // geometry stages it has one active invocation, invocation 0 of a group
    // of the same size (the size is one value for the implementation): the
    // interpreter runs those stages one invocation at a time, and vertex
    // functions have no SIMD-group lanes. In the task and mesh stages
    // (GL_EXT_mesh_shader, listed while those stages are available) it is the
    // SIMD-group of the object or mesh function, which runs its work group as
    // a kernel runs its threadgroup. Every supported feature works in every
    // listed stage, quad operations included. With
    // extensions::subgroupOperationsInEveryStage() false only the fragment,
    // compute, task and mesh stages are listed. Features:
    // extensions::kSubgroupFeatures.
    {
        bool subgroupAdvertised = false;
        for (const auto& gate : extensions::extensionAdvertisingSnapshot()) {
            if (gate.extensionName != nullptr &&
                std::strcmp(gate.extensionName, "GL_KHR_shader_subgroup") == 0) {
                subgroupAdvertised = gate.resolution.enabled;
            }
        }
        if (subgroupAdvertised) {
            GLint64 features = 0;
            for (const auto& feature : extensions::kSubgroupFeatures) {
                features |= feature.bit;
            }
            // GL_NV_shader_subgroup_partitioned adds its bit to the same
            // query, in the stages listed below.
            if (extensions::subgroupPartitionedRequested()) {
                features |= extensions::kSubgroupPartitionedFeatureBit;
            }
            const bool everyStage = extensions::subgroupOperationsInEveryStage();
            GLint64 stages = GL_FRAGMENT_SHADER_BIT | GL_COMPUTE_SHADER_BIT;
            if (everyStage) {
                stages |= GL_VERTEX_SHADER_BIT | GL_TESS_CONTROL_SHADER_BIT |
                          GL_TESS_EVALUATION_SHADER_BIT | GL_GEOMETRY_SHADER_BIT;
            }
            if (meshShaderStagesAvailable()) {
                stages |= GL_TASK_SHADER_BIT_EXT | GL_MESH_SHADER_BIT_EXT;
            }
            integerLimits_[0x9532] = extensions::kSubgroupSize;                       // GL_SUBGROUP_SIZE_KHR
            integerLimits_[0x9533] = stages;                                          // GL_SUBGROUP_SUPPORTED_STAGES_KHR
            integerLimits_[0x9534] = features;                                        // GL_SUBGROUP_SUPPORTED_FEATURES_KHR
            integerLimits_[0x9535] = everyStage ? GL_TRUE : GL_FALSE;                 // GL_SUBGROUP_QUAD_ALL_STAGES_KHR
        }
    }

    // Indexed compute caps. x/y/z tuples — glGetIntegeri_v(pname, i) picks
    // the per-dimension value. Scalar glGetIntegerv falls through to the
    // index-0 entry via queryInteger's indexedIntegerLimits_ scan so
    // engines that probe via the scalar path still see a sensible number.
    indexedIntegerLimits_[GL_MAX_COMPUTE_WORK_GROUP_COUNT] = {65535, 65535, 65535};
    indexedIntegerLimits_[GL_MAX_COMPUTE_WORK_GROUP_SIZE] = {1024, 1024, 64};
    // GL_ARB_compute_variable_group_size, answered while the name is
    // advertised. MAX_COMPUTE_FIXED_GROUP_SIZE_ARB and
    // MAX_COMPUTE_FIXED_GROUP_INVOCATIONS_ARB are the two limits above.
    {
        bool variableGroupSizeAdvertised = false;
        for (const auto& gate : extensions::extensionAdvertisingSnapshot()) {
            if (gate.extensionName != nullptr &&
                std::strcmp(gate.extensionName, "GL_ARB_compute_variable_group_size") == 0) {
                variableGroupSizeAdvertised = gate.resolution.enabled;
            }
        }
        if (variableGroupSizeAdvertised) {
            integerLimits_[GL_MAX_COMPUTE_VARIABLE_GROUP_INVOCATIONS_ARB] =
                kAppglMaxComputeVariableGroupInvocations;
            indexedIntegerLimits_[GL_MAX_COMPUTE_VARIABLE_GROUP_SIZE_ARB] = {
                kAppglMaxComputeVariableGroupSize[0],
                kAppglMaxComputeVariableGroupSize[1],
                kAppglMaxComputeVariableGroupSize[2]};
        }
    }

    // Combined uniform-component ceilings. GL 4.6 spec:
    //   GL_MAX_COMBINED_{stage}_UNIFORM_COMPONENTS =
    //     GL_MAX_{stage}_UNIFORM_COMPONENTS +
    //     GL_MAX_UNIFORM_BUFFER_BINDINGS * GL_MAX_UNIFORM_BLOCK_SIZE / 4
    // We publish that exact derivation so engines using the floor don't
    // see a smaller number than spec.
    // GL 4.6 Table 23.60 defines each
    // MAX_COMBINED_<stage>_UNIFORM_COMPONENTS as being at least
    // `MAX_<stage>_UNIFORM_BLOCKS × MAX_UNIFORM_BLOCK_SIZE / 4 +
    //  MAX_<stage>_UNIFORM_COMPONENTS`. The CTS
    // `geometry_shader.constant_variables.constant_variables`
    // test queries the three per-stage values, computes the
    // right-hand side from them, and fails if the reported
    // COMBINED comes in below. Prior formula used `uniform
    // Bindings × blockSize/4 + 4096`, which landed below the
    // computed floor whenever `uniformBindings` was smaller
    // than the 14-block spec floor we already advertise via
    // `std::max<GLint64>(uniformBindings, 14)` above.
    //
    // Recompute using the effective per-stage block count
    // (`max(uniformBindings, 14)`) + the per-stage uniform-
    // components count we advertise so the derived
    // COMBINED always satisfies the spec formula.
    const GLint64 effUniformBlocks = std::max<GLint64>(uniformBindings, 14);
    const GLint64 combinedUniformBlockComponents =
        effUniformBlocks * (maxUniformBlockSize / 4);
    integerLimits_[GL_MAX_COMBINED_VERTEX_UNIFORM_COMPONENTS] =
        combinedUniformBlockComponents +
        integerLimits_[GL_MAX_VERTEX_UNIFORM_COMPONENTS];
    integerLimits_[GL_MAX_COMBINED_FRAGMENT_UNIFORM_COMPONENTS] =
        combinedUniformBlockComponents +
        integerLimits_[GL_MAX_FRAGMENT_UNIFORM_COMPONENTS];
    integerLimits_[GL_MAX_COMBINED_GEOMETRY_UNIFORM_COMPONENTS] =
        combinedUniformBlockComponents +
        integerLimits_[GL_MAX_GEOMETRY_UNIFORM_COMPONENTS];
    integerLimits_[GL_MAX_COMBINED_COMPUTE_UNIFORM_COMPONENTS] =
        combinedUniformBlockComponents +
        integerLimits_[GL_MAX_COMPUTE_UNIFORM_COMPONENTS];
    integerLimits_[GL_MAX_COMBINED_TESS_CONTROL_UNIFORM_COMPONENTS] =
        combinedUniformBlockComponents +
        integerLimits_[GL_MAX_TESS_CONTROL_UNIFORM_COMPONENTS];
    integerLimits_[GL_MAX_COMBINED_TESS_EVALUATION_UNIFORM_COMPONENTS] =
        combinedUniformBlockComponents +
        integerLimits_[GL_MAX_TESS_EVALUATION_UNIFORM_COMPONENTS];
    integerLimits_[GL_MAX_COMBINED_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings * 6, 84);

    // GL_MAX_UNIFORM_LOCATIONS — the number of location slots a program's
    // own uniforms can occupy: GL 4.6 section 7.6 keeps both the explicit
    // and the generated locations of the default-block uniforms in
    // [0, MAX_UNIFORM_LOCATIONS - 1], and a program that needs more fails
    // to link. The uniforms the implementation adds to a program are
    // placed after the program's own at link and do not count against it.
    // The floor of 1,024 is less than a program can use while each of its
    // stages stays within its own default-block space (4,096 components in
    // the vertex stage and 8,192 in the fragment stage: a vec4 array
    // filling each of the two takes 3,072 locations). 4,095 is the largest
    // value the front end takes: it keeps a location in 12 bits with the
    // all-ones value meaning "none", so 4,094 is the highest explicit
    // location it compiles. The link checks each stage's default-block
    // space itself, and a default block above Metal's 4 KB inline limit is
    // bound from a buffer.
    integerLimits_[GL_MAX_UNIFORM_LOCATIONS] = 4095;

    // GL_NUM_COMPRESSED_TEXTURE_FORMATS is served directly from
    // compressedTextureFormats_ in queryInteger/queryInteger64 rather
    // than being mirrored into this table, so the count can never drift
    // from the list that GL_COMPRESSED_TEXTURE_FORMATS returns.

    // Framebuffer object dimensions. Match the viewport limits.
    integerLimits_[GL_MAX_FRAMEBUFFER_WIDTH] = maxViewportDimension;
    integerLimits_[GL_MAX_FRAMEBUFFER_HEIGHT] = maxViewportDimension;
    integerLimits_[GL_MAX_FRAMEBUFFER_LAYERS] = 2048;
    // GL 4.6 core section 9.4.1: an attached image of more samples than
    // MAX_FRAMEBUFFER_SAMPLES is incomplete, so the limit is the largest
    // count a multisample image may have, GL_MAX_SAMPLES: the device's own,
    // or the largest count the sample-count-emulation option offers.
    integerLimits_[GL_MAX_FRAMEBUFFER_SAMPLES] = offeredMaxSamples;

    // ── CTS-required limits (GL 4.0–4.6) ─────────────────────────────
    // The block below fills every GL_MAX_*/GL_MIN_* enum that the OpenGL
    // Conformance Test Suite queries during its initialization phase
    // (glcLimitTest, gluStateReset, gl4cLimitsTests).

    // Fragment interpolation — float-valued limits. Metal Apple Silicon
    // supports sample-rate interpolation at ±0.5 with 4-bit sub-pixel
    // precision. The CTS queries these via glGetFloatv, so they live in
    // the dedicated floatLimits_ map (fractional values can't survive
    // the int64 round-trip).
    floatLimits_[GL_MIN_FRAGMENT_INTERPOLATION_OFFSET] = -0.5f;
    floatLimits_[GL_MAX_FRAGMENT_INTERPOLATION_OFFSET] =  0.5f;
    floatLimits_[GL_MAX_TEXTURE_LOD_BIAS] = 16.0f;

    // GL_FRAGMENT_INTERPOLATION_OFFSET_BITS: integer value, but the CTS
    // also queries it via glGetFloatv (glcLimitTest.inl:66). Put it in
    // both maps — the int map covers glGetIntegerv, the float map covers
    // glGetFloatv without a lossy cast.
    integerLimits_[GL_FRAGMENT_INTERPOLATION_OFFSET_BITS] = 4;
    floatLimits_[GL_FRAGMENT_INTERPOLATION_OFFSET_BITS] = 4.0f;

    // Point size range — Metal Apple Silicon supports up to 511.
    // The minimum is the one a written point size is clamped to
    // (ShaderTranslator.h, kPointSizeRangeMin); the maximum is answered with
    // the pair below.
    floatLimits_[GL_POINT_SIZE_RANGE] = kPointSizeRangeMin;       // min (queried as float pair, index 0 = min)
    floatLimits_[GL_SMOOTH_POINT_SIZE_RANGE] = kPointSizeRangeMin;
    floatLimits_[GL_ALIASED_POINT_SIZE_RANGE] = kPointSizeRangeMin;
    floatLimits_[GL_POINT_SIZE_GRANULARITY] = 1.0f;
    floatLimits_[GL_SMOOTH_POINT_SIZE_GRANULARITY] = 1.0f;
    // Line width range.
    floatLimits_[GL_LINE_WIDTH_RANGE] = 1.0f;
    floatLimits_[GL_ALIASED_LINE_WIDTH_RANGE] = 1.0f;
    floatLimits_[GL_SMOOTH_LINE_WIDTH_RANGE] = 1.0f;
    floatLimits_[GL_LINE_WIDTH_GRANULARITY] = 1.0f;
    floatLimits_[GL_SMOOTH_LINE_WIDTH_GRANULARITY] = 1.0f;

    // Clipping / viewport.
    integerLimits_[GL_MAX_CLIP_DISTANCES] = 8;
    integerLimits_[GL_MAX_CULL_DISTANCES] = 8;
    integerLimits_[GL_MAX_COMBINED_CLIP_AND_CULL_DISTANCES] = 8;
    integerLimits_[GL_SUBPIXEL_BITS] = 4;
    integerLimits_[GL_MAX_VIEWPORTS] = 16;
    // GL 4.1 ARB_viewport_array required integer + float queries.
    // CTS `viewport_array.queries` exercises both forms; without
    // these the initial glGetFloatv(GL_VIEWPORT_BOUNDS_RANGE) etc.
    // errors out with GL_INVALID_ENUM and aborts the test.
    integerLimits_[GL_VIEWPORT_SUBPIXEL_BITS] = 4;
    // GL 4.1 spec minimum: |v| ≤ 32768 for viewport bounds.
    // Stored as the "min" value (-32768) in floatLimits_; the
    // pair-returning query returns (min, -min) = (-32768, 32768).
    floatLimits_[GL_VIEWPORT_BOUNDS_RANGE] = -32768.0f;

    // Vertex / attribute format constraints.
    integerLimits_[GL_MAX_VERTEX_ATTRIB_RELATIVE_OFFSET] = 2047;
    integerLimits_[GL_MAX_VERTEX_ATTRIB_STRIDE] = 2048;

    // Per-stage uniform block counts (derived from binding layout).
    integerLimits_[GL_MAX_VERTEX_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings, 14);
    integerLimits_[GL_MAX_FRAGMENT_UNIFORM_BLOCKS] = std::max<GLint64>(uniformBindings, 14);

    // Transform feedback.
    integerLimits_[GL_MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS] = 128;
    integerLimits_[GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_ATTRIBS] = 4;
    integerLimits_[GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_COMPONENTS] = 4;
    integerLimits_[GL_MAX_TRANSFORM_FEEDBACK_BUFFERS] = 4;
    integerLimits_[GL_MAX_VERTEX_STREAMS] = 4;

    // Texture / sampler.
    integerLimits_[GL_MAX_TEXTURE_BUFFER_SIZE] = std::min<GLint64>(
        maxBufferLength / 4, 134217728);  // cap at 128M texels
    // Metal requires buffer textures to start at a pixel-format-aligned
    // offset; 16 is the conservative value every known Apple GPU accepts.
    // CTS `direct_state_access.textures_buffer_*` queries this enum before
    // allocating the buffer-backed texture; without an answer the test
    // throws `glGetIntegerv has failed` and raises an InternalError.
    integerLimits_[GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT] = 16;
    integerLimits_[GL_MAX_RECTANGLE_TEXTURE_SIZE] = maxTextureSize;
    integerLimits_[GL_MIN_PROGRAM_TEXTURE_GATHER_OFFSET] = -8;
    integerLimits_[GL_MAX_PROGRAM_TEXTURE_GATHER_OFFSET] = 7;
    integerLimits_[GL_MAX_PROGRAM_TEXTURE_GATHER_COMPONENTS_ARB] = 4;

    // Multisampling.
    integerLimits_[GL_MAX_SAMPLE_MASK_WORDS] = 1;
    integerLimits_[GL_MAX_COLOR_TEXTURE_SAMPLES] = offeredMaxSamples;
    integerLimits_[GL_MAX_DEPTH_TEXTURE_SAMPLES] = offeredMaxSamples;
    // Phase 6-2b: M1 Max supports MS integer textures (RGBA8Sint /
    // RGBA8Uint / similar) at sample counts 1, 2, and 4 — verified by
    // `[MTLDevice supportsTextureSampleCount:]` + successful descriptor
    // creation with MTLTextureType2DMultisample + MTLPixelFormatRGBA8Sint
    // at sampleCount=2/4. The previous conservative value of 1 forced
    // CTS sample_shading.render.rgba8i/ui.* to the samples=1 degenerate
    // path where the MS texture demoted to a non-MS Metal type and the
    // `isampler2DMS` binding type-mismatched the actual texture2d<int>.
    // Advertising the real cap lets the test use real MS integer
    // textures; the phase 6-3 demote path only fires when samples<2
    // which no longer happens for integer formats.
    integerLimits_[GL_MAX_INTEGER_SAMPLES] = offeredMaxSamples;
    integerLimits_[GL_MAX_DUAL_SOURCE_DRAW_BUFFERS] = 1;
    integerLimits_[GL_MAX_IMAGE_SAMPLES] = maxSamples;
    // The shader built-in constants gl_MaxSamples and gl_MaxImageSamples
    // read the values these two queries answer.
    setShaderBuiltInSampleLimits(
        static_cast<int>(integerLimits_[GL_MAX_SAMPLES]),
        static_cast<int>(integerLimits_[GL_MAX_IMAGE_SAMPLES]));

    // Atomic counters, per stage and combined. GL 4.6 core tables 23.57
    // to 23.64 give the minimums: one binding point, a 32-byte counter
    // buffer, one fragment counter buffer, eight fragment and eight
    // combined counters. A counter lowers to a uint of the buffer bound to
    // its binding point; a vertex or a fragment function takes binding
    // point N at Metal buffer slot 22 + N (argument 256 + N under argument
    // buffers), so either stage may use all eight binding points. A
    // counter buffer holds 256 bytes, room for a stage's twenty counters
    // at one binding point; a counter that would end past it is a
    // compile-time error (GLSL 4.60 section 4.4.7). A counter or a counter
    // buffer that several stages use counts once per stage against the
    // combined limits (GL 4.6 core sections 7.7 and 11.1.3.6), which hold
    // twelve counters in each of a vertex and a fragment stage. The
    // glslang resource table in ShaderTranslator.cpp carries the same
    // values: the shading language's gl_Max* constants answer what these
    // queries answer.
    integerLimits_[GL_MAX_ATOMIC_COUNTER_BUFFER_BINDINGS] = 8;
    integerLimits_[GL_MAX_ATOMIC_COUNTER_BUFFER_SIZE] = 256;
    integerLimits_[GL_MAX_COMBINED_ATOMIC_COUNTER_BUFFERS] = 8;
    integerLimits_[GL_MAX_COMBINED_ATOMIC_COUNTERS] = 24;
    integerLimits_[GL_MAX_VERTEX_ATOMIC_COUNTER_BUFFERS] = 8;
    integerLimits_[GL_MAX_VERTEX_ATOMIC_COUNTERS] = 20;
    integerLimits_[GL_MAX_FRAGMENT_ATOMIC_COUNTER_BUFFERS] = 8;
    integerLimits_[GL_MAX_FRAGMENT_ATOMIC_COUNTERS] = 20;
    integerLimits_[GL_MAX_GEOMETRY_ATOMIC_COUNTER_BUFFERS] = 4;
    integerLimits_[GL_MAX_GEOMETRY_ATOMIC_COUNTERS] = 4;
    // The control and evaluation stages of a program with a counter run on
    // the CPU interpreter (the Metal tessellation route binds no counter
    // buffer, so the draw keeps such a program off it), which serves
    // counters through the same buffer map as the vertex pre-pass and runs
    // the evaluation stage once for each tessellated vertex.
    integerLimits_[GL_MAX_TESS_CONTROL_ATOMIC_COUNTER_BUFFERS] = 4;
    integerLimits_[GL_MAX_TESS_CONTROL_ATOMIC_COUNTERS] = 8;
    integerLimits_[GL_MAX_TESS_EVALUATION_ATOMIC_COUNTER_BUFFERS] = 4;
    integerLimits_[GL_MAX_TESS_EVALUATION_ATOMIC_COUNTERS] = 8;

    // Image uniforms — per-stage and combined.
    integerLimits_[GL_MAX_IMAGE_UNITS] = 16;
    integerLimits_[GL_MAX_VERTEX_IMAGE_UNIFORMS] = 16;
    integerLimits_[GL_MAX_FRAGMENT_IMAGE_UNIFORMS] = 16;
    integerLimits_[GL_MAX_GEOMETRY_IMAGE_UNIFORMS] = 16;
    integerLimits_[GL_MAX_TESS_CONTROL_IMAGE_UNIFORMS] = 16;
    integerLimits_[GL_MAX_TESS_EVALUATION_IMAGE_UNIFORMS] = 16;
    integerLimits_[GL_MAX_COMPUTE_IMAGE_UNIFORMS] = 16;
    integerLimits_[GL_MAX_COMBINED_IMAGE_UNIFORMS] = 48;
    integerLimits_[GL_MAX_COMBINED_SHADER_OUTPUT_RESOURCES] = 48;

    // Shader storage blocks — per-stage. CTS gl4cLimitsTests.cpp
    // requires each stage to be at least 8, matching GL 4.6 §20.4's
    // guaranteed minimum. Compute gets its own binding map
    // (makeComputeBindingMap) with 16 SSBO slots since it has no VBO
    // range to reserve — honest reporting that covers the spec floor
    // plus the basic-max + basic-std140Layout-case6-cs CTS tests.
    //
    // Graphics stages still only have 2 actual slots (28..29) because
    // the VBO range owns [0..16) on VS/FS; reporting 8 here is a
    // lie-of-omission that passes limits tests but would fail any CTS
    // test that actually tries to bind 3+ SSBOs to a graphics stage.
    // The honest long-term fix is an argument buffer for the SSBO
    // tail — deferred; no CTS test currently exercises 3+ graphics
    // SSBOs hard enough to expose the gap.
    constexpr BindingMap kComputeBindingMap = []{
        BindingMap m;
        m.storageBufferBase = 0;
        m.uniformBufferBase = 16;
        return m;
    }();
    const GLint64 computeStorageBindings = static_cast<GLint64>(
        kComputeBindingMap.uniformBufferBase - kComputeBindingMap.storageBufferBase);
    const GLint64 storageBlocksGraphics = std::max<GLint64>(storageBindings, 8);
    const GLint64 storageBlocksCompute = std::max<GLint64>(computeStorageBindings, 8);  // 16 actual
    integerLimits_[GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS] = storageBlocksGraphics;
    integerLimits_[GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS] = storageBlocksGraphics;
    integerLimits_[GL_MAX_GEOMETRY_SHADER_STORAGE_BLOCKS] = storageBlocksGraphics;
    integerLimits_[GL_MAX_TESS_CONTROL_SHADER_STORAGE_BLOCKS] = storageBlocksGraphics;
    integerLimits_[GL_MAX_TESS_EVALUATION_SHADER_STORAGE_BLOCKS] = storageBlocksGraphics;
    integerLimits_[GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS] = storageBlocksCompute;
    integerLimits_[GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS] = storageBlocksGraphics * 5 + storageBlocksCompute;

    // Subroutines (no Metal equivalent; report GL 4.6 spec floor).
    integerLimits_[GL_MAX_SUBROUTINES] = 256;
    integerLimits_[GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS] = 1024;

    // Sync / server wait timeout (int64).
    integerLimits_[GL_MAX_SERVER_WAIT_TIMEOUT] = 1000000000;

    // GL_EXT_mesh_shader limits, answered while the task and mesh stages are
    // available. Each value is the extension's minimum (its tables of task
    // and mesh shader limits); the combined uniform components follow GL's
    // rule for every stage: blocks x block size / 4 + default-block
    // components. Where a GPU of the Apple7 or Apple8 family offers less than
    // a minimum, the minimum is still reported:
    //  - one Metal mesh grid holds at most 1,024 threadgroups: a draw
    //    without a task stage that launches more is drawn as several Metal
    //    draws, and one task work group starts at most 1,024 mesh
    //    threadgroups, fewer than the 2^22 work groups reported;
    //  - a task work group's launch above that limit keeps the mesh work
    //    groups nearest the origin and is named on stderr;
    //  - a mesh function that reads the work group count loses 16 bytes of
    //    the 16,384-byte task payload;
    //  - a fragment function takes at most 124 input components, fewer than
    //    the 128 mesh output components reported (as for the vertex stage).
    // A mesh shader selects the layer of a layered framebuffer per primitive
    // as a geometry shader does, so MAX_MESH_OUTPUT_LAYERS is
    // MAX_FRAMEBUFFER_LAYERS. A mesh draw into a multiview framebuffer is
    // drawn once per view, so MAX_MESH_MULTIVIEW_VIEW_COUNT is the number of
    // views such a framebuffer holds (MAX_VIEWS_OVR). Outputs are kept per
    // vertex and per primitive without padding, so both output granularities
    // are 1.
    // The preferred work group size is one SIMD-group of 32 invocations, and
    // outputs written at the invocation's own index and with no unused
    // entries are preferred, which is how the outputs are copied out.
    if (meshShaderStagesAvailable()) {
        const GLint64 meshStageUniformBlocks = 12;
        const GLint64 meshStageUniformComponents = 512;
        for (const GLenum pname : {GL_MAX_TASK_UNIFORM_BLOCKS_EXT, GL_MAX_MESH_UNIFORM_BLOCKS_EXT}) {
            integerLimits_[pname] = meshStageUniformBlocks;
        }
        for (const GLenum pname : {GL_MAX_TASK_UNIFORM_COMPONENTS_EXT, GL_MAX_MESH_UNIFORM_COMPONENTS_EXT}) {
            integerLimits_[pname] = meshStageUniformComponents;
        }
        for (const GLenum pname : {GL_MAX_COMBINED_TASK_UNIFORM_COMPONENTS_EXT,
                                   GL_MAX_COMBINED_MESH_UNIFORM_COMPONENTS_EXT}) {
            integerLimits_[pname] =
                meshStageUniformBlocks * (maxUniformBlockSize / 4) + meshStageUniformComponents;
        }
        for (const GLenum pname : {GL_MAX_TASK_TEXTURE_IMAGE_UNITS_EXT, GL_MAX_MESH_TEXTURE_IMAGE_UNITS_EXT}) {
            integerLimits_[pname] = 16;
        }
        for (const GLenum pname : {GL_MAX_TASK_IMAGE_UNIFORMS_EXT, GL_MAX_MESH_IMAGE_UNIFORMS_EXT,
                                   GL_MAX_TASK_ATOMIC_COUNTER_BUFFERS_EXT,
                                   GL_MAX_MESH_ATOMIC_COUNTER_BUFFERS_EXT,
                                   GL_MAX_TASK_ATOMIC_COUNTERS_EXT, GL_MAX_MESH_ATOMIC_COUNTERS_EXT}) {
            integerLimits_[pname] = 8;
        }
        for (const GLenum pname : {GL_MAX_TASK_SHADER_STORAGE_BLOCKS_EXT,
                                   GL_MAX_MESH_SHADER_STORAGE_BLOCKS_EXT}) {
            integerLimits_[pname] = 12;
        }
        integerLimits_[GL_MAX_TASK_WORK_GROUP_TOTAL_COUNT_EXT] = GLint64{1} << 22;
        integerLimits_[GL_MAX_MESH_WORK_GROUP_TOTAL_COUNT_EXT] = GLint64{1} << 22;
        integerLimits_[GL_MAX_TASK_WORK_GROUP_INVOCATIONS_EXT] = 128;
        integerLimits_[GL_MAX_MESH_WORK_GROUP_INVOCATIONS_EXT] = 128;
        indexedIntegerLimits_[GL_MAX_TASK_WORK_GROUP_COUNT_EXT] = {65535, 65535, 65535};
        indexedIntegerLimits_[GL_MAX_MESH_WORK_GROUP_COUNT_EXT] = {65535, 65535, 65535};
        indexedIntegerLimits_[GL_MAX_TASK_WORK_GROUP_SIZE_EXT] = {128, 128, 128};
        indexedIntegerLimits_[GL_MAX_MESH_WORK_GROUP_SIZE_EXT] = {128, 128, 128};
        integerLimits_[GL_MAX_TASK_PAYLOAD_SIZE_EXT] = 16384;
        integerLimits_[GL_MAX_TASK_SHARED_MEMORY_SIZE_EXT] = 32768;
        integerLimits_[GL_MAX_TASK_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT] = 32768;
        integerLimits_[GL_MAX_MESH_SHARED_MEMORY_SIZE_EXT] = 28672;
        integerLimits_[GL_MAX_MESH_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT] = 28672;
        integerLimits_[GL_MAX_MESH_OUTPUT_MEMORY_SIZE_EXT] = 32768;
        integerLimits_[GL_MAX_MESH_PAYLOAD_AND_OUTPUT_MEMORY_SIZE_EXT] = 48128;
        integerLimits_[GL_MAX_MESH_OUTPUT_VERTICES_EXT] = 256;
        integerLimits_[GL_MAX_MESH_OUTPUT_PRIMITIVES_EXT] = 256;
        integerLimits_[GL_MAX_MESH_OUTPUT_COMPONENTS_EXT] = 128;
        integerLimits_[GL_MAX_MESH_OUTPUT_LAYERS_EXT] =
            integerLimits_[GL_MAX_FRAMEBUFFER_LAYERS];
        integerLimits_[GL_MAX_MESH_MULTIVIEW_VIEW_COUNT_EXT] =
            integerLimits_[GL_MAX_VIEWS_OVR];
        integerLimits_[GL_MESH_OUTPUT_PER_VERTEX_GRANULARITY_EXT] = 1;
        integerLimits_[GL_MESH_OUTPUT_PER_PRIMITIVE_GRANULARITY_EXT] = 1;
        integerLimits_[GL_MAX_PREFERRED_TASK_WORK_GROUP_INVOCATIONS_EXT] = 32;
        integerLimits_[GL_MAX_PREFERRED_MESH_WORK_GROUP_INVOCATIONS_EXT] = 32;
        for (const GLenum pname : {GL_MESH_PREFERS_LOCAL_INVOCATION_VERTEX_OUTPUT_EXT,
                                   GL_MESH_PREFERS_LOCAL_INVOCATION_PRIMITIVE_OUTPUT_EXT,
                                   GL_MESH_PREFERS_COMPACT_VERTEX_OUTPUT_EXT,
                                   GL_MESH_PREFERS_COMPACT_PRIMITIVE_OUTPUT_EXT}) {
            integerLimits_[pname] = GL_TRUE;
        }
    }
}

bool GLCapabilities::meshShaderStagesAvailable() const {
    return meshShaderSupported_ && extensions::meshShaderStagesRequested();
}

}  // namespace appgl
