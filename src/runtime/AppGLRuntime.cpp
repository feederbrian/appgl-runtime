#include "AppGLRuntime.h"

#include "AppGLEnv.h"
#include "AppGLExternalObjects.h"
#include "AppGLFeatureFlags.h"
#include "AppGLMemoryPressure.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <functional>
#include <limits>
#include <sstream>
#include <unistd.h>
#include <unordered_set>
#include <utility>

#include "../../include/AppGL/AppGL.h"
#include "../caps/GLCapabilities.h"
#include "../context/AppGLCommandReasons.h"
#include "../extensions/ExtensionAdvertising.h"
#include "../loader/DispatchInstall.h"
#include "../objects/GLObjectStore.h"
#include "../shared/JsonUtil.h"
#include "../state/GLStateTracker.h"
#include "AppGLProfile.h"

// Phase 8X Group 4d follow-up⁶ — compat-profile upload aliases. These
// enums were removed from the core profile in GL 3.2, so glcorearb.h does
// not expose them. AppGL still accepts them at the driver edge because
// font caches (FreeType, stb_truetype, BAR's glyph atlases) allocate
// GL_ALPHA8 / GL_LUMINANCE8 / GL_LUMINANCE8_ALPHA8 textures through
// glTexImage2D and upload single-channel glyph coverage bytes. The same
// #ifndef guards are used by GLCapabilities.mm to keep both sides of the
// upload path in sync without polluting the public glcorearb.h surface.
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
#ifndef GL_INTENSITY
#define GL_INTENSITY 0x8049
#endif
#ifndef GL_INTENSITY4
#define GL_INTENSITY4 0x804A
#endif
#ifndef GL_INTENSITY8
#define GL_INTENSITY8 0x804B
#endif
#ifndef GL_ALPHA8UI_EXT
#define GL_ALPHA8UI_EXT 0x8D7E
#endif
#ifndef GL_INTENSITY8UI_EXT
#define GL_INTENSITY8UI_EXT 0x8D7F
#endif
#ifndef GL_LUMINANCE8UI_EXT
#define GL_LUMINANCE8UI_EXT 0x8D80
#endif
#ifndef GL_LUMINANCE_ALPHA8UI_EXT
#define GL_LUMINANCE_ALPHA8UI_EXT 0x8D81
#endif
#ifndef GL_ALPHA8I_EXT
#define GL_ALPHA8I_EXT 0x8D90
#endif
#ifndef GL_INTENSITY8I_EXT
#define GL_INTENSITY8I_EXT 0x8D91
#endif
#ifndef GL_LUMINANCE8I_EXT
#define GL_LUMINANCE8I_EXT 0x8D92
#endif
#ifndef GL_LUMINANCE_ALPHA8I_EXT
#define GL_LUMINANCE_ALPHA8I_EXT 0x8D93
#endif
// EXT_texture_snorm — the unsized rows and the legacy ALPHA / LUMINANCE /
// LUMINANCE_ALPHA / INTENSITY signed-normalized rows (not in the core header).
#ifndef GL_RED_SNORM
#define GL_RED_SNORM 0x8F90
#define GL_RG_SNORM 0x8F91
#define GL_RGB_SNORM 0x8F92
#define GL_RGBA_SNORM 0x8F93
#endif
#ifndef GL_ALPHA_SNORM
#define GL_ALPHA_SNORM 0x9010
#define GL_LUMINANCE_SNORM 0x9011
#define GL_LUMINANCE_ALPHA_SNORM 0x9012
#define GL_INTENSITY_SNORM 0x9013
#define GL_ALPHA8_SNORM 0x9014
#define GL_LUMINANCE8_SNORM 0x9015
#define GL_LUMINANCE8_ALPHA8_SNORM 0x9016
#define GL_INTENSITY8_SNORM 0x9017
#define GL_ALPHA16_SNORM 0x9018
#define GL_LUMINANCE16_SNORM 0x9019
#define GL_LUMINANCE16_ALPHA16_SNORM 0x901A
#define GL_INTENSITY16_SNORM 0x901B
#endif
// R1.0-c item #10 — EXT_texture_integer ALPHA / LUMINANCE / INTENSITY
// sized internal formats and their integer external upload formats. The
// 8-bit row of this table was already present; the 16- and 32-bit rows
// and all three integer external formats were missing entirely, so
// glTexImage2D(GL_ALPHA16I_EXT, ...) fell through the upload validator
// and dropped its payload with GL_INVALID_ENUM.
#ifndef GL_ALPHA32UI_EXT
#define GL_ALPHA32UI_EXT 0x8D72
#endif
#ifndef GL_INTENSITY32UI_EXT
#define GL_INTENSITY32UI_EXT 0x8D73
#endif
#ifndef GL_LUMINANCE32UI_EXT
#define GL_LUMINANCE32UI_EXT 0x8D74
#endif
#ifndef GL_LUMINANCE_ALPHA32UI_EXT
#define GL_LUMINANCE_ALPHA32UI_EXT 0x8D75
#endif
#ifndef GL_ALPHA16UI_EXT
#define GL_ALPHA16UI_EXT 0x8D78
#endif
#ifndef GL_INTENSITY16UI_EXT
#define GL_INTENSITY16UI_EXT 0x8D79
#endif
#ifndef GL_LUMINANCE16UI_EXT
#define GL_LUMINANCE16UI_EXT 0x8D7A
#endif
#ifndef GL_LUMINANCE_ALPHA16UI_EXT
#define GL_LUMINANCE_ALPHA16UI_EXT 0x8D7B
#endif
#ifndef GL_ALPHA32I_EXT
#define GL_ALPHA32I_EXT 0x8D84
#endif
#ifndef GL_INTENSITY32I_EXT
#define GL_INTENSITY32I_EXT 0x8D85
#endif
#ifndef GL_LUMINANCE32I_EXT
#define GL_LUMINANCE32I_EXT 0x8D86
#endif
#ifndef GL_LUMINANCE_ALPHA32I_EXT
#define GL_LUMINANCE_ALPHA32I_EXT 0x8D87
#endif
#ifndef GL_ALPHA16I_EXT
#define GL_ALPHA16I_EXT 0x8D8A
#endif
#ifndef GL_INTENSITY16I_EXT
#define GL_INTENSITY16I_EXT 0x8D8B
#endif
#ifndef GL_LUMINANCE16I_EXT
#define GL_LUMINANCE16I_EXT 0x8D8C
#endif
#ifndef GL_LUMINANCE_ALPHA16I_EXT
#define GL_LUMINANCE_ALPHA16I_EXT 0x8D8D
#endif
#ifndef GL_ALPHA_INTEGER_EXT
#define GL_ALPHA_INTEGER_EXT 0x8D97
#endif
#ifndef GL_LUMINANCE_INTEGER_EXT
#define GL_LUMINANCE_INTEGER_EXT 0x8D9C
#endif
#ifndef GL_LUMINANCE_ALPHA_INTEGER_EXT
#define GL_LUMINANCE_ALPHA_INTEGER_EXT 0x8D9D
#endif
#ifndef GL_INTENSITY12
#define GL_INTENSITY12 0x804C
#endif
#ifndef GL_INTENSITY16
#define GL_INTENSITY16 0x804D
#endif
#ifndef GL_ABGR_EXT
#define GL_ABGR_EXT 0x8000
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
// EXT_texture_sRGB's generic compressed sRGB luminance formats.
#ifndef GL_COMPRESSED_SLUMINANCE
#define GL_COMPRESSED_SLUMINANCE 0x8C4A
#endif
#ifndef GL_COMPRESSED_SLUMINANCE_ALPHA
#define GL_COMPRESSED_SLUMINANCE_ALPHA 0x8C4B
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
#ifndef GL_QUAD_STRIP
#define GL_QUAD_STRIP 0x0008
#endif
#ifndef GL_POLYGON
#define GL_POLYGON 0x0009
#endif
#ifndef GL_GENERATE_MIPMAP
#define GL_GENERATE_MIPMAP 0x8191
#endif
#ifndef GL_GENERATE_MIPMAP_HINT
#define GL_GENERATE_MIPMAP_HINT 0x8192
#endif
#ifndef GL_DEPTH_TEXTURE_MODE
#define GL_DEPTH_TEXTURE_MODE 0x884B
#endif
#ifndef GL_COLOR_INDEX
#define GL_COLOR_INDEX 0x1900
#endif
#ifndef GL_BITMAP
#define GL_BITMAP 0x1A00
#endif

namespace appgl {

namespace {
thread_local GLContext* gCurrentContext = nullptr;
constexpr const char* kBootstrapTestId = "bootstrap.clear-loop";
constexpr const char* kPhaseAStateTestId = "phase-a.state";
constexpr const char* kPhaseADebugTestId = "phase-a.debug";
constexpr const char* kPhaseABufferTestId = "phase-a.buffers";
constexpr const char* kPhaseAVertexInputTestId = "phase-a.vertex-input";
constexpr const char* kPhaseATextureTestId = "phase-a.textures";
constexpr const char* kPhaseAFramebufferTestId = "phase-a.framebuffers";
constexpr const char* kPhaseAShaderTestId = "phase-a.shaders";
constexpr const char* kPhaseAProgramTestId = "phase-a.programs";
constexpr const char* kPhaseADrawTestId = "phase-a.draw";
constexpr GLuint kPhaseAMaxDrawBuffers = 8;
// Per-target maximum indexed buffer bindings. Must match the
// values advertised via GL_MAX_* queries in GLCapabilities — a
// lower dispatch-layer cap rejects spec-legal binding indices as
// INVALID_VALUE (CTS `shader_atomic_counter_ops_tests.*` binds
// ATOMIC_COUNTER_BUFFER at index 1, our cap says 8).
GLuint maxIndexedBindings(GLenum target) {
    switch (target) {
        case GL_TRANSFORM_FEEDBACK_BUFFER: return 4;   // GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_ATTRIBS
        case GL_UNIFORM_BUFFER:            return 84;  // GL_MAX_UNIFORM_BUFFER_BINDINGS
        case GL_ATOMIC_COUNTER_BUFFER:     return 8;   // GL_MAX_ATOMIC_COUNTER_BUFFER_BINDINGS
        case GL_SHADER_STORAGE_BUFFER:     return 16;  // GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS
        default: return 0;
    }
}
// Must match the cap reported via GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS in
// GLCapabilities (currently 144). CTS state reset iterates the reported cap
// via glActiveTexture(GL_TEXTURE0 + ndx) — a lower validator cap makes the
// loop blow up with GL_INVALID_ENUM and skips subsequent state reset steps.
constexpr GLuint kPhaseAMaxTextureUnits = 144;

GLContext* requireCurrentContext(std::string_view functionName) {
    auto* context = Runtime::shared().currentContext();
    if (context == nullptr) {
        Runtime::shared().recordBootstrapTrace(
            std::string(functionName) + ": no current context"
        );
    }
    return context;
}

// GL 4.6 compatibility section 21.4: while a display list is compiled, a
// command that section 21.4.1 does not name is placed in the list. In
// COMPILE mode it is not executed: `command` runs the entry point again,
// with its checks and errors, when the list is called. In
// COMPILE_AND_EXECUTE mode it also runs now. True when the caller must
// not run the command now.
template <typename Command>
bool placeCommandInList(GLContext* context, Command command) {
    return context->displayListCompiling() &&
           context->recordDisplayListCallback(
               [command](GLContext&) { command(); });
}

std::string formatFloat(GLfloat value) {
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(3);
    stream << value;
    return stream.str();
}

// Phase 8X Group 4d follow-up¹¹ — §Tertiary upload-rejection warning
// helper. `glTexImage2D` / `glTexSubImage2D` silently push
// GL_INVALID_ENUM when the caller hands them a `format` or `type`
// outside `isValidTextureUploadFormat` / `isValidTextureUploadType`
// (see AppGLRuntime.cpp:587+). On the GL error queue this shows up
// as a validation error but does not appear in the stderr capture
// BAR is grepping — so if Recoil uses `GL_UNSIGNED_INT_8_8_8_8_REV`
// or `GL_BGRA` for its glyph atlases the rejection is invisible in
// the log stream and the glyph bytes vanish without a trace.
//
// This emits one `[GL] WARNING:` stderr line the first time each
// distinct `(functionName, format, type, internalFormat)` tuple
// is rejected, so BAR can see which uploads are being dropped at
// the validator edge. Downstream of this function, execution still
// returns normally after `recordValidationError`.
void warnUploadRejectionOnce(const char* functionName,
                             GLenum format,
                             GLenum type,
                             GLenum internalFormat) {
    static std::unordered_set<std::uint64_t> warned;
    const std::uint64_t key =
        (static_cast<std::uint64_t>(std::hash<std::string>{}(functionName)) << 48)
        ^ (static_cast<std::uint64_t>(internalFormat) << 32)
        ^ (static_cast<std::uint64_t>(format) << 16)
        ^ static_cast<std::uint64_t>(type);
    if (warned.insert(key).second) {
        std::fprintf(stderr,
                     "[GL] WARNING: upload-rejection %s"
                     " internalFormat=0x%04X format=0x%04X type=0x%04X — "
                     "combination is outside the Phase A RGBA8 validator;"
                     " byte payload dropped at the entry point."
                     " Phase 8X Group 4d follow-up¹¹.\n",
                     functionName,
                     static_cast<unsigned>(internalFormat),
                     static_cast<unsigned>(format),
                     static_cast<unsigned>(type));
        std::fflush(stderr);
    }
}

void recordValidationError(GLContext* context, std::string_view functionName, GLenum error, std::string_view message) {
    if (context == nullptr) {
        return;
    }
    // Landing C 3g: pushError now forwards into Runtime::recordError so
    // the single call reaches both the per-context GL error queue and the
    // runtime diagnostics ring buffer. No more double-pushing.
    context->pushError(error, functionName, message);
    context->emitDebugMessage(
        GL_DEBUG_SOURCE_API,
        GL_DEBUG_TYPE_ERROR,
        2,
        GL_DEBUG_SEVERITY_HIGH,
        std::string(functionName) + ": " + std::string(message)
    );
    Runtime::shared().recordBootstrapTrace(
        std::string(functionName) + " -> error " + std::to_string(error) + ": " + std::string(message)
    );
}

void markStateFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseAStateTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

#ifndef GL_LINE_STIPPLE
#define GL_LINE_STIPPLE 0x0B24
#endif
// R1.0-c item #14 — compat-profile antialiasing/stipple enables. These are
// real GL 1.0 caps (GL 4.6 compatibility §17.3.3 "Antialiasing", §14.6.2
// "Polygon Stipple") that the enable allowlist never listed, so
// glEnable/glDisable/glIsEnabled pushed GL_INVALID_ENUM for them. They are
// tracked state with no Metal-side rasteriser effect: point antialiasing is
// spec-ignored while a multisample buffer is bound (§14.4.1), which is
// exactly what ext_framebuffer_multisample-point-smooth asserts.
#ifndef GL_POINT_SMOOTH
#define GL_POINT_SMOOTH 0x0B10
#endif
#ifndef GL_POLYGON_STIPPLE
#define GL_POLYGON_STIPPLE 0x0B42
#endif
#ifndef GL_POINT_SMOOTH_HINT
#define GL_POINT_SMOOTH_HINT 0x0C51
#endif
#ifndef GL_PERSPECTIVE_CORRECTION_HINT
#define GL_PERSPECTIVE_CORRECTION_HINT 0x0C50
#endif
#ifndef GL_FOG_HINT
#define GL_FOG_HINT 0x0C54
#endif

// Phase A state mirror allowlist — every cap that glEnable/glDisable/glIsEnabled
// accepts without raising GL_INVALID_ENUM. Keeping this list explicit means BAR's
// audit can cross-reference which caps are supported against their InitGLState
// call sites. New caps land here as soon as a real engine call site needs them.
//
// Supported groups:
//   Raster/blending   : GL_BLEND, GL_CULL_FACE, GL_DEPTH_TEST, GL_STENCIL_TEST,
//                       GL_SCISSOR_TEST, GL_DITHER, GL_FRAMEBUFFER_SRGB,
//                       GL_COLOR_LOGIC_OP
//   Polygon offsets   : GL_POLYGON_OFFSET_{FILL,LINE,POINT}
//   Primitive restart : GL_PRIMITIVE_RESTART, GL_PRIMITIVE_RESTART_FIXED_INDEX
//   Point/line/smooth : GL_PROGRAM_POINT_SIZE, GL_LINE_SMOOTH,
//                       GL_LINE_STIPPLE, GL_POLYGON_SMOOTH
//   MSAA              : GL_MULTISAMPLE, GL_SAMPLE_{ALPHA_TO_COVERAGE,
//                       ALPHA_TO_ONE,COVERAGE,MASK}
//   Transform fb      : GL_RASTERIZER_DISCARD
//   Cube map seamless : GL_TEXTURE_CUBE_MAP_SEAMLESS
//   Debug output      : GL_DEBUG_OUTPUT, GL_DEBUG_OUTPUT_SYNCHRONOUS
//   Clip distances    : GL_CLIP_DISTANCE0..GL_CLIP_DISTANCE7
//
// Anything outside this list pushes GL_INVALID_ENUM. That is the spec-correct
// behaviour for unknown caps — but the message also reports the raw enum in hex
// so the caller (or their diagnostic log) knows exactly which cap failed.
#ifndef GL_COLOR_MATERIAL
#define GL_COLOR_MATERIAL 0x0B57
#endif
#ifndef GL_COLOR_ARRAY
#define GL_COLOR_ARRAY 0x8076
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY 0x8078
#endif
#ifndef GL_FOG
#define GL_FOG 0x0B60
#endif
#ifndef GL_LIGHTING
#define GL_LIGHTING 0x0B50
#endif
#ifndef GL_NORMALIZE
#define GL_NORMALIZE 0x0BA1
#endif
#ifndef GL_RESCALE_NORMAL
#define GL_RESCALE_NORMAL 0x803A
#endif
#ifndef GL_LIGHT0
#define GL_LIGHT0 0x4000
#endif
#ifndef GL_LIGHT7
#define GL_LIGHT7 0x4007
#endif
#ifndef GL_TEXTURE_GEN_S
#define GL_TEXTURE_GEN_S 0x0C60
#endif
#ifndef GL_TEXTURE_GEN_T
#define GL_TEXTURE_GEN_T 0x0C61
#endif
#ifndef GL_TEXTURE_GEN_R
#define GL_TEXTURE_GEN_R 0x0C62
#endif
#ifndef GL_TEXTURE_GEN_Q
#define GL_TEXTURE_GEN_Q 0x0C63
#endif
#ifndef GL_MAX_TEXTURE_COORDS
#define GL_MAX_TEXTURE_COORDS 0x8871
#endif
#ifndef GL_TEXTURE_2D
#define GL_TEXTURE_2D 0x0DE1
#endif
#ifndef GL_TEXTURE_1D
#define GL_TEXTURE_1D 0x0DE0
#endif
#ifndef GL_TEXTURE_3D
#define GL_TEXTURE_3D 0x806F
#endif
#ifndef GL_VERTEX_PROGRAM_TWO_SIDE
#define GL_VERTEX_PROGRAM_TWO_SIDE 0x8643
#endif
#ifndef GL_COLOR_SUM
#define GL_COLOR_SUM 0x8458
#endif
#ifndef GL_SECONDARY_COLOR_ARRAY
#define GL_SECONDARY_COLOR_ARRAY 0x845E
#endif
#ifndef GL_NORMAL_ARRAY
#define GL_NORMAL_ARRAY 0x8075
#endif
#ifndef GL_INDEX_ARRAY
#define GL_INDEX_ARRAY 0x8077
#endif
#ifndef GL_EDGE_FLAG_ARRAY
#define GL_EDGE_FLAG_ARRAY 0x8079
#endif
#ifndef GL_FOG_COORD_ARRAY
#define GL_FOG_COORD_ARRAY 0x8457
#endif
#ifndef GL_PRIMITIVE_RESTART_NV
#define GL_PRIMITIVE_RESTART_NV 0x8558
#endif
bool isLegacyClientArrayCap(GLenum cap) {
    return cap == GL_VERTEX_ARRAY || cap == GL_COLOR_ARRAY ||
        cap == GL_TEXTURE_COORD_ARRAY || cap == GL_SECONDARY_COLOR_ARRAY;
}

bool admitsLegacyClientArrayCap(GLenum cap) {
    return isLegacyClientArrayCap(cap) &&
        appglCompatFeatureEnabled(AppGLCompatFeature::ClientArrays);
}

// GL 4.6 compatibility section 22.1 and tables 23.4 to 23.6: the enable of
// each of the eight arrays that EnableClientState and DisableClientState take
// (section 10.3.3) is state IsEnabled answers. Enable and Disable keep the
// four arrays above.
bool isLegacyClientArrayQueryCap(GLenum cap) {
    return isLegacyClientArrayCap(cap) || cap == GL_NORMAL_ARRAY ||
        cap == GL_INDEX_ARRAY || cap == GL_EDGE_FLAG_ARRAY ||
        cap == GL_FOG_COORD_ARRAY;
}

bool admitsLegacyClientArrayQueryCap(GLenum cap) {
    return isLegacyClientArrayQueryCap(cap) &&
        appglCompatFeatureEnabled(AppGLCompatFeature::ClientArrays);
}

bool isTextureGenCap(GLenum cap) {
    return cap == GL_TEXTURE_GEN_S ||
           cap == GL_TEXTURE_GEN_T ||
           cap == GL_TEXTURE_GEN_R ||
           cap == GL_TEXTURE_GEN_Q;
}

bool activeTextureUnitSupportsTexGen(GLContext& context) {
    GLint maxTextureCoords = 8;
    (void)context.capabilities().queryInteger(GL_MAX_TEXTURE_COORDS, &maxTextureCoords);
    if (maxTextureCoords <= 0) {
        maxTextureCoords = 8;
    }
    return context.state().activeTextureUnit() < static_cast<GLuint>(maxTextureCoords);
}

#ifndef GL_POINT_SPRITE
#define GL_POINT_SPRITE 0x8861
#endif
bool isValidEnableCap(GLenum cap) {
    if (cap >= GL_LIGHT0 && cap <= GL_LIGHT7) {
        return true;
    }
    if (cap >= GL_CLIP_DISTANCE0 && cap <= GL_CLIP_DISTANCE7) {
        return true;
    }
    switch (cap) {
        case GL_ALPHA_TEST:
            return appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest);
        case GL_BLEND:
        case GL_COLOR_LOGIC_OP:
        case GL_COLOR_SUM:
        case GL_CULL_FACE:
        case GL_DEBUG_OUTPUT:
        case GL_DEBUG_OUTPUT_SYNCHRONOUS:
        case GL_DEPTH_TEST:
        case GL_DITHER:
        case GL_LINE_SMOOTH:
        case GL_LINE_STIPPLE:
        case GL_COLOR_MATERIAL:
        case GL_FOG:
        case GL_LIGHTING:
        // GL 4.6 compatibility section 12.1.2: normal rescaling and
        // normalization before lighting are enabled and disabled with
        // RESCALE_NORMAL and NORMALIZE (initially disabled).
        case GL_NORMALIZE:
        case GL_RESCALE_NORMAL:
        case GL_TEXTURE_1D:
        case GL_TEXTURE_2D:
        case GL_TEXTURE_3D:
        case GL_TEXTURE_CUBE_MAP:
        // ARB_texture_rectangle adds GL_TEXTURE_RECTANGLE as a fixed-function
        // enable target alongside the others. Without it glEnable() rejected
        // the cap outright, so it never reached enabledCaps_, isEnabled() was
        // false, and the fixed-function texture resolver skipped rectangle
        // textures however its target list was written — the primitive drew
        // untextured in the current vertex colour, and the rejected call left
        // a GL_INVALID_ENUM behind for the test to trip over later.
        case GL_TEXTURE_RECTANGLE:
        case GL_TEXTURE_GEN_S:
        case GL_TEXTURE_GEN_T:
        case GL_TEXTURE_GEN_R:
        case GL_TEXTURE_GEN_Q:
        case GL_MULTISAMPLE:
        case GL_POLYGON_OFFSET_FILL:
        case GL_POLYGON_OFFSET_LINE:
        case GL_POLYGON_OFFSET_POINT:
        case GL_POLYGON_SMOOTH:
        // R1.0-c item #14. GL_POINT_SMOOTH and GL_POLYGON_STIPPLE are
        // tracked here rather than on the compat no-op list because
        // glIsEnabled must report them back: the no-op list answers
        // GL_FALSE unconditionally, which is wrong for a cap the caller
        // just enabled.
        case GL_POINT_SMOOTH:
        case GL_POLYGON_STIPPLE:
        // GL 4.6 compatibility section 14.4.1: point sprite rasterization
        // is enabled and disabled with POINT_SPRITE, and IsEnabled reports
        // it; coordinate replacement applies while it is enabled.
        case GL_POINT_SPRITE:
        case GL_PRIMITIVE_RESTART:
        case GL_PRIMITIVE_RESTART_FIXED_INDEX:
        case GL_PROGRAM_POINT_SIZE:
        case GL_VERTEX_PROGRAM_TWO_SIDE:
        case GL_RASTERIZER_DISCARD:
        case GL_SAMPLE_ALPHA_TO_COVERAGE:
        case GL_SAMPLE_ALPHA_TO_ONE:
        case GL_SAMPLE_COVERAGE:
        case GL_SAMPLE_MASK:
        case GL_SCISSOR_TEST:
        case GL_STENCIL_TEST:
        case GL_TEXTURE_CUBE_MAP_SEAMLESS:
        case GL_FRAMEBUFFER_SRGB:
        // GL 4.0 sample-rate shading. BAR's deferred-shading path probes
        // GL_SAMPLE_SHADING during its multisample-quality init step. The
        // toggle is a real core enum (added in GL_ARB_sample_shading) so
        // it belongs in the spec-valid list rather than the compat no-op
        // list. AppGL has no MSAA backend yet, so the enable simply
        // updates the state mirror without affecting the Metal pass.
        case GL_SAMPLE_SHADING:
        case GL_DEPTH_CLAMP:
        case GL_BLEND_ADVANCED_COHERENT_KHR:
            return true;
        // ARB_vertex_program and ARB_fragment_program: the program modes,
        // capabilities while their extension is advertised (a context of the
        // compatibility profile with the extension's flag on).
        case 0x8620:  // VERTEX_PROGRAM_ARB
            return appglCompatProfileEnabled() &&
                   extensions::arbVertexProgramRequested();
        case 0x8804:  // FRAGMENT_PROGRAM_ARB
            return appglCompatProfileEnabled() &&
                   extensions::arbFragmentProgramRequested();
        // ATI_fragment_shader: FRAGMENT_SHADER_ATI, the fragment shader mode,
        // initially disabled, while the extension is available.
        case 0x8920:  // FRAGMENT_SHADER_ATI
            return extensions::atiFragmentShaderAvailable();
        // INTEL_blackhole_render: BLACKHOLE_RENDER_INTEL, initially
        // disabled, while the extension is advertised.
        case 0x83FC:  // BLACKHOLE_RENDER_INTEL
            return extensions::intelBlackholeRenderRequested();
        // INTEL_conservative_rasterization: CONSERVATIVE_RASTERIZATION_INTEL,
        // initially disabled, while the extension is advertised.
        case 0x83FE:  // CONSERVATIVE_RASTERIZATION_INTEL
            return extensions::intelConservativeRasterizationRequested();
        // AMD_depth_clamp_separate: depth clamping at the near and at the
        // far plane, initially disabled, while the extension is advertised.
        case 0x901E:  // DEPTH_CLAMP_NEAR_AMD
        case 0x901F:  // DEPTH_CLAMP_FAR_AMD
            return extensions::amdDepthClampSeparateRequested();
        // EXT_depth_bounds_test: the depth bounds test, initially disabled,
        // while the extension is advertised.
        case 0x8890:  // DEPTH_BOUNDS_TEST_EXT
            return extensions::extDepthBoundsTestRequested();
        default:
            return false;
    }
}

// Compat-profile glEnable/glDisable caps that AppGL accepts as silent
// no-ops. These are GL 1.x-era state toggles whose backing pipeline
// state was removed from core (3.2+), and which AppGL has no Metal-side
// equivalent for. Compat-profile engines call glEnable/glDisable with
// these caps during initialization without checking whether they're
// supported — silently accepting them keeps boot from tripping
// GL_INVALID_ENUM on every legacy state probe.
//
// "Silent" means: no error pushed, no state mirror update, but a trace
// is still recorded so diagnostics can show that the legacy cap was
// touched. glIsEnabled returns GL_FALSE for every cap in this set
// (matches the spec semantics of a disabled compat feature).
//
// Add a cap here only when a real engine call site needs it — keeping
// the list small means future debugging still has signal from
// "unhandled cap" errors for genuinely new probes.
//
// Currently:
//   GL_ALPHA_TEST     (0x0BC0) — alpha-test stage from compat fragment pipeline
//                                outside AppGLCompatFeature::AlphaTest
//                                admission. Inside that gate it is real
//                                tracked state and not a no-op.
//   GL_LIGHTING       (0x0B50) — fixed-function lighting (compat-only since 3.1).
//   GL_LIGHT0         (0x4000) — fixed-function light 0 enable. Phase 8X
//   GL_LIGHT1         (0x4001) — fixed-function light 1 enable. Group 4d
//                                follow-up¹⁸: BAR's `LuaOpenGL::ResetGLState`
//                                at `rts/Lua/LuaOpenGL.cpp:975,1046,1047`
//                                literally calls `glDisable(GL_LIGHT0)` and
//                                `glDisable(GL_LIGHT1)` on every frame-setup
//                                pass. These enums are spec-correct per
//                                `glad.h:1170-1171` — follow-up¹⁶ traced the
//                                `0x4001` trap to this `GL_LIGHT1` call site
//                                (not `GL_PARITY`, which was a bad guess in
//                                an earlier draft). AppGL has no fixed-
//                                function lighting pipeline, so silently
//                                accepting both lights is the right answer.
//   GL_TEXTURE_GEN_S  (0x0C60) — fixed-function per-coordinate automatic
//   GL_TEXTURE_GEN_T  (0x0C61)   texture-coordinate generation. Phase 8X
//   GL_TEXTURE_GEN_R  (0x0C62)   Group 4d follow-up¹⁹ — the legacy GLSL
//   GL_TEXTURE_GEN_Q  (0x0C63)   shader rewriter unlocks `#version 120/130`
//                                desktop shaders that Spring pairs with
//                                `glDisable(GL_TEXTURE_GEN_*)` in
//                                `LuaOpenGL::ResetGLState`. The fixed-
//                                function texgen stage was dropped in
//                                core 3.2 — translated shaders compute
//                                their own texture coordinates in the
//                                vertex stage — so silent accept is the
//                                correct no-op semantic.
//   (GL_POINT_SPRITE is a tracked enable: the compatibility profile's
//   coordinate replacement applies while it is enabled.)
//   GL_MAP1_VERTEX_3  (0x0D97) — evaluator map enables used by Piglit's
//   GL_MAP1_VERTEX_4  (0x0D98)   display-list fdo31590 smoke. AppGL does
//   GL_MAP2_VERTEX_3  (0x0DB7)   not implement evaluator-generated
//   GL_MAP2_VERTEX_4  (0x0DB8)   geometry, but accepting the setup caps as
//                                no-ops preserves the test's validity focus:
//                                display-list compilation/replay must not
//                                leak INVALID_ENUM.
#ifndef GL_ALPHA_TEST
#define GL_ALPHA_TEST 0x0BC0
#endif
#ifndef GL_LIGHTING
#define GL_LIGHTING 0x0B50
#endif
#ifndef GL_NORMALIZE
#define GL_NORMALIZE 0x0BA1
#endif
#ifndef GL_LIGHT0
#define GL_LIGHT0 0x4000
#endif
#ifndef GL_LIGHT1
#define GL_LIGHT1 0x4001
#endif
#ifndef GL_LINE_STIPPLE
#define GL_LINE_STIPPLE 0x0B24
#endif
#ifndef GL_COLOR_LOGIC_OP
#define GL_COLOR_LOGIC_OP 0x0BF2
#endif
#ifndef GL_TEXTURE_GEN_S
#define GL_TEXTURE_GEN_S 0x0C60
#endif
#ifndef GL_TEXTURE_GEN_T
#define GL_TEXTURE_GEN_T 0x0C61
#endif
#ifndef GL_TEXTURE_GEN_R
#define GL_TEXTURE_GEN_R 0x0C62
#endif
#ifndef GL_TEXTURE_GEN_Q
#define GL_TEXTURE_GEN_Q 0x0C63
#endif
#ifndef GL_POINT_SPRITE
#define GL_POINT_SPRITE 0x8861
#endif
#ifndef GL_MAP1_VERTEX_3
#define GL_MAP1_VERTEX_3 0x0D97
#endif
#ifndef GL_MAP1_VERTEX_4
#define GL_MAP1_VERTEX_4 0x0D98
#endif
#ifndef GL_MAP2_VERTEX_3
#define GL_MAP2_VERTEX_3 0x0DB7
#endif
#ifndef GL_MAP2_VERTEX_4
#define GL_MAP2_VERTEX_4 0x0DB8
#endif
bool isCompatNoOpEnableCap(GLenum cap) {
    switch (cap) {
        case GL_ALPHA_TEST:
            return !appglCompatFeatureEnabled(AppGLCompatFeature::AlphaTest);
        case GL_MAP1_VERTEX_3:
        case GL_MAP1_VERTEX_4:
        case GL_MAP2_VERTEX_3:
        case GL_MAP2_VERTEX_4:
            return true;
        default:
            return false;
    }
}

// Known enums that real GL applications probe to detect attached debug tools
// even though they are not spec-valid cap arguments. These MUST still return
// GL_FALSE from glIsEnabled AND push GL_INVALID_ENUM (because that is how the
// probing app detects "no debug tool attached" — see e.g. Recoil's RenderDoc
// check at rts/Rendering/GlobalRendering.cpp:929). The tracked list exists
// purely so the diagnostic error message can flag the probe as *expected*
// rather than *unhandled cap in the state mirror*.
bool isKnownDebugToolProbeEnum(GLenum cap) {
    switch (cap) {
        // GL_DEBUG_TOOL_EXT — RenderDoc probe, spec at renderdoc.org/debug_tool.txt
        case 0x6789:
            return true;
        default:
            return false;
    }
}

// Build an error message that names the raw cap enum so diagnostic logs point
// at the exact value the caller passed. Hex is the native GL convention; the
// helper also flags known probe enums so they're recognizable in the ring.
std::string buildUnknownCapMessage(GLenum cap) {
    std::ostringstream hex;
    hex << "0x" << std::hex << std::uppercase << cap;
    if (isKnownDebugToolProbeEnum(cap)) {
        std::ostringstream out;
        out << "known debug-tool probe enum " << hex.str()
            << " (e.g. RenderDoc GL_DEBUG_TOOL_EXT; GL_INVALID_ENUM is spec-correct)";
        return out.str();
    }
    std::ostringstream out;
    out << "unknown cap enum " << hex.str()
        << " (not in Phase A state mirror allowlist)";
    return out.str();
}

bool isValidBlendFactor(GLenum factor) {
    switch (factor) {
        case GL_ZERO:
        case GL_ONE:
        case GL_SRC_COLOR:
        case GL_ONE_MINUS_SRC_COLOR:
        case GL_DST_COLOR:
        case GL_ONE_MINUS_DST_COLOR:
        case GL_SRC_ALPHA:
        case GL_ONE_MINUS_SRC_ALPHA:
        case GL_DST_ALPHA:
        case GL_ONE_MINUS_DST_ALPHA:
        case GL_CONSTANT_COLOR:
        case GL_ONE_MINUS_CONSTANT_COLOR:
        case GL_CONSTANT_ALPHA:
        case GL_ONE_MINUS_CONSTANT_ALPHA:
        case GL_SRC_ALPHA_SATURATE:
        case GL_SRC1_COLOR:
        case GL_ONE_MINUS_SRC1_COLOR:
        case GL_SRC1_ALPHA:
        case GL_ONE_MINUS_SRC1_ALPHA:
            return true;
        default:
            return false;
    }
}

bool isValidBlendEquation(GLenum equation) {
    switch (equation) {
        case GL_FUNC_ADD:
        case GL_FUNC_SUBTRACT:
        case GL_FUNC_REVERSE_SUBTRACT:
        case GL_MIN:
        case GL_MAX:
            return true;
        default:
            return false;
    }
}

bool isAdvancedBlendEquation(GLenum equation) {
    switch (equation) {
        case GL_MULTIPLY_KHR:
        case GL_SCREEN_KHR:
        case GL_OVERLAY_KHR:
        case GL_DARKEN_KHR:
        case GL_LIGHTEN_KHR:
        case GL_COLORDODGE_KHR:
        case GL_COLORBURN_KHR:
        case GL_HARDLIGHT_KHR:
        case GL_SOFTLIGHT_KHR:
        case GL_DIFFERENCE_KHR:
        case GL_EXCLUSION_KHR:
        case GL_HSL_HUE_KHR:
        case GL_HSL_SATURATION_KHR:
        case GL_HSL_COLOR_KHR:
        case GL_HSL_LUMINOSITY_KHR:
            return true;
        default:
            return false;
    }
}

bool isValidCompareFunc(GLenum func) {
    switch (func) {
        case GL_NEVER:
        case GL_LESS:
        case GL_EQUAL:
        case GL_LEQUAL:
        case GL_GREATER:
        case GL_NOTEQUAL:
        case GL_GEQUAL:
        case GL_ALWAYS:
            return true;
        default:
            return false;
    }
}

bool isValidStencilOp(GLenum op) {
    switch (op) {
        case GL_KEEP:
        case GL_ZERO:
        case GL_REPLACE:
        case GL_INCR:
        case GL_INCR_WRAP:
        case GL_DECR:
        case GL_DECR_WRAP:
        case GL_INVERT:
            return true;
        default:
            return false;
    }
}

bool isValidStencilFace(GLenum face) {
    return face == GL_FRONT || face == GL_BACK || face == GL_FRONT_AND_BACK;
}

bool isValidCullFaceMode(GLenum mode) {
    return mode == GL_FRONT || mode == GL_BACK || mode == GL_FRONT_AND_BACK;
}

bool isValidFrontFace(GLenum mode) {
    return mode == GL_CW || mode == GL_CCW;
}

bool isValidHintTarget(GLenum target) {
    switch (target) {
        case GL_FRAGMENT_SHADER_DERIVATIVE_HINT:
        case GL_LINE_SMOOTH_HINT:
        case GL_POLYGON_SMOOTH_HINT:
        // R1.0-c item #14 — GL_POINT_SMOOTH_HINT is the point-antialiasing
        // companion to GL_LINE_SMOOTH_HINT / GL_POLYGON_SMOOTH_HINT, which
        // were already accepted. Omitting it made glHint(GL_POINT_SMOOTH_HINT,
        // GL_NICEST) leave a GL_INVALID_ENUM behind.
        case GL_POINT_SMOOTH_HINT:
        case GL_TEXTURE_COMPRESSION_HINT:
        // The automatic mipmap generation hint (compatibility profile, and
        // SGIS_generate_mipmap). Stored and returned; generation ignores it.
        case GL_GENERATE_MIPMAP_HINT:
            return true;
        // GL 4.6 compatibility table 21.3: the quality of parameter
        // interpolation and of fog. Stored and returned; the rasterizer
        // interpolates and fogs one way whatever the hint says (section
        // 21.5 lets an implementation ignore every hint).
        case GL_PERSPECTIVE_CORRECTION_HINT:
        case GL_FOG_HINT:
            return appglCompatProfileEnabled();
        default:
            return false;
    }
}

bool isValidHintMode(GLenum mode) {
    return mode == GL_FASTEST || mode == GL_NICEST || mode == GL_DONT_CARE;
}

#ifndef GL_EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD
#define GL_EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD 0x9160
#endif

bool isValidBufferTarget(GLenum target) {
    switch (target) {
        // GL_AMD_pinned_memory adds EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD to the
        // buffer object binding targets.
        case GL_EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD:
        case GL_ARRAY_BUFFER:
        case GL_ELEMENT_ARRAY_BUFFER:
        case GL_COPY_READ_BUFFER:
        case GL_COPY_WRITE_BUFFER:
        case GL_PIXEL_PACK_BUFFER:
        case GL_PIXEL_UNPACK_BUFFER:
        case GL_TRANSFORM_FEEDBACK_BUFFER:
        case GL_UNIFORM_BUFFER:
        case GL_TEXTURE_BUFFER:
        case GL_DRAW_INDIRECT_BUFFER:
        case GL_ATOMIC_COUNTER_BUFFER:
        case GL_DISPATCH_INDIRECT_BUFFER:
        case GL_SHADER_STORAGE_BUFFER:
        case GL_QUERY_BUFFER:
        case GL_PARAMETER_BUFFER:
            return true;
        default:
            return false;
    }
}

bool isValidIndexedBufferTarget(GLenum target) {
    switch (target) {
        case GL_TRANSFORM_FEEDBACK_BUFFER:
        case GL_UNIFORM_BUFFER:
        case GL_ATOMIC_COUNTER_BUFFER:
        case GL_SHADER_STORAGE_BUFFER:
            return true;
        default:
            return false;
    }
}

bool isValidBufferUsage(GLenum usage) {
    switch (usage) {
        case GL_STREAM_DRAW:
        case GL_STREAM_READ:
        case GL_STREAM_COPY:
        case GL_STATIC_DRAW:
        case GL_STATIC_READ:
        case GL_STATIC_COPY:
        case GL_DYNAMIC_DRAW:
        case GL_DYNAMIC_READ:
        case GL_DYNAMIC_COPY:
            return true;
        default:
            return false;
    }
}

bool isValidMapBufferAccess(GLenum access) {
    return access == GL_READ_ONLY || access == GL_WRITE_ONLY || access == GL_READ_WRITE;
}

bool isValidMapBufferRangeAccess(GLbitfield access) {
    constexpr GLbitfield kSupportedAccessBits = GL_MAP_READ_BIT
        | GL_MAP_WRITE_BIT
        | GL_MAP_INVALIDATE_RANGE_BIT
        | GL_MAP_INVALIDATE_BUFFER_BIT
        | GL_MAP_FLUSH_EXPLICIT_BIT
        | GL_MAP_UNSYNCHRONIZED_BIT
        | GL_MAP_PERSISTENT_BIT
        | GL_MAP_COHERENT_BIT;
    if ((access & ~kSupportedAccessBits) != 0) {
        return false;
    }

    const bool readable = (access & GL_MAP_READ_BIT) != 0;
    const bool writable = (access & GL_MAP_WRITE_BIT) != 0;
    if (!readable && !writable) {
        return false;
    }
    if (readable && (access & (GL_MAP_INVALIDATE_RANGE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT | GL_MAP_UNSYNCHRONIZED_BIT)) != 0) {
        return false;
    }
    if ((access & GL_MAP_FLUSH_EXPLICIT_BIT) != 0 && !writable) {
        return false;
    }
    return true;
}

bool isValidBufferParameterPname(GLenum pname) {
    switch (pname) {
        case GL_BUFFER_SIZE:
        case GL_BUFFER_USAGE:
        case GL_BUFFER_ACCESS:
        case GL_BUFFER_ACCESS_FLAGS:
        case GL_BUFFER_MAPPED:
        case GL_BUFFER_MAP_OFFSET:
        case GL_BUFFER_MAP_LENGTH:
        case GL_BUFFER_IMMUTABLE_STORAGE:
        case GL_BUFFER_STORAGE_FLAGS:
            return true;
        default:
            return false;
    }
}

void markBufferFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseABufferTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

void markShaderFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseAShaderTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

void markProgramFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseAProgramTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

void markDrawFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseADrawTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

bool isValidVertexAttribPointerType(GLenum type) {
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
        case GL_INT:
        case GL_UNSIGNED_INT:
        case GL_HALF_FLOAT:
        case GL_FLOAT:
        case GL_DOUBLE:
        case GL_FIXED:
        case GL_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_10F_11F_11F_REV:  // GL 4.4 §10.3.8 packed float
            return true;
        default:
            return false;
    }
}

bool isValidVertexAttribIPointerType(GLenum type) {
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
        case GL_INT:
        case GL_UNSIGNED_INT:
            return true;
        default:
            return false;
    }
}

bool isValidVertexAttribPname(GLenum pname) {
    switch (pname) {
        case GL_VERTEX_ATTRIB_ARRAY_ENABLED:
        case GL_VERTEX_ATTRIB_ARRAY_SIZE:
        case GL_VERTEX_ATTRIB_ARRAY_STRIDE:
        case GL_VERTEX_ATTRIB_ARRAY_TYPE:
        case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED:
        case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING:
        case GL_VERTEX_ATTRIB_ARRAY_INTEGER:
        case GL_VERTEX_ATTRIB_ARRAY_DIVISOR:
        case GL_VERTEX_ATTRIB_ARRAY_LONG:
        case GL_CURRENT_VERTEX_ATTRIB:
        // GL 4.3+ separated vertex format (ARB_vertex_attrib_binding).
        // `GL_VERTEX_ATTRIB_BINDING` returns the binding index the
        // attribute is linked to (default = attribute index), and
        // `GL_VERTEX_ATTRIB_RELATIVE_OFFSET` returns the member
        // offset within the vertex stride. CTS
        // `vertex_attrib_binding.basic-state*` queries both.
        case GL_VERTEX_ATTRIB_BINDING:
        case GL_VERTEX_ATTRIB_RELATIVE_OFFSET:
            return true;
        default:
            return false;
    }
}

void markVertexInputFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseAVertexInputTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

bool isValidTextureTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_1D:
        case GL_TEXTURE_2D:
        case GL_TEXTURE_3D:
        case GL_TEXTURE_1D_ARRAY:
        case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_RECTANGLE:
        case GL_TEXTURE_CUBE_MAP:
        case GL_TEXTURE_CUBE_MAP_ARRAY:
        case GL_TEXTURE_BUFFER:
        case GL_TEXTURE_2D_MULTISAMPLE:
        case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

bool isCompatProxyTexImage1DTarget(GLenum target) {
    return appglCompatProfileEnabled() && target == GL_PROXY_TEXTURE_1D;
}

bool isCompatProxyTexImage2DTarget(GLenum target) {
    switch (target) {
        case GL_PROXY_TEXTURE_2D:
            return true;
        case GL_PROXY_TEXTURE_1D_ARRAY:
        case GL_PROXY_TEXTURE_RECTANGLE:
        case GL_PROXY_TEXTURE_CUBE_MAP:
            return appglCompatProfileEnabled();
        default:
            return false;
    }
}

bool isCompatProxyTexImage3DTarget(GLenum target) {
    switch (target) {
        case GL_PROXY_TEXTURE_3D:
        case GL_PROXY_TEXTURE_2D_ARRAY:
        case GL_PROXY_TEXTURE_CUBE_MAP_ARRAY:
            return appglCompatProfileEnabled();
        default:
            return false;
    }
}

// GL 4.6 §8.10 / §8.11.2 — glTexParameter* and glGetTexParameter* are
// valid for the 10 sampler-capable targets: TEXTURE_1D / 2D / 3D /
// 1D_ARRAY / 2D_ARRAY / RECTANGLE / CUBE_MAP / CUBE_MAP_ARRAY /
// 2D_MULTISAMPLE / 2D_MULTISAMPLE_ARRAY. Notably NOT valid for
// TEXTURE_BUFFER (no sampler state) or individual cube-map faces
// (TEXTURE_CUBE_MAP_POSITIVE_X etc. — only the aggregate CUBE_MAP
// target is accepted). CTS `texture_border_clamp.gettexparameteri
// _errors` verifies both exclusions fire INVALID_ENUM for the
// getter; `isValidTextureTarget` above is used by binding (where
// TEXTURE_BUFFER IS valid) so we need a separate helper for the
// parameter family.
bool isValidTargetForGetTexParameter(GLenum target) {
    switch (target) {
        case GL_TEXTURE_1D:
        case GL_TEXTURE_2D:
        case GL_TEXTURE_3D:
        case GL_TEXTURE_1D_ARRAY:
        case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_RECTANGLE:
        case GL_TEXTURE_CUBE_MAP:
        case GL_TEXTURE_CUBE_MAP_ARRAY:
        case GL_TEXTURE_2D_MULTISAMPLE:
        case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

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

bool isValidLegacyUploadInternalFormat(GLenum internalFormat) {
    // Accept all sized internal formats that GL 4.6 allows for glTexImage*.
    // The legacy validator previously restricted this to 8-bit unorm only;
    // widened now so CTS format/type coverage tests can reach the upload path.
    switch (internalFormat) {
        // The sized red and red-green formats with sRGB-encoded components
        // (EXT_texture_sRGB_R8, EXT_texture_sRGB_RG8), each while its
        // extension is offered.
        case GL_SR8_EXT:
            return extensions::extTextureSrgbR8Requested();
        case GL_SRG8_EXT:
            return extensions::extTextureSrgbRG8Requested();
        // The LATC formats and the LUMINANCE_ALPHA 3DC format are compressed
        // luminance formats, which exist only in the compatibility profile.
        case GL_COMPRESSED_LUMINANCE_LATC1_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_LATC1_EXT:
        case GL_COMPRESSED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_SIGNED_LUMINANCE_ALPHA_LATC2_EXT:
        case GL_COMPRESSED_LUMINANCE_ALPHA_3DC_ATI:
            return appglCompatProfileEnabled();
        // Legacy component-count internal formats accepted by
        // compatibility-profile TexImage entry points.
        case 1:
        case 2:
        case 3:
        case 4:
            return appglCompatProfileEnabled();
        // Unsized (base) formats
        case GL_RED:
        case GL_RG:
        case GL_RGB:
        case GL_RGBA:
        // 8-bit unorm
        case GL_R8:
        case GL_RG8:
        case GL_RGB8:
        case GL_RGBA8:
        // 8-bit snorm
        case GL_R8_SNORM:
        case GL_RG8_SNORM:
        case GL_RGB8_SNORM:
        case GL_RGBA8_SNORM:
        // 16-bit unorm / snorm
        case GL_R16:
        case GL_RG16:
        case GL_RGB16:
        case GL_RGBA16:
        case GL_R16_SNORM:
        case GL_RG16_SNORM:
        case GL_RGB16_SNORM:
        case GL_RGBA16_SNORM:
        // Float formats
        case GL_R16F:
        case GL_RG16F:
        case GL_RGB16F:
        case GL_RGBA16F:
        case GL_R32F:
        case GL_RG32F:
        case GL_RGB32F:
        case GL_RGBA32F:
        // Integer formats (signed)
        case GL_R8I:
        case GL_RG8I:
        case GL_RGB8I:
        case GL_RGBA8I:
        case GL_R16I:
        case GL_RG16I:
        case GL_RGB16I:
        case GL_RGBA16I:
        case GL_R32I:
        case GL_RG32I:
        case GL_RGB32I:
        case GL_RGBA32I:
        // Integer formats (unsigned)
        case GL_R8UI:
        case GL_RG8UI:
        case GL_RGB8UI:
        case GL_RGBA8UI:
        case GL_R16UI:
        case GL_RG16UI:
        case GL_RGB16UI:
        case GL_RGBA16UI:
        case GL_R32UI:
        case GL_RG32UI:
        case GL_RGB32UI:
        case GL_RGBA32UI:
        // Packed / special formats
        case GL_R11F_G11F_B10F:
        case GL_RGB9_E5:
        case GL_RGB10_A2:
        case GL_RGB10_A2UI:
        case GL_RGB565:
        // sRGB. GL 2.1 / EXT_texture_sRGB Table 3.16 lists the *unsized*
        // base enums SRGB, SRGB_ALPHA, SLUMINANCE and SLUMINANCE_ALPHA
        // alongside their sized siblings; omitting them made glTexImage2D
        // push GL_INVALID_ENUM and drop the payload for a legal internal
        // format (measured: the two GL_SRGB / GL_SRGB_ALPHA subtests of
        // arb_clear_texture-srgb failed at common.c:275, before any clear
        // ran, while the SRGB8 / SRGB8_ALPHA8 subtests passed).
        case GL_SRGB:
        case GL_SRGB8:
        case GL_SRGB_ALPHA:
        case GL_SRGB8_ALPHA8:
        // Depth / stencil — sized and unsized base variants. GL 4.6 §8.5
        // Table 8.11 lists the sized depth/stencil internal formats; the
        // unsized base enums (GL_DEPTH_COMPONENT, GL_DEPTH_STENCIL, GL_-
        // STENCIL_INDEX) are also permitted and let the implementation
        // pick a sized format. CTS `packed_pixels.rectangle.depth_-
        // component_format_*` exercises the unsized GL_DEPTH_COMPONENT
        // path specifically.
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_COMPONENT16:
        case GL_DEPTH_COMPONENT24:
        case GL_DEPTH_COMPONENT32:
        case GL_DEPTH_COMPONENT32F:
        case GL_DEPTH_STENCIL:
        case GL_DEPTH24_STENCIL8:
        case GL_DEPTH32F_STENCIL8:
        case GL_STENCIL_INDEX:
        case GL_STENCIL_INDEX8:
        // Legacy low-precision / packed sized formats (upcast to RGBA8 /
        // nearest Metal format in buildRGBA8Upload). CTS copy_image and a
        // handful of format/type tests still exercise these.
        case GL_R3_G3_B2:
        case GL_RGBA2:
        case GL_RGB4:
        case GL_RGB5:
        case GL_RGBA4:
        case GL_RGB5_A1:
        case GL_RGB10:
        case GL_RGB12:
        case GL_RGBA12:
        // Compat-profile aliases (upcast to RGBA8 in buildRGBA8Upload)
        case GL_ALPHA:
        case GL_ALPHA8:
        case GL_LUMINANCE:
        case GL_LUMINANCE8:
        case GL_LUMINANCE_ALPHA:
        case GL_LUMINANCE8_ALPHA8:
        case GL_INTENSITY:
        case GL_INTENSITY8:
            return true;
        case GL_ALPHA4:
        case GL_ALPHA12:
        case GL_ALPHA16:
        case GL_ALPHA16F_ARB:
        case GL_ALPHA32F_ARB:
        case GL_LUMINANCE4:
        case GL_LUMINANCE12:
        case GL_LUMINANCE16:
        case GL_LUMINANCE16F_ARB:
        case GL_LUMINANCE32F_ARB:
        case GL_LUMINANCE4_ALPHA4:
        case GL_LUMINANCE6_ALPHA2:
        case GL_LUMINANCE12_ALPHA4:
        case GL_LUMINANCE12_ALPHA12:
        case GL_LUMINANCE16_ALPHA16:
        case GL_LUMINANCE_ALPHA16F_ARB:
        case GL_LUMINANCE_ALPHA32F_ARB:
        case GL_INTENSITY4:
        case GL_INTENSITY12:
        case GL_INTENSITY16:
        case GL_INTENSITY16F_ARB:
        case GL_INTENSITY32F_ARB:
        case GL_SLUMINANCE:
        case GL_SLUMINANCE8:
        case GL_SLUMINANCE_ALPHA:
        case GL_SLUMINANCE8_ALPHA8:
        case GL_ALPHA8I_EXT:
        case GL_ALPHA8UI_EXT:
        case GL_LUMINANCE8I_EXT:
        case GL_LUMINANCE8UI_EXT:
        case GL_INTENSITY8I_EXT:
        case GL_INTENSITY8UI_EXT:
        case GL_LUMINANCE_ALPHA8I_EXT:
        case GL_LUMINANCE_ALPHA8UI_EXT:
        case GL_ALPHA_SNORM:
        case GL_LUMINANCE_SNORM:
        case GL_LUMINANCE_ALPHA_SNORM:
        case GL_INTENSITY_SNORM:
        case GL_ALPHA8_SNORM:
        case GL_LUMINANCE8_SNORM:
        case GL_LUMINANCE8_ALPHA8_SNORM:
        case GL_INTENSITY8_SNORM:
        case GL_ALPHA16_SNORM:
        case GL_LUMINANCE16_SNORM:
        case GL_LUMINANCE16_ALPHA16_SNORM:
        case GL_INTENSITY16_SNORM:
        case GL_RED_SNORM:
        case GL_RG_SNORM:
        case GL_RGB_SNORM:
        case GL_RGBA_SNORM:
        // R1.0-c item #10 — the 16- and 32-bit rows of the same
        // EXT_texture_integer table. Only the 8-bit row above was listed, so
        // `texwrap formats bordercolor` walked GL_RGB8I .. GL_RGBA16I and then
        // tripped GL_INVALID_ENUM on the very next format, GL_ALPHA16I_EXT
        // (texwrap.c:1680).
        case GL_ALPHA16I_EXT:
        case GL_ALPHA16UI_EXT:
        case GL_ALPHA32I_EXT:
        case GL_ALPHA32UI_EXT:
        case GL_LUMINANCE16I_EXT:
        case GL_LUMINANCE16UI_EXT:
        case GL_LUMINANCE32I_EXT:
        case GL_LUMINANCE32UI_EXT:
        case GL_INTENSITY16I_EXT:
        case GL_INTENSITY16UI_EXT:
        case GL_INTENSITY32I_EXT:
        case GL_INTENSITY32UI_EXT:
        case GL_LUMINANCE_ALPHA16I_EXT:
        case GL_LUMINANCE_ALPHA16UI_EXT:
        case GL_LUMINANCE_ALPHA32I_EXT:
        case GL_LUMINANCE_ALPHA32UI_EXT:
        case GL_COMPRESSED_ALPHA:
        case GL_COMPRESSED_LUMINANCE:
        case GL_COMPRESSED_LUMINANCE_ALPHA:
        case GL_COMPRESSED_INTENSITY:
        // EXT_texture_sRGB's generic sRGB luminance formats belong to the
        // compatibility profile, as the generic luminance formats do.
        case GL_COMPRESSED_SLUMINANCE:
        case GL_COMPRESSED_SLUMINANCE_ALPHA:
            return appglCompatProfileEnabled();
        // Generic "compressed" internal formats — GL 4.6 §8.5.3 allows
        // the driver to keep uncompressed, so treat them as aliases to
        // the uncompressed base format. `metalRenderbufferFormat` maps
        // each to the corresponding Metal uncompressed pixel format.
        case GL_COMPRESSED_RED:
        case GL_COMPRESSED_RG:
        case GL_COMPRESSED_RGB:
        case GL_COMPRESSED_RGBA:
        case GL_COMPRESSED_SRGB:
        case GL_COMPRESSED_SRGB_ALPHA:
        // Specific compressed internal formats — GL 4.6 §8.5 permits
        // TexImage* with a compressed internal format (driver chooses
        // whether to actually compress or keep uncompressed). The CTS
        // `copy_image.invalid_alignment` and
        // `copy_image.incompatible_formats_compression` tests rely on
        // this to create the compressed-texture fixture before
        // exercising the copy path. We accept here and rely on
        // buildRGBA8Upload + metalRenderbufferFormat to choose an
        // uncompressed Metal backing.
        case GL_COMPRESSED_RED_RGTC1:
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
        case GL_COMPRESSED_RG_RGTC2:
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
        case GL_COMPRESSED_RGBA_BPTC_UNORM:
        case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM:
        case GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT:
        case GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT:
        case GL_COMPRESSED_RGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
        // EXT_texture_sRGB adds its S3TC formats wherever those of
        // EXT_texture_compression_s3tc are accepted.
        case GL_COMPRESSED_SRGB_S3TC_DXT1_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT:
        case GL_COMPRESSED_RGB8_ETC2:
        case GL_COMPRESSED_SRGB8_ETC2:
        case GL_COMPRESSED_RGB8_PUNCHTHROUGH_ALPHA1_ETC2:
        case GL_COMPRESSED_SRGB8_PUNCHTHROUGH_ALPHA1_ETC2:
        case GL_COMPRESSED_RGBA8_ETC2_EAC:
        case GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC:
        case GL_COMPRESSED_R11_EAC:
        case GL_COMPRESSED_SIGNED_R11_EAC:
        case GL_COMPRESSED_RG11_EAC:
        case GL_COMPRESSED_SIGNED_RG11_EAC:
        case GL_COMPRESSED_RGBA_ASTC_4x4_KHR:
        case GL_COMPRESSED_RGBA_ASTC_5x4_KHR:
        case GL_COMPRESSED_RGBA_ASTC_5x5_KHR:
        case GL_COMPRESSED_RGBA_ASTC_6x5_KHR:
        case GL_COMPRESSED_RGBA_ASTC_6x6_KHR:
        case GL_COMPRESSED_RGBA_ASTC_8x5_KHR:
        case GL_COMPRESSED_RGBA_ASTC_8x6_KHR:
        case GL_COMPRESSED_RGBA_ASTC_8x8_KHR:
        case GL_COMPRESSED_RGBA_ASTC_10x5_KHR:
        case GL_COMPRESSED_RGBA_ASTC_10x6_KHR:
        case GL_COMPRESSED_RGBA_ASTC_10x8_KHR:
        case GL_COMPRESSED_RGBA_ASTC_10x10_KHR:
        case GL_COMPRESSED_RGBA_ASTC_12x10_KHR:
        case GL_COMPRESSED_RGBA_ASTC_12x12_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_4x4_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x4_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_5x5_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x5_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_6x6_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x5_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x6_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_8x8_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x5_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x6_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x8_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_10x10_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x10_KHR:
        case GL_COMPRESSED_SRGB8_ALPHA8_ASTC_12x12_KHR:
            return true;
        default:
            return false;
    }
}

// The internal formats the TexImage*D entry points pass to the context: the
// table above and, while OES_texture_compression_astc is offered, the
// formats of three-dimensional ASTC blocks, which the context refuses as it
// refuses the two-dimensional ASTC formats.
static bool isTexImageEntryInternalFormat(GLContext* context, GLenum internalFormat) {
    return isValidLegacyUploadInternalFormat(internalFormat) ||
           (context != nullptr && context->astcVolumeFormatAccepted(internalFormat)) ||
           // 3DFX_texture_compression_FXT1: TexImage2D and TexImage3D take its
           // two formats while it is offered; the context compresses the image.
           (context != nullptr && context->fxt1FormatAccepted(internalFormat));
}

bool isSizedStorageInternalFormat(GLenum internalFormat) {
    switch (internalFormat) {
        case GL_RED:
        case GL_RG:
        case GL_RGB:
        case GL_RGBA:
        case GL_ALPHA:
        case GL_LUMINANCE:
        case GL_LUMINANCE_ALPHA:
        case GL_INTENSITY:
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_STENCIL:
        case GL_STENCIL_INDEX:
        case GL_COMPRESSED_ALPHA:
        case GL_COMPRESSED_LUMINANCE:
        case GL_COMPRESSED_LUMINANCE_ALPHA:
        case GL_COMPRESSED_INTENSITY:
        case GL_COMPRESSED_RED:
        case GL_COMPRESSED_RG:
        case GL_COMPRESSED_RGB:
        case GL_COMPRESSED_RGBA:
        case GL_COMPRESSED_SRGB:
        case GL_COMPRESSED_SRGB_ALPHA:
        case GL_COMPRESSED_SLUMINANCE:
        case GL_COMPRESSED_SLUMINANCE_ALPHA:
            return false;
        default:
            return true;
    }
}

bool isValidStorageInternalFormat(GLContext* context, GLenum internalFormat) {
    // TexStorage* requires a sized internal format. Generic compressed
    // requests are valid for TexImage* because the driver may pick a storage
    // scheme, but immutable storage needs an exact layout up front.
    if (!isSizedStorageInternalFormat(internalFormat)) {
        return false;
    }
    if (context == nullptr) {
        return false;
    }
    // OES_texture_compression_astc: the formats of three-dimensional ASTC
    // blocks while the extension is offered (the storage checks the target).
    if (context->astcVolumeFormatAccepted(internalFormat)) {
        return true;
    }
    return context->capabilities().isSupportedInternalFormat(internalFormat);
}

bool isValidTextureUploadFormat(GLenum format) {
    // GL 4.6 base formats accepted by glTexImage* / glTexSubImage* for the
    // format parameter. Widened from the original RED/RG/RGB/RGBA-only set
    // to include integer variants, depth/stencil, and BGR ordering.
    switch (format) {
        case GL_RED:
        case GL_GREEN:
        case GL_BLUE:
        case GL_RG:
        case GL_RGB:
        case GL_RGBA:
        case GL_BGR:
        case GL_BGRA:
        case GL_RED_INTEGER:
        case GL_GREEN_INTEGER:
        case GL_BLUE_INTEGER:
        case GL_RG_INTEGER:
        case GL_RGB_INTEGER:
        case GL_RGBA_INTEGER:
        case GL_BGR_INTEGER:
        case GL_BGRA_INTEGER:
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_STENCIL:
        case GL_STENCIL_INDEX:
        // Compat-profile aliases
        case GL_ALPHA:
        case GL_LUMINANCE:
        case GL_LUMINANCE_ALPHA:
        case GL_INTENSITY:
        // R1.0-c item #10 — EXT_texture_integer §3.6.4 external formats.
        // GL_RED_INTEGER .. GL_BGRA_INTEGER were listed; the three
        // ALPHA/LUMINANCE spellings were not, so every
        // `ext_texture_integer-texformats` upload with format=0x8D97 was
        // rejected before it reached the texture.
        case GL_ALPHA_INTEGER_EXT:
        case GL_LUMINANCE_INTEGER_EXT:
        case GL_LUMINANCE_ALPHA_INTEGER_EXT:
            return true;
        case GL_COLOR_INDEX:
            return appglCompatProfileEnabled();
        case GL_ABGR_EXT:
            return appglCompatProfileEnabled();
        default:
            return false;
    }
}

bool isValidTextureUploadType(GLenum type) {
    // GL 4.6 pixel data types accepted by glTexImage* / glTexSubImage* /
    // glReadPixels. Widened from GL_UNSIGNED_BYTE-only to include all
    // standard types and packed integer variants.
    switch (type) {
        case GL_UNSIGNED_BYTE:
        case GL_BYTE:
        case GL_UNSIGNED_SHORT:
        case GL_SHORT:
        case GL_UNSIGNED_INT:
        case GL_INT:
        case GL_HALF_FLOAT:
        case GL_FLOAT:
        case GL_UNSIGNED_BYTE_3_3_2:
        case GL_UNSIGNED_BYTE_2_3_3_REV:
        case GL_UNSIGNED_SHORT_5_6_5:
        case GL_UNSIGNED_SHORT_5_6_5_REV:
        case GL_UNSIGNED_SHORT_4_4_4_4:
        case GL_UNSIGNED_SHORT_4_4_4_4_REV:
        case GL_UNSIGNED_SHORT_5_5_5_1:
        case GL_UNSIGNED_SHORT_1_5_5_5_REV:
        case GL_UNSIGNED_INT_8_8_8_8:
        case GL_UNSIGNED_INT_8_8_8_8_REV:
        case GL_UNSIGNED_INT_10_10_10_2:
        case GL_UNSIGNED_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_24_8:
        case GL_FLOAT_32_UNSIGNED_INT_24_8_REV:
        case GL_UNSIGNED_INT_10F_11F_11F_REV:
        case GL_UNSIGNED_INT_5_9_9_9_REV:
            return true;
        case GL_BITMAP:
            return appglCompatProfileEnabled();
        default:
            return false;
    }
}

// Check if the upload format (e.g., GL_RED, GL_RED_INTEGER, GL_DEPTH_COMPONENT)
// is compatible with the internal format (e.g., GL_R8, GL_R8I, GL_DEPTH_COMPONENT16).
// Returns false for mismatches like uploading depth data to a color texture.
bool isFormatCompatibleWithInternalFormat(GLenum format, GLenum internalFormat) {
    // Classify the upload format
    const bool isDepthFormat = (format == GL_DEPTH_COMPONENT);
    const bool isDepthStencilFormat = (format == GL_DEPTH_STENCIL);
    const bool isStencilFormat = (format == GL_STENCIL_INDEX);
    // R1.0-c item #10 — EXT_texture_integer's ALPHA / LUMINANCE /
    // LUMINANCE_ALPHA _INTEGER spellings belong to this class too; leaving
    // them out classified them as plain colour formats.
    const bool isIntegerFormat = (format == GL_RED_INTEGER
        || format == GL_GREEN_INTEGER || format == GL_BLUE_INTEGER
        || format == GL_RG_INTEGER
        || format == GL_RGB_INTEGER || format == GL_RGBA_INTEGER
        || format == GL_BGR_INTEGER || format == GL_BGRA_INTEGER
        || format == GL_ALPHA_INTEGER_EXT
        || format == GL_LUMINANCE_INTEGER_EXT
        || format == GL_LUMINANCE_ALPHA_INTEGER_EXT);
    const bool isColorFormat = !isDepthFormat && !isDepthStencilFormat
        && !isStencilFormat && !isIntegerFormat;

    // Classify the internal format
    switch (internalFormat) {
        // Depth internal formats — accept DEPTH_COMPONENT (natural match)
        // or DEPTH_STENCIL (CTS packed_pixels.rectangle.depth_componentN_-
        // format_depth_stencil uploads DEPTH_STENCIL + UNSIGNED_INT_24_8
        // into a depth-only texture and expects the stencil byte to be
        // dropped on upload — the reference drivers accept this even
        // though GL 4.6 §8.4.4.2 is stricter).
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_COMPONENT16:
        case GL_DEPTH_COMPONENT24:
        case GL_DEPTH_COMPONENT32:
        case GL_DEPTH_COMPONENT32F:
            return isDepthFormat || isDepthStencilFormat;
        // Depth-stencil internal formats
        case GL_DEPTH_STENCIL:
        case GL_DEPTH24_STENCIL8:
        case GL_DEPTH32F_STENCIL8:
            return isDepthStencilFormat || isDepthFormat;
        // Stencil internal format
        case GL_STENCIL_INDEX:
        case GL_STENCIL_INDEX8:
            return isStencilFormat;
        // Integer internal formats — require _INTEGER upload format
        case GL_R8I: case GL_R8UI: case GL_R16I: case GL_R16UI: case GL_R32I: case GL_R32UI:
        case GL_RG8I: case GL_RG8UI: case GL_RG16I: case GL_RG16UI: case GL_RG32I: case GL_RG32UI:
        case GL_RGB8I: case GL_RGB8UI: case GL_RGB16I: case GL_RGB16UI: case GL_RGB32I: case GL_RGB32UI:
        case GL_RGBA8I: case GL_RGBA8UI: case GL_RGBA16I: case GL_RGBA16UI: case GL_RGBA32I: case GL_RGBA32UI:
        case GL_RGB10_A2UI:
        case GL_ALPHA8I_EXT: case GL_ALPHA8UI_EXT:
        case GL_LUMINANCE8I_EXT: case GL_LUMINANCE8UI_EXT:
        case GL_INTENSITY8I_EXT: case GL_INTENSITY8UI_EXT:
        case GL_LUMINANCE_ALPHA8I_EXT: case GL_LUMINANCE_ALPHA8UI_EXT:
        // R1.0-c item #10 — 16/32-bit rows. Missing here, they fell to the
        // `default: return isColorFormat` arm, so an upload of
        // GL_ALPHA16I_EXT + GL_RGBA_INTEGER was rejected with
        // GL_INVALID_OPERATION even after the enum passed the upload
        // validator.
        case GL_ALPHA16I_EXT: case GL_ALPHA16UI_EXT:
        case GL_ALPHA32I_EXT: case GL_ALPHA32UI_EXT:
        case GL_LUMINANCE16I_EXT: case GL_LUMINANCE16UI_EXT:
        case GL_LUMINANCE32I_EXT: case GL_LUMINANCE32UI_EXT:
        case GL_INTENSITY16I_EXT: case GL_INTENSITY16UI_EXT:
        case GL_INTENSITY32I_EXT: case GL_INTENSITY32UI_EXT:
        case GL_LUMINANCE_ALPHA16I_EXT: case GL_LUMINANCE_ALPHA16UI_EXT:
        case GL_LUMINANCE_ALPHA32I_EXT: case GL_LUMINANCE_ALPHA32UI_EXT:
            return isIntegerFormat;
        // Everything else is a color (non-integer) internal format
        default:
            return isColorFormat;
    }
}

// Format-type compatibility per GL 4.6 §8.4.4.2 Table 8.7 (texture
// upload) and §18.3.2 Table 18.2 (readback). Plain integer/float types
// are compatible with any base format; packed types are constrained
// to specific format families. Used by glTexImage* / glTexSubImage* /
// glReadPixels paths to reject invalid combos that the pre-this-fix
// code accepted silently — matches CTS packed_pixels expectations.
bool isFormatTypeCompatible(GLenum format, GLenum type) {
    // Classify the base format.
    const bool isDepthFormat = (format == GL_DEPTH_COMPONENT);
    const bool isDepthStencilFormat = (format == GL_DEPTH_STENCIL);
    const bool isStencilFormat = (format == GL_STENCIL_INDEX);
    const bool isColorIndexFormat = (format == GL_COLOR_INDEX);
    // R1.0-c item #10 — EXT_texture_integer's ALPHA / LUMINANCE /
    // LUMINANCE_ALPHA _INTEGER spellings belong to this class too; leaving
    // them out classified them as plain colour formats.
    const bool isIntegerFormat = (format == GL_RED_INTEGER
        || format == GL_GREEN_INTEGER || format == GL_BLUE_INTEGER
        || format == GL_RG_INTEGER
        || format == GL_RGB_INTEGER || format == GL_RGBA_INTEGER
        || format == GL_BGR_INTEGER || format == GL_BGRA_INTEGER
        || format == GL_ALPHA_INTEGER_EXT
        || format == GL_LUMINANCE_INTEGER_EXT
        || format == GL_LUMINANCE_ALPHA_INTEGER_EXT);
    const bool isRGB = (format == GL_RGB || format == GL_RGB_INTEGER);
    const bool isBGR = (format == GL_BGR || format == GL_BGR_INTEGER);
    const bool isRGBA_family = (format == GL_RGBA || format == GL_RGBA_INTEGER
        || format == GL_BGRA || format == GL_BGRA_INTEGER
        || (format == GL_ABGR_EXT && appglCompatProfileEnabled()));

    switch (type) {
        // Plain integer/float types accept any base color format, plus
        // depth (DEPTH_COMPONENT) and stencil (STENCIL_INDEX). They are
        // NOT valid for DEPTH_STENCIL — the spec and CTS both require
        // UNSIGNED_INT_24_8 or FLOAT_32_UNSIGNED_INT_24_8_REV there.
        case GL_UNSIGNED_BYTE:
        case GL_BYTE:
        case GL_UNSIGNED_SHORT:
        case GL_SHORT:
        case GL_UNSIGNED_INT:
        case GL_INT:
        case GL_HALF_FLOAT:
        case GL_FLOAT:
            if (isDepthStencilFormat) {
                return false;
            }
            // Float type with integer format is invalid (Table 8.7 "F"
            // column rejects *_INTEGER formats).
            if (type == GL_FLOAT || type == GL_HALF_FLOAT) {
                return !isIntegerFormat;
            }
            return true;
        // RGB-packed types: format must be one of GL_RGB / GL_RGB_INTEGER.
        case GL_UNSIGNED_BYTE_3_3_2:
        case GL_UNSIGNED_BYTE_2_3_3_REV:
        case GL_UNSIGNED_SHORT_5_6_5:
        case GL_UNSIGNED_SHORT_5_6_5_REV:
            return isRGB;
        // RGBA-packed types: format must be GL_RGBA / GL_BGRA (or their
        // _INTEGER variants).
        case GL_UNSIGNED_SHORT_4_4_4_4:
        case GL_UNSIGNED_SHORT_4_4_4_4_REV:
        case GL_UNSIGNED_SHORT_5_5_5_1:
        case GL_UNSIGNED_SHORT_1_5_5_5_REV:
        case GL_UNSIGNED_INT_8_8_8_8:
        case GL_UNSIGNED_INT_8_8_8_8_REV:
        case GL_UNSIGNED_INT_10_10_10_2:
        case GL_UNSIGNED_INT_2_10_10_10_REV:
            return isRGBA_family;
        // Depth-stencil packed types.
        case GL_UNSIGNED_INT_24_8:
        case GL_FLOAT_32_UNSIGNED_INT_24_8_REV:
            return isDepthStencilFormat;
        case GL_BITMAP:
            return appglCompatProfileEnabled() && isColorIndexFormat;
        // Float-packed RGB types (§8.4.4.2): RGB only, non-integer.
        case GL_UNSIGNED_INT_10F_11F_11F_REV:
        case GL_UNSIGNED_INT_5_9_9_9_REV:
            return format == GL_RGB;
        default:
            // Unknown type — don't reject here; the type-validity check
            // catches truly invalid enums.
            return true;
    }
    (void)isBGR; (void)isDepthFormat; (void)isStencilFormat;
}

bool isIntegerTextureUploadFormat(GLenum format) {
    switch (format) {
        case GL_RED_INTEGER:
        case GL_GREEN_INTEGER:
        case GL_BLUE_INTEGER:
        case GL_RG_INTEGER:
        case GL_RGB_INTEGER:
        case GL_BGR_INTEGER:
        case GL_RGBA_INTEGER:
        case GL_BGRA_INTEGER:
        case GL_ALPHA_INTEGER_EXT:
        case GL_LUMINANCE_INTEGER_EXT:
        case GL_LUMINANCE_ALPHA_INTEGER_EXT:
            return true;
        default:
            return false;
    }
}

GLenum formatTypeCompatibilityError(GLenum format, GLenum type) {
    if (isIntegerTextureUploadFormat(format) &&
        (type == GL_FLOAT || type == GL_HALF_FLOAT)) {
        return GL_INVALID_ENUM;
    }
    return GL_INVALID_OPERATION;
}

}  // end file-local anonymous namespace scope for isFormatTypeCompatible

// Re-expose at namespace appgl {} scope so GLContext.mm's readPixels
// path can link against it. The anonymous-namespace copy above is
// the definition; this pass-through provides external linkage.
bool isFormatTypeCompatible_extern(GLenum format, GLenum type);
bool isFormatTypeCompatible_extern(GLenum format, GLenum type) {
    return isFormatTypeCompatible(format, type);
}

namespace {

#ifndef GL_CLAMP
#define GL_CLAMP 0x2900
#endif

bool isValidTextureFilter(GLint filter, bool minFilter) {
    if (filter == GL_NEAREST || filter == GL_LINEAR) {
        return true;
    }
    return minFilter
        && (filter == GL_NEAREST_MIPMAP_NEAREST
            || filter == GL_LINEAR_MIPMAP_NEAREST
            || filter == GL_NEAREST_MIPMAP_LINEAR
            || filter == GL_LINEAR_MIPMAP_LINEAR);
}

bool isValidTextureWrap(GLint wrap) {
    return wrap == GL_REPEAT || wrap == GL_MIRRORED_REPEAT ||
           wrap == GL_CLAMP_TO_EDGE || wrap == GL_CLAMP_TO_BORDER ||
           (appglCompatProfileEnabled() && wrap == GL_CLAMP);
}

bool isValidTextureCompareMode(GLint mode) {
    return mode == GL_NONE || mode == GL_COMPARE_REF_TO_TEXTURE;
}

bool isValidTextureSwizzle(GLint value) {
    return value == GL_RED || value == GL_GREEN || value == GL_BLUE || value == GL_ALPHA || value == GL_ZERO || value == GL_ONE;
}

bool isValidTextureParameterPname(GLenum pname) {
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER:
        case GL_TEXTURE_MAG_FILTER:
        case GL_TEXTURE_WRAP_S:
        case GL_TEXTURE_WRAP_T:
        case GL_TEXTURE_WRAP_R:
        case GL_TEXTURE_MIN_LOD:
        case GL_TEXTURE_MAX_LOD:
        case GL_TEXTURE_BASE_LEVEL:
        case GL_TEXTURE_MAX_LEVEL:
        case GL_TEXTURE_COMPARE_MODE:
        case GL_TEXTURE_COMPARE_FUNC:
        case GL_TEXTURE_BORDER_COLOR:
        case GL_TEXTURE_SWIZZLE_R:
        case GL_TEXTURE_SWIZZLE_G:
        case GL_TEXTURE_SWIZZLE_B:
        case GL_TEXTURE_SWIZZLE_A:
        case GL_TEXTURE_SWIZZLE_RGBA:
        case GL_TEXTURE_LOD_BIAS:
        case GL_TEXTURE_MAX_ANISOTROPY:
        case GL_TEXTURE_REDUCTION_MODE_ARB:
        case GL_DEPTH_STENCIL_TEXTURE_MODE:
        case GL_GENERATE_MIPMAP:
        // ARB_sparse_texture scaffold. These are per-texture state, not
        // sampler-object state, and remain queryable even while runtime
        // extension advertising is held.
        case GL_TEXTURE_SPARSE_ARB:
        case GL_VIRTUAL_PAGE_SIZE_INDEX_ARB:
        // GL 4.6 §8.11 storage-state pnames — valid for GetTexParameter*
        // only. The SetTextureParameter path rejects them via the
        // inner switch in `setTextureParameterInteger` (they don't
        // map to a settable field), so widening this validator just
        // moves the rejection from the dispatch layer to the context
        // layer without changing behaviour on the set path.
        // CTS `texture_border_clamp.gettexparameteri_errors` plants
        // IMMUTABLE_FORMAT on CUBE_MAP and asserts NO_ERROR.
        case GL_TEXTURE_IMMUTABLE_FORMAT:
        case GL_TEXTURE_IMMUTABLE_LEVELS:
        case GL_TEXTURE_VIEW_MIN_LEVEL:
        case GL_TEXTURE_VIEW_MIN_LAYER:
        case GL_TEXTURE_VIEW_NUM_LEVELS:
        case GL_TEXTURE_VIEW_NUM_LAYERS:
        case GL_TEXTURE_TARGET:
        // GL 4.6 §8.26.2 — per-texture image-format compatibility type.
        // Query-only (set path rejects via setTextureParameter's inner
        // switch). Accepted on getTexParameter*.
        case GL_IMAGE_FORMAT_COMPATIBILITY_TYPE:
        case GL_NUM_SPARSE_LEVELS_ARB:
            return true;
        case GL_DEPTH_TEXTURE_MODE:
            return appglCompatProfileEnabled();
        // EXT_texture_sRGB_decode: a parameter name while the extension is
        // advertised.
        case GL_TEXTURE_SRGB_DECODE_EXT:
            return extensions::extTextureSRGBDecodeRequested();
        // AMD_seamless_cubemap_per_texture: a parameter name while the
        // extension is advertised (the context refuses it for a target
        // other than TEXTURE_CUBE_MAP).
        case GL_TEXTURE_CUBE_MAP_SEAMLESS:
            return extensions::amdSeamlessCubemapPerTextureRequested();
        default:
            return false;
    }
}

bool isValidSamplerParameterPname(GLenum pname) {
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER:
        case GL_TEXTURE_MAG_FILTER:
        case GL_TEXTURE_WRAP_S:
        case GL_TEXTURE_WRAP_T:
        case GL_TEXTURE_WRAP_R:
        case GL_TEXTURE_MIN_LOD:
        case GL_TEXTURE_MAX_LOD:
        case GL_TEXTURE_LOD_BIAS:
        case GL_TEXTURE_COMPARE_MODE:
        case GL_TEXTURE_COMPARE_FUNC:
        case GL_TEXTURE_BORDER_COLOR:
        case GL_TEXTURE_MAX_ANISOTROPY:
        case GL_TEXTURE_REDUCTION_MODE_ARB:
            return true;
        // EXT_texture_sRGB_decode: a parameter of sampler objects while the
        // extension is advertised.
        case GL_TEXTURE_SRGB_DECODE_EXT:
            return extensions::extTextureSRGBDecodeRequested();
        // AMD_seamless_cubemap_per_texture: a parameter of sampler objects
        // while the extension is advertised, as of cube map textures.
        case GL_TEXTURE_CUBE_MAP_SEAMLESS:
            return extensions::amdSeamlessCubemapPerTextureRequested();
        default:
            return false;
    }
}

bool validateTextureParameterValues(GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return false;
    }
    switch (pname) {
        case GL_TEXTURE_MIN_FILTER:
            return isValidTextureFilter(params[0], true);
        case GL_TEXTURE_MAG_FILTER:
            return isValidTextureFilter(params[0], false);
        case GL_TEXTURE_WRAP_S:
        case GL_TEXTURE_WRAP_T:
        case GL_TEXTURE_WRAP_R:
            return isValidTextureWrap(params[0]);
        case GL_TEXTURE_BASE_LEVEL:
        case GL_TEXTURE_MAX_LEVEL:
            // Accept any int here so the dispatch layer doesn't map a
            // negative value to INVALID_ENUM. The context-layer check
            // (texParameterInteger) raises the spec-correct
            // INVALID_VALUE. CTS texture_border_clamp.texparameteri_errors
            // distinguishes the two error codes.
            return true;
        case GL_TEXTURE_COMPARE_MODE:
            return isValidTextureCompareMode(params[0]);
        case GL_TEXTURE_COMPARE_FUNC:
            return isValidCompareFunc(static_cast<GLenum>(params[0]));
        case GL_TEXTURE_SWIZZLE_R:
        case GL_TEXTURE_SWIZZLE_G:
        case GL_TEXTURE_SWIZZLE_B:
        case GL_TEXTURE_SWIZZLE_A:
            return isValidTextureSwizzle(params[0]);
        case GL_TEXTURE_SWIZZLE_RGBA:
            return isValidTextureSwizzle(params[0])
                && isValidTextureSwizzle(params[1])
                && isValidTextureSwizzle(params[2])
                && isValidTextureSwizzle(params[3]);
        case GL_TEXTURE_MIN_LOD:
        case GL_TEXTURE_MAX_LOD:
        case GL_TEXTURE_BORDER_COLOR:
        case GL_TEXTURE_LOD_BIAS:
        case GL_TEXTURE_MAX_ANISOTROPY:
            return true;
        case GL_TEXTURE_REDUCTION_MODE_ARB:
            return params[0] == GL_MIN ||
                   params[0] == GL_WEIGHTED_AVERAGE_ARB ||
                   params[0] == GL_MAX;
        case GL_DEPTH_STENCIL_TEXTURE_MODE:
            return params[0] == GL_DEPTH_COMPONENT || params[0] == GL_STENCIL_INDEX;
        case GL_DEPTH_TEXTURE_MODE:
            return appglCompatProfileEnabled() &&
                   (params[0] == GL_LUMINANCE || params[0] == GL_INTENSITY ||
                    params[0] == GL_ALPHA || params[0] == GL_RED);
        case GL_GENERATE_MIPMAP:
            return params[0] == GL_FALSE || params[0] == GL_TRUE;
        // EXT_texture_sRGB_decode: INVALID_ENUM for a value other than
        // DECODE_EXT and SKIP_DECODE_EXT.
        case GL_TEXTURE_SRGB_DECODE_EXT:
            return params[0] == GL_DECODE_EXT || params[0] == GL_SKIP_DECODE_EXT;
        // AMD_seamless_cubemap_per_texture: INVALID_ENUM for a value other
        // than TRUE and FALSE.
        case GL_TEXTURE_CUBE_MAP_SEAMLESS:
            return params[0] == GL_FALSE || params[0] == GL_TRUE;
        case GL_TEXTURE_SPARSE_ARB:
            return params[0] == GL_FALSE || params[0] == GL_TRUE;
        case GL_VIRTUAL_PAGE_SIZE_INDEX_ARB:
            // Negative values raise INVALID_VALUE in GLContext so the
            // dispatch-level validator does not misclassify them as
            // INVALID_ENUM.
            return true;
        // GL 4.6 §8.11 storage-state pnames — read-only, valid for
        // GetTexParameter* but SET paths must reject with INVALID_ENUM.
        // CTS texture_border_clamp.texparameteri_errors asserts this.
        case GL_TEXTURE_IMMUTABLE_FORMAT:
        case GL_TEXTURE_IMMUTABLE_LEVELS:
        case GL_TEXTURE_VIEW_MIN_LEVEL:
        case GL_TEXTURE_VIEW_MIN_LAYER:
        case GL_TEXTURE_VIEW_NUM_LEVELS:
        case GL_TEXTURE_VIEW_NUM_LAYERS:
        case GL_TEXTURE_TARGET:
        case GL_NUM_SPARSE_LEVELS_ARB:
            return false;
        default:
            return false;
    }
}

bool validateTextureParameterValues(GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return false;
    }
    switch (pname) {
        case GL_TEXTURE_MIN_LOD:
        case GL_TEXTURE_MAX_LOD:
        case GL_TEXTURE_LOD_BIAS:
        case GL_TEXTURE_MAX_ANISOTROPY:
            return std::isfinite(params[0]);
        case GL_TEXTURE_BORDER_COLOR:
            return std::isfinite(params[0]) && std::isfinite(params[1])
                && std::isfinite(params[2]) && std::isfinite(params[3]);
        default: {
            GLint integerParams[4] = {static_cast<GLint>(params[0]), 0, 0, 0};
            if (pname == GL_TEXTURE_SWIZZLE_RGBA) {
                integerParams[1] = static_cast<GLint>(params[1]);
                integerParams[2] = static_cast<GLint>(params[2]);
                integerParams[3] = static_cast<GLint>(params[3]);
            }
            return validateTextureParameterValues(pname, integerParams);
        }
    }
}

bool isValidPixelStorePname(GLenum pname) {
    switch (pname) {
        case GL_PACK_SWAP_BYTES:
        case GL_PACK_LSB_FIRST:
        case GL_PACK_ROW_LENGTH:
        case GL_PACK_SKIP_ROWS:
        case GL_PACK_SKIP_PIXELS:
        case GL_PACK_ALIGNMENT:
        case GL_PACK_IMAGE_HEIGHT:
        case GL_PACK_SKIP_IMAGES:
        case GL_PACK_COMPRESSED_BLOCK_WIDTH:
        case GL_PACK_COMPRESSED_BLOCK_HEIGHT:
        case GL_PACK_COMPRESSED_BLOCK_DEPTH:
        case GL_PACK_COMPRESSED_BLOCK_SIZE:
        case GL_UNPACK_SWAP_BYTES:
        case GL_UNPACK_LSB_FIRST:
        case GL_UNPACK_ROW_LENGTH:
        case GL_UNPACK_SKIP_ROWS:
        case GL_UNPACK_SKIP_PIXELS:
        case GL_UNPACK_ALIGNMENT:
        case GL_UNPACK_IMAGE_HEIGHT:
        case GL_UNPACK_SKIP_IMAGES:
        case GL_UNPACK_COMPRESSED_BLOCK_WIDTH:
        case GL_UNPACK_COMPRESSED_BLOCK_HEIGHT:
        case GL_UNPACK_COMPRESSED_BLOCK_DEPTH:
        case GL_UNPACK_COMPRESSED_BLOCK_SIZE:
            return true;
        // GL_MESA_pack_invert's parameter, while the extension is advertised.
        case GL_PACK_INVERT_MESA:
            return extensions::mesaPackInvertRequested();
        default:
            return false;
    }
}

bool isValidPixelStoreValue(GLenum pname, GLint value) {
    switch (pname) {
        case GL_PACK_ALIGNMENT:
        case GL_UNPACK_ALIGNMENT:
            return value == 1 || value == 2 || value == 4 || value == 8;
        case GL_PACK_SWAP_BYTES:
        case GL_PACK_LSB_FIRST:
        case GL_UNPACK_SWAP_BYTES:
        case GL_UNPACK_LSB_FIRST:
            return value == GL_FALSE || value == GL_TRUE;
        // GL_MESA_pack_invert: a boolean set from any value, zero as FALSE
        // and any other value as TRUE (section 2.2.1).
        case GL_PACK_INVERT_MESA:
            return true;
        default:
            return value >= 0;
    }
}

bool isValidFramebufferTarget(GLenum target) {
    return target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER;
}

bool isValidRenderbufferTarget(GLenum target) {
    return target == GL_RENDERBUFFER;
}

bool isValidRenderbufferFormat(GLenum internalFormat) {
    // GL 4.6 section 9.2.4: the context's table decides, the one the
    // named-renderbuffer entry points and the internal-format query use.
    return GLContext::acceptsRenderbufferFormat(internalFormat);
}

bool isValidRenderbufferParameterPname(GLenum pname) {
    switch (pname) {
        case GL_RENDERBUFFER_WIDTH:
        case GL_RENDERBUFFER_HEIGHT:
        case GL_RENDERBUFFER_INTERNAL_FORMAT:
        case GL_RENDERBUFFER_RED_SIZE:
        case GL_RENDERBUFFER_GREEN_SIZE:
        case GL_RENDERBUFFER_BLUE_SIZE:
        case GL_RENDERBUFFER_ALPHA_SIZE:
        case GL_RENDERBUFFER_DEPTH_SIZE:
        case GL_RENDERBUFFER_STENCIL_SIZE:
        case GL_RENDERBUFFER_SAMPLES:
            return true;
        // GL_AMD_framebuffer_multisample_advanced, while it is requested.
        case GL_RENDERBUFFER_STORAGE_SAMPLES_AMD:
            return extensions::amdFramebufferMultisampleAdvancedRequested();
        default:
            return false;
    }
}

bool isValidFramebufferAttachment(GLenum attachment) {
    // GL 4.6 §9.2.8 distinguishes two classes of enum:
    //  • Recognised attachment name (color-attachment-shaped in the
    //    0..31 range, or depth/stencil variants) — this function
    //    returns true so the dispatch layer hands control off to
    //    `framebufferTexture` which can then distinguish
    //    "out-of-MAX-range" (INVALID_OPERATION) from "truly
    //    unrecognised enum" (INVALID_ENUM).
    //  • Unrecognised shape — return false so dispatch emits
    //    INVALID_ENUM directly.
    //
    // CTS `geometry_shader.layered_fbo.fb_texture_invalid_attachment`
    // uses `COLOR_ATTACHMENT0 + MAX_COLOR_ATTACHMENTS` which is a
    // valid shape but exceeds MAX — it expects INVALID_OPERATION
    // from the entry point, which requires the dispatch-level gate
    // to accept the enum and defer to the context-level check.
    return (attachment >= GL_COLOR_ATTACHMENT0 && attachment <= GL_COLOR_ATTACHMENT0 + 31)
        || attachment == GL_DEPTH_ATTACHMENT
        || attachment == GL_STENCIL_ATTACHMENT
        || attachment == GL_DEPTH_STENCIL_ATTACHMENT
        || attachment == GL_FRONT_LEFT
        || attachment == GL_FRONT_RIGHT
        || attachment == GL_BACK_LEFT
        || attachment == GL_BACK_RIGHT
        || attachment == GL_DEPTH
        || attachment == GL_STENCIL;
}

bool isCubeMapFace(GLenum face) {
    return face == GL_TEXTURE_CUBE_MAP_POSITIVE_X ||
           face == GL_TEXTURE_CUBE_MAP_NEGATIVE_X ||
           face == GL_TEXTURE_CUBE_MAP_POSITIVE_Y ||
           face == GL_TEXTURE_CUBE_MAP_NEGATIVE_Y ||
           face == GL_TEXTURE_CUBE_MAP_POSITIVE_Z ||
           face == GL_TEXTURE_CUBE_MAP_NEGATIVE_Z;
}

bool isValidFramebufferAttachmentPname(GLenum pname) {
    switch (pname) {
        case GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE:
        case GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME:
        case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL:
        case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LAYER:
        case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_CUBE_MAP_FACE:
        case GL_FRAMEBUFFER_ATTACHMENT_LAYERED:
        case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_NUM_VIEWS_OVR:
        case GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_BASE_VIEW_INDEX_OVR:
        case GL_FRAMEBUFFER_ATTACHMENT_RED_SIZE:
        case GL_FRAMEBUFFER_ATTACHMENT_GREEN_SIZE:
        case GL_FRAMEBUFFER_ATTACHMENT_BLUE_SIZE:
        case GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE:
        case GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE:
        case GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE:
        case GL_FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE:
        case GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING:
            return true;
        default:
            return false;
    }
}

void markFramebufferFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseAFramebufferTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

void markTextureFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseATextureTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

bool isValidDebugSource(GLenum source, bool allowDontCare) {
    if (allowDontCare && source == GL_DONT_CARE) {
        return true;
    }
    switch (source) {
        case GL_DEBUG_SOURCE_API:
        case GL_DEBUG_SOURCE_WINDOW_SYSTEM:
        case GL_DEBUG_SOURCE_SHADER_COMPILER:
        case GL_DEBUG_SOURCE_THIRD_PARTY:
        case GL_DEBUG_SOURCE_APPLICATION:
        case GL_DEBUG_SOURCE_OTHER:
            return true;
        default:
            return false;
    }
}

bool isValidDebugInsertSource(GLenum source) {
    return source == GL_DEBUG_SOURCE_APPLICATION || source == GL_DEBUG_SOURCE_THIRD_PARTY;
}

bool isValidDebugType(GLenum type, bool allowDontCare) {
    if (allowDontCare && type == GL_DONT_CARE) {
        return true;
    }
    switch (type) {
        case GL_DEBUG_TYPE_ERROR:
        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR:
        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR:
        case GL_DEBUG_TYPE_PORTABILITY:
        case GL_DEBUG_TYPE_PERFORMANCE:
        case GL_DEBUG_TYPE_OTHER:
        case GL_DEBUG_TYPE_MARKER:
        case GL_DEBUG_TYPE_PUSH_GROUP:
        case GL_DEBUG_TYPE_POP_GROUP:
            return true;
        default:
            return false;
    }
}

bool isValidDebugSeverity(GLenum severity, bool allowDontCare) {
    if (allowDontCare && severity == GL_DONT_CARE) {
        return true;
    }
    switch (severity) {
        case GL_DEBUG_SEVERITY_HIGH:
        case GL_DEBUG_SEVERITY_MEDIUM:
        case GL_DEBUG_SEVERITY_LOW:
        case GL_DEBUG_SEVERITY_NOTIFICATION:
            return true;
        default:
            return false;
    }
}

bool isValidDebugObjectIdentifier(GLenum identifier) {
#ifndef GL_DISPLAY_LIST
#define GL_DISPLAY_LIST 0x82E7
#endif
    switch (identifier) {
        case GL_BUFFER:
        case GL_SHADER:
        case GL_PROGRAM:
        case GL_VERTEX_ARRAY:
        case GL_QUERY:
        case GL_PROGRAM_PIPELINE:
        case GL_TRANSFORM_FEEDBACK:
        case GL_SAMPLER:
        case GL_TEXTURE:
        case GL_RENDERBUFFER:
        case GL_FRAMEBUFFER:
        case GL_DISPLAY_LIST:
            return true;
        default:
            return false;
    }
}

bool isValidDebugSyncPointer(const void* ptr) {
    if (ptr == nullptr) {
        return false;
    }
    const auto& dispatch = Runtime::shared().dispatch();
    if (dispatch.glIsSync == nullptr) {
        return false;
    }
    return dispatch.glIsSync(reinterpret_cast<GLsync>(const_cast<void*>(ptr))) == GL_TRUE;
}

std::string stringFromGLText(GLsizei length, const GLchar* text) {
    if (text == nullptr) {
        return {};
    }
    if (length < 0) {
        return std::string(text);
    }
    return std::string(text, text + length);
}

void markDebugFunction(FunctionId id, std::string_view note) {
    Runtime::shared().coverageStore().markSmokeTested(id, kPhaseADebugTestId, note);
    Runtime::shared().refreshCurrentContextClaimedVersion();
}

MetalMemoryPressureState memoryPressureStateFromTestingLevel(
    std::uint64_t level) {
    if (level >= metalMemoryPressureStateValue(
            MetalMemoryPressureState::Critical)) {
        return MetalMemoryPressureState::Critical;
    }
    if (level >= metalMemoryPressureStateValue(MetalMemoryPressureState::Hard)) {
        return MetalMemoryPressureState::Hard;
    }
    if (level >= metalMemoryPressureStateValue(MetalMemoryPressureState::Soft)) {
        return MetalMemoryPressureState::Soft;
    }
    return MetalMemoryPressureState::Idle;
}

MetalOSMemoryPressureLevel osPressureForForcedMemoryPressure(
    MetalMemoryPressureState state) {
    switch (state) {
    case MetalMemoryPressureState::Soft:
    case MetalMemoryPressureState::Hard:
        return MetalOSMemoryPressureLevel::Warning;
    case MetalMemoryPressureState::Critical:
        return MetalOSMemoryPressureLevel::Critical;
    case MetalMemoryPressureState::Idle:
        return MetalOSMemoryPressureLevel::None;
    }
    return MetalOSMemoryPressureLevel::None;
}

std::uint64_t syntheticCurrentBytesForForcedMemoryPressure(
    MetalMemoryPressureState state) {
    switch (state) {
    case MetalMemoryPressureState::Soft:
        return 800;
    case MetalMemoryPressureState::Hard:
        return 1000;
    case MetalMemoryPressureState::Critical:
        return 1100;
    case MetalMemoryPressureState::Idle:
        return 0;
    }
    return 0;
}

bool equalsIgnoreCase(const char* actual, const char* expectedLowercase) {
    if (actual == nullptr || expectedLowercase == nullptr) {
        return false;
    }
    while (*actual != '\0' && *expectedLowercase != '\0') {
        const unsigned char actualChar =
            static_cast<unsigned char>(*actual);
        if (std::tolower(actualChar) != *expectedLowercase) {
            return false;
        }
        ++actual;
        ++expectedLowercase;
    }
    return *actual == '\0' && *expectedLowercase == '\0';
}

std::uint64_t memoryClassForceValueForTesting(std::uint64_t value) {
    if (value == 0) {
        return UINT64_MAX;
    }
    return metalMemoryPressureClassValue(
        metalMemoryPressureClassFromValue(value));
}

std::uint64_t memoryClassForceValueFromString(const char* value) {
    if (value == nullptr || value[0] == '\0' ||
        equalsIgnoreCase(value, "auto") ||
        equalsIgnoreCase(value, "off") ||
        equalsIgnoreCase(value, "disabled")) {
        return UINT64_MAX;
    }
    if (equalsIgnoreCase(value, "low")) {
        return metalMemoryPressureClassValue(MetalMemoryPressureClass::Low);
    }
    if (equalsIgnoreCase(value, "mid") ||
        equalsIgnoreCase(value, "medium")) {
        return metalMemoryPressureClassValue(MetalMemoryPressureClass::Mid);
    }
    if (equalsIgnoreCase(value, "high")) {
        return metalMemoryPressureClassValue(MetalMemoryPressureClass::High);
    }

    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(value, &end, 10);
    if (end != value && end != nullptr && *end == '\0') {
        return memoryClassForceValueForTesting(
            static_cast<std::uint64_t>(parsed));
    }
    return UINT64_MAX;
}

std::uint64_t memoryClassForceValueFromEnvironmentForTesting() {
    if (const char* value = std::getenv("APPGL_R5_FORCE_MEMORY_CLASS")) {
        return memoryClassForceValueFromString(value);
    }
    if (const char* value = std::getenv("APPGL_FORCE_MEMORY_CLASS")) {
        return memoryClassForceValueFromString(value);
    }
    return UINT64_MAX;
}
}  // namespace

Runtime& Runtime::shared() {
    static Runtime runtime;
    return runtime;
}

static bool appglHotpathInvariantHoistSubflagEnabled(const char* name) {
    return appglEnvEnabledDefaultOn("APPGL_HOTPATH_INVARIANT_HOIST") &&
           appglEnvEnabledDefaultOn(name);
}

Runtime::Runtime()
    : entryChecks_(appglEnvEnabledDefaultOff("APPGL_RECORD_CALLS") ? kRecordCallsCheck : 0u),
      hotpathInvariantVersionStringEnabled_(
          appglHotpathInvariantHoistSubflagEnabled(
              "APPGL_HOTPATH_INVARIANT_HOIST_VERSION_STRING")) {
    initializeDispatch();
    memoryPressureObserver_ = std::make_unique<MemoryPressureObserver>();
    // Install crash handlers that print a backtrace on SIGBUS/SIGSEGV so we
    // can diagnose deterministic late-sweep crashes (e.g. the 12648-test
    // SIGBUS on program_interface_query.subroutines-vertex).
    auto crashHandler = +[](int sig) {
        const char* name = sig == SIGBUS ? "SIGBUS" :
                           sig == SIGSEGV ? "SIGSEGV" :
                           sig == SIGABRT ? "SIGABRT" : "signal";
        fprintf(stderr, "\n[CRASH] caught %s, backtrace:\n", name);
        void* frames[64];
        int n = backtrace(frames, 64);
        backtrace_symbols_fd(frames, n, STDERR_FILENO);
        fflush(stderr);
        // Re-raise to preserve exit code.
        signal(sig, SIG_DFL);
        raise(sig);
    };
    signal(SIGBUS, crashHandler);
    signal(SIGSEGV, crashHandler);
}

Runtime::~Runtime() = default;

void Runtime::initializeDispatch() {
    installBootstrapDispatch(dispatch_, coverageStore_);
}

namespace {

// Set when recordFunctionInvocation refuses the generated entry point that
// called it: the entry point then takes its no-implementation exit, which
// reads and clears the flag to return the zero value of its type without
// counting the command as unimplemented.
thread_local bool tCommandRefused = false;

// The class of each generated entry point, from its name.
BeginEndCommandClass generatedCommandClass(FunctionId id) {
    static const auto classes = [] {
        std::array<BeginEndCommandClass, kGLFunctionCount> table{};
        table.fill(BeginEndCommandClass::ListCommand);
        for (const GLFunctionMetadata& function : kGLFunctionMetadata) {
            const auto index = static_cast<std::size_t>(function.id);
            if (index < table.size()) {
                table[index] = beginEndCommandClass(function.name);
            }
        }
        return table;
    }();
    const auto index = static_cast<std::size_t>(id);
    return index < classes.size() ? classes[index] : BeginEndCommandClass::ListCommand;
}

}  // namespace

GLDispatchTable& Runtime::dispatch() {
    return dispatch_;
}

const GLDispatchTable& Runtime::dispatch() const {
    return dispatch_;
}

bool Runtime::recordFunctionInvocation(FunctionId id, std::string_view functionName) {
    // Every generated entry point calls this before it reads the dispatch
    // table, which makes it the one place where the Begin/End rule reaches
    // all of them. One load answers the common case, and the entry point
    // tests the result it already holds in a register.
    const std::uint32_t checks = entryChecks_.load(std::memory_order_relaxed);
    if (checks == 0) {
        return false;
    }
    bool refused = false;
    if (checks >= kContextCommandChecks) {
        const BeginEndCommandClass commandClass = generatedCommandClass(id);
        GLContext* context = gCurrentContext;
        refused = commandClass != BeginEndCommandClass::Allowed &&
                  context != nullptr &&
                  !context->admitCommand(commandClass, functionName);
        tCommandRefused = refused;
    }
    if ((checks & kRecordCallsCheck) != 0) {
        coverageStore_.recordCall(id);
        traceLog_.append(std::string(functionName));
    }
    return refused;
}

bool Runtime::admitCommand(std::string_view functionName) {
    GLContext* context = gCurrentContext;
    if (context == nullptr || !context->commandChecksApply()) {
        return true;
    }
    const std::string_view name = commandNameOfFunction(functionName);
    return context->admitCommand(beginEndCommandClass(name),
                                 name.empty() ? functionName : name);
}

void Runtime::noteContextCommandChecks(bool active) {
    if (active) {
        entryChecks_.fetch_add(kContextCommandChecks, std::memory_order_relaxed);
    } else {
        entryChecks_.fetch_sub(kContextCommandChecks, std::memory_order_relaxed);
    }
}

bool Runtime::takeCommandRefusal() {
    const bool refused = tCommandRefused;
    tCommandRefused = false;
    return refused;
}

void Runtime::recordBootstrapTrace(std::string message) {
    traceLog_.append(std::move(message));
}

void Runtime::recordUnimplemented(FunctionId id, std::string_view functionName) {
    coverageStore_.markStubbed(id, "Entry point exported, but backend work is not implemented yet.");
    coverageStore_.recordUnimplementedHit(id);
    traceLog_.append(std::string(functionName) + " -> stubbed");
    if (gCurrentContext != nullptr) {
        // Landing C 3g: pushError forwards into Runtime::recordError, so a
        // single cross-wired call reaches both the glGetError queue and the
        // runtime ring buffer with the correct function tag. No more
        // separate recordError fan-out — the previous implementation
        // double-counted unimplemented hits because the context-level
        // pushError would emit an "<internal>" record alongside the
        // explicit named record.
        const std::string stubMessage =
            std::string(functionName) + " is not implemented in AppGL yet.";
        gCurrentContext->pushError(GL_INVALID_OPERATION, functionName, stubMessage);
        gCurrentContext->emitDebugMessage(
            GL_DEBUG_SOURCE_APPLICATION,
            GL_DEBUG_TYPE_ERROR,
            1,
            GL_DEBUG_SEVERITY_HIGH,
            stubMessage
        );
    } else {
        // No current context — fall back to direct ring buffer recording
        // so the unimplemented hit is still visible in the diagnostics
        // dump even when the failing call happened outside a live context.
        ErrorRecord record;
        record.function = std::string(functionName);
        record.errorEnum = GL_INVALID_OPERATION;
        record.message = std::string(functionName) + " is not implemented in AppGL yet.";
        recordError(std::move(record));
    }
}

// Names that should silently no-op rather than push a fixed-function-stub
// ring entry. These are compat-profile entry points BAR (and other engines)
// expect to work as no-ops under a core-profile-translated context — keeping
// them in the diagnostic ring is pure noise. Matches the spirit of
// `isCompatNoOpEnableCap` for cap enums.
//
// The bootstrap trace line still fires so coverage tooling can prove the
// stub was called; only the error-log push is skipped.
//
// To add a name: append it here, document why in a one-line comment, and the
// next BAR-side run will see one fewer steady-state errorLog entry.
static bool isSilentlyAcceptedFixedFunctionStub(std::string_view functionName) {
    // glPushAttrib / glPopAttrib: BAR's Lua bindings wrap every widget draw
    // in a save/restore-state pair, ~14 hits per frame in the select-menu
    // smoke. The underlying state mirror already absorbs the relevant
    // toggles, so the push/pop pair is a true no-op for the translated path.
    if (functionName == "glPushAttrib") return true;
    if (functionName == "glPopAttrib") return true;
    // glColor3f: rare hit from a single Lua widget code path (~1 per run).
    // The fixed-function colour register has no Metal analogue and BAR
    // never reads it back through GL — it ends up driving an immediate-mode
    // vertex stream that the translated pipeline doesn't sample.
    if (functionName == "glColor3f") return true;
    // Phase 8X Group 4d follow-up⁴ §6d — legacy compat entry
    // points BAR's verification round flagged as steady-state noise:
    //
    //   glColor4f    — same rationale as glColor3f, just the alpha-bearing
    //                  variant. The fixed-function colour register has no
    //                  Metal analogue and translated draws never sample it.
    //   glRectf      — emits an immediate-mode quad. The translated path
    //                  never reaches the immediate-mode vertex stream the
    //                  compat profile would push, so there's no draw to
    //                  drop on the floor — the call is silently absorbed
    //                  the same way glBegin/glEnd are.
    if (functionName == "glColor4f") return true;
    if (functionName == "glRectf") return true;
    // Phase 8X Group 4d follow-up¹⁸ — four more compat-profile fixed-function
    // entry points BAR's verification round pinned as steady-state noise, all
    // originating from `rts/Lua/LuaOpenGL::ResetGLState` at `LuaOpenGL.cpp`
    // lines 500-578 which runs on every widget-draw boundary:
    //
    //   glMaterialfv — fixed-function material-colour uploads for the legacy
    //                  lighting pipeline. AppGL has no fixed-function lighting
    //                  (see `isCompatNoOpEnableCap`'s GL_LIGHTING/GL_LIGHT0/
    //                  GL_LIGHT1 entries), so the material register is never
    //                  sampled. BAR's reset path calls it ~4 times per pass
    //                  with the ambient/diffuse/specular/emission slots.
    //   glMaterialf  — scalar variant for the shininess exponent. Same
    //                  rationale — the fixed-function lighting pipeline is
    //                  absent, so the exponent upload has no semantic.
    //   glAlphaFunc  — configures the compat-profile alpha-test comparison.
    //                  Outside AppGLCompatFeature::AlphaTest admission it
    //                  stays silent for legacy reset-path noise; inside that
    //                  gate the global symbol routes to real context state.
    //   glTexEnvi    — fixed-function texture-environment combiner setup.
    //                  AppGL's translated path runs everything through
    //                  GLSL core-profile shaders, so the compat combiner
    //                  register has no effect on any draw.
    if (functionName == "glMaterialfv") return true;
    if (functionName == "glMaterialf") return true;
    if (functionName == "glAlphaFunc") return true;
    if (functionName == "glTexEnvi") return true;
    return false;
}

void Runtime::recordFixedFunctionStub(std::string_view functionName) {
    // Fixed-function compat-profile entry points intentionally no-op.
    // We publish a diagnostic ring entry (errorEnum = 0 so it doesn't
    // masquerade as a real GL error and doesn't reach the engine-facing
    // glGetError queue) that tooling can surface to show which legacy
    // symbols a client is touching. The ErrorRecord dedupe collapses
    // per-frame spam so a 120 Hz caller hitting glMatrixMode still
    // only produces a single ring entry with a bumped count.
    //
    // Names on the silent-accept allowlist skip the ring push entirely —
    // the bootstrap trace line still fires so the call is observable to
    // coverage tooling, but the steady-state error log stays clean.
    //
    // A stub has no effect to withhold between Begin and End; a command
    // that is not allowed there still generates its INVALID_OPERATION.
    if (commandChecksActive()) {
        (void)admitCommand(functionName);
    }
    if (!isSilentlyAcceptedFixedFunctionStub(functionName)) {
        ErrorRecord record;
        record.function = std::string(functionName);
        record.errorEnum = 0;
        record.message = std::string(functionName) +
                         " is a fixed-function compat-profile entry point and is stubbed in AppGL.";
        recordError(std::move(record));
    }
    traceLog_.append(std::string(functionName) + " -> fixed-function stub");
}

void Runtime::makeCurrent(GLContext* context) {
    gCurrentContext = context;
    if (context != nullptr) {
        noteRenderer(context->rendererString());
        refreshCurrentContextClaimedVersion();
    }
    std::lock_guard<std::mutex> lock(contextMutex_);
    if (context != nullptr && isContextLiveLocked(context)) {
        diagnosticContext_ = context;
    } else if (context == nullptr) {
        diagnosticContext_ = liveContexts_.empty() ? nullptr : *liveContexts_.begin();
    }
}

GLContext* Runtime::currentContext() {
    return gCurrentContext;
}

MetalMemoryPressureSnapshot Runtime::sampleMemoryPressure(
    MetalMemoryPressureInputs inputs) {
    inputs = applyForcedMemoryClassInputForTesting(inputs);
    MetalMemoryPressureStateMachine fallbackPressureMachine;
    MetalMemoryPressureSnapshot snapshot = memoryPressureObserver_
        ? memoryPressureObserver_->sample(inputs)
        : sampleMetalMemoryPressure(fallbackPressureMachine, inputs);
    return applyForcedMemoryPressureForTesting(snapshot);
}

MetalMemoryPressureSnapshot Runtime::sampleMemoryPressureForR5Boundary(
    MetalMemoryPressureInputs inputs) {
    inputs = applyForcedMemoryClassInputForTesting(inputs);
    MetalMemoryPressureStateMachine fallbackPressureMachine;
    MetalMemoryPressureSnapshot snapshot = memoryPressureObserver_
        ? memoryPressureObserver_->sampleAndConsumePending(inputs)
        : sampleMetalMemoryPressure(fallbackPressureMachine, inputs);
    return applyForcedMemoryPressureForTesting(snapshot);
}

MetalMemoryPressureSnapshot Runtime::applyForcedMemoryPressureForTesting(
    MetalMemoryPressureSnapshot snapshot) const {
    const std::uint64_t forcedClass = forcedMemoryClassValueForTesting();
    if (forcedClass != kMemoryClassForceDisabled) {
        const MetalMemoryPressureClass memoryClass =
            metalMemoryPressureClassFromValue(forcedClass);
        snapshot.inputs.memoryClass =
            metalMemoryPressureClassValue(memoryClass);
        snapshot.watermarks =
            metalMemoryPressureWatermarksForClass(memoryClass);
    }

    const std::uint64_t forcedLevel =
        forcedMemoryPressureLevelForTesting_.load(std::memory_order_acquire);
    if (forcedLevel == kMemoryPressureForceDisabled) {
        return snapshot;
    }

    const MetalMemoryPressureState forcedState =
        memoryPressureStateFromTestingLevel(forcedLevel);
    constexpr std::uint64_t kSyntheticRecommendedBytes = 1000;
    const std::uint64_t currentBytes =
        syntheticCurrentBytesForForcedMemoryPressure(forcedState);
    snapshot.inputs.currentAllocatedBytes = currentBytes;
    snapshot.inputs.recommendedWorkingSetBytes = kSyntheticRecommendedBytes;
    snapshot.inputs.recommendedWorkingSetAvailable = 1;
    snapshot.inputs.osPressure = static_cast<std::uint64_t>(
        osPressureForForcedMemoryPressure(forcedState));
    snapshot.workingSetRatioPermyriad =
        metalMemoryPressurePermyriad(currentBytes,
                                     kSyntheticRecommendedBytes);
    snapshot.workingSetRatioValid = 1;
    snapshot.workingSetRatio =
        static_cast<double>(currentBytes) /
        static_cast<double>(kSyntheticRecommendedBytes);
    snapshot.state = metalMemoryPressureStateValue(forcedState);
    return snapshot;
}

MetalMemoryPressureInputs Runtime::applyForcedMemoryClassInputForTesting(
    MetalMemoryPressureInputs inputs) const {
    const std::uint64_t forcedClass = forcedMemoryClassValueForTesting();
    if (forcedClass == kMemoryClassForceDisabled) {
        return inputs;
    }
    inputs.memoryClass =
        metalMemoryPressureClassValue(
            metalMemoryPressureClassFromValue(forcedClass));
    return inputs;
}

std::uint64_t Runtime::forcedMemoryClassValueForTesting() const {
    const std::uint64_t forcedClass =
        forcedMemoryClassForTesting_.load(std::memory_order_acquire);
    if (forcedClass != kMemoryClassForceDisabled) {
        return forcedClass;
    }
    return memoryClassForceValueFromEnvironmentForTesting();
}

bool Runtime::r5EvictionEnabledCached() {
    const std::uint8_t cached =
        r5EvictionEnabledCache_.load(std::memory_order_acquire);
    if (cached == kR5EvictionFlagDisabled) {
        return false;
    }
    // Keep the default-off present path to an atomic load. Enabled/unknown
    // states refresh through the canonical feature-flag resolver so explicit
    // test/app entry points can still observe at-call env changes.
    if (cached == kR5EvictionFlagEnabled) {
        return refreshR5EvictionEnabled();
    }
    return refreshR5EvictionEnabled();
}

bool Runtime::refreshR5EvictionEnabled() {
    const bool enabled = feature_flags::isBooleanFlagEnabled(
        "r5_eviction",
        {"R5Eviction", "r5-derived-cache-eviction"},
        {"APPGL_R5_EVICTION", "APPGL_R5_EVICTION_ENABLE"},
        false);
    r5EvictionEnabledCache_.store(enabled ? kR5EvictionFlagEnabled
                                          : kR5EvictionFlagDisabled,
                                  std::memory_order_release);
    return enabled;
}

bool Runtime::r8HeapSegmentationEnabledCached() {
    const std::uint8_t cached =
        r8HeapSegmentationEnabledCache_.load(std::memory_order_acquire);
    if (cached == kR8HeapSegmentationFlagDisabled) {
        return false;
    }
    if (cached == kR8HeapSegmentationFlagEnabled) {
        return refreshR8HeapSegmentationEnabled();
    }
    return refreshR8HeapSegmentationEnabled();
}

bool Runtime::refreshR8HeapSegmentationEnabled() {
    const bool enabled = feature_flags::isBooleanFlagEnabled(
        "r8_heap_segmentation",
        {"R8HeapSegmentation",
         "r8-heap-segmentation",
         "r8-heap-segmentation-model"},
        {"APPGL_R8_HEAP_SEGMENTATION",
         "APPGL_R8_HEAP_SEGMENTATION_ENABLE"},
        false);
    r8HeapSegmentationEnabledCache_.store(
        enabled ? kR8HeapSegmentationFlagEnabled
                : kR8HeapSegmentationFlagDisabled,
        std::memory_order_release);
    return enabled;
}

std::uint64_t Runtime::forceMemoryPressureLevelForTesting(
    std::uint64_t level) {
    refreshR5EvictionEnabled();
    if (level == 0 || level == kMemoryPressureForceDisabled) {
        forcedMemoryPressureLevelForTesting_.store(
            kMemoryPressureForceDisabled,
            std::memory_order_release);
        if (memoryPressureObserver_) {
            memoryPressureObserver_->injectOSPressureForTesting(
                MetalOSMemoryPressureLevel::None);
        }
        return 0;
    }

    const MetalMemoryPressureState forcedState =
        memoryPressureStateFromTestingLevel(level);
    forcedMemoryPressureLevelForTesting_.store(
        metalMemoryPressureStateValue(forcedState),
        std::memory_order_release);
    if (memoryPressureObserver_) {
        memoryPressureObserver_->injectOSPressureForTesting(
            osPressureForForcedMemoryPressure(forcedState));
    }
    return metalMemoryPressureStateValue(forcedState);
}

std::uint64_t Runtime::forceMemoryClassForTesting(
    std::uint64_t memoryClass) {
    refreshR5EvictionEnabled();
    const std::uint64_t forcedClass =
        memoryClassForceValueForTesting(memoryClass);
    forcedMemoryClassForTesting_.store(forcedClass, std::memory_order_release);
    if (forcedClass == kMemoryClassForceDisabled) {
        return 0;
    }
    return forcedClass;
}

void Runtime::registerContext(GLContext* context) {
    if (context == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(contextMutex_);
    liveContexts_.insert(context);
    diagnosticContext_ = context;
}

void Runtime::unregisterContext(GLContext* context) {
    if (context == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(contextMutex_);
    // Capture a final inventory BEFORE the context leaves the live set so a
    // post-mortem diagnostic dump (like the BAR engine's DestroyWindowAndContext
    // hook) can report non-zero counts even though the context is gone by the
    // time the writer runs. Runs under contextMutex_ so we know `context` is
    // still a live pointer; we cannot simply re-query after erase.
    snapshotContextInventoryLocked(context);
    liveContexts_.erase(context);
    if (diagnosticContext_ == context) {
        diagnosticContext_ = liveContexts_.empty() ? nullptr : *liveContexts_.begin();
    }
    // Clear the current-context slot on THIS thread if it still points at the
    // context being destroyed. Other threads cannot be reached through thread_local
    // storage, but isContextLiveLocked() protects diagnostic readers on those
    // threads from dereferencing a freed pointer.
    if (gCurrentContext == context) {
        gCurrentContext = nullptr;
    }
}

void Runtime::snapshotContextInventoryLocked(GLContext* context) {
    if (context == nullptr) {
        return;
    }
    auto& store = context->objects();
    InventorySnapshot snap;
    snap.valid = true;
    snap.buffers = store.buffers().size();
    snap.textures = store.textures().size();
    snap.samplers = store.samplers().size();
    snap.renderbuffers = store.renderbuffers().size();
    snap.framebuffers = store.framebuffers().size();
    snap.vertexArrays = store.vertexArrays().size();
    snap.shaders = store.shaders().size();
    snap.programs = store.programs().size();
    snap.queries = store.queries().size();
    snap.syncs = store.syncs().size();
    snap.transformFeedbacks = store.transformFeedbacks().size();
    store.buffers().forEach([&snap](GLuint, GLBufferObject& buffer) {
        snap.bufferBytes += static_cast<std::uint64_t>(buffer.size > 0 ? buffer.size : 0);
    });
    store.textures().forEach([&snap](GLuint, GLTextureObject& texture) {
        for (const auto& [level, image] : texture.levels) {
            (void)level;
            snap.textureBytes += static_cast<std::uint64_t>(image.rgba8.size())
                + static_cast<std::uint64_t>(image.nativeData.size());
        }
    });
    store.renderbuffers().forEach([&snap](GLuint, GLRenderbufferObject& rb) {
        snap.renderbufferBytes += static_cast<std::uint64_t>(rb.rgba8.size())
            + static_cast<std::uint64_t>(rb.nativeData.size())
            + static_cast<std::uint64_t>(rb.depth32.size() * sizeof(GLfloat))
            + static_cast<std::uint64_t>(rb.stencil8.size());
    });
    const auto metal = context->metalResourceInventory();
    snap.metalDeviceAllocatedBytes = metal.deviceAllocatedBytes;
    snap.metalBufferCount = metal.bufferCount;
    snap.metalBufferBytes = metal.bufferBytes;
    snap.metalTextureCount = metal.textureCount;
    snap.metalTextureBytes = metal.textureBytes;
    snap.metalRenderbufferTextureCount = metal.renderbufferTextureCount;
    snap.metalRenderbufferTextureBytes = metal.renderbufferTextureBytes;
    snap.metalTextureViewCount = metal.textureViewCount;
    snap.metalTextureViewBytes = metal.textureViewBytes;
    snap.metalSamplerCount = metal.samplerCount;
    snap.metalRenderPipelineCount = metal.renderPipelineCount;
    snap.metalComputePipelineCount = metal.computePipelineCount;
    snap.metalFunctionCount = metal.functionCount;
    snap.metalLibraryCacheEntries = metal.libraryCacheEntries;
    snap.metalInventory = metal;
    snap.metalInventory.residencyRows.clear();
    snap.metalInventory.r5OrderingCandidates.clear();
    snap.metalInventory.r5Ordering.snapshotRowsStripped = 1;
    snap.metalInventory.r5Ordering.rowsExported = 0;
    snap.metalInventory.r5Ordering.rowsTruncated =
        snap.metalInventory.r5Ordering.rowsSeen;
    snap.metalInventory.r5Ordering.candidatesExported = 0;
    snap.metalInventory.r5Ordering.candidatesTruncated =
        snap.metalInventory.r5Ordering.candidateRows;
    snap.metalFrameGraphBufferCount = metal.frameGraphBufferCount;
    snap.metalFrameGraphBufferBytes = metal.frameGraphBufferBytes;
    snap.metalFrameGraphTextureCount = metal.frameGraphTextureCount;
    snap.metalFrameGraphTextureBytes = metal.frameGraphTextureBytes;
    snap.metalFrameGraphDrawableCount = metal.frameGraphDrawableCount;
    snap.metalFrameGraphDrawableTextureBytes = metal.frameGraphDrawableTextureBytes;
    snap.metalFrameGraphSamplerCount = metal.frameGraphSamplerCount;
    snap.metalFrameGraphRenderPipelineCount = metal.frameGraphRenderPipelineCount;
    snap.metalFrameGraphComputePipelineCount = metal.frameGraphComputePipelineCount;
    snap.metalFrameGraphFunctionCount = metal.frameGraphFunctionCount;
    snap.metalFrameGraphLibraryCount = metal.frameGraphLibraryCount;
    snap.metalFrameGraphDepthStencilStateCount = metal.frameGraphDepthStencilStateCount;
    snap.metalFrameGraphBinaryArchiveCount = metal.frameGraphBinaryArchiveCount;
    const auto metrics = context->pipelineCacheMetrics();
    snap.pipelineCacheHits = metrics.hits;
    snap.pipelineCacheMisses = metrics.misses;
    // Phase 8X Group 4d follow-up⁴ — capture the new build attempt/failure
    // counters so the post-mortem snapshot disambiguates "never tried"
    // (attempts==0) from "tried and always failed" (attempts>0,
    // failures==attempts) at teardown time too.
    snap.pipelineBuildAttempts = metrics.buildAttempts;
    snap.pipelineBuildFailures = metrics.buildFailures;
    snap.pipelineCumulativeBuildMillis = metrics.cumulativeBuildMillis;
    lastKnownInventory_ = snap;
}

bool Runtime::isContextLiveLocked(GLContext* context) const {
    if (context == nullptr) {
        return false;
    }
    return liveContexts_.find(context) != liveContexts_.end();
}

GLContext* Runtime::diagnosticContextLocked() const {
    if (isContextLiveLocked(gCurrentContext)) {
        return gCurrentContext;
    }
    if (isContextLiveLocked(diagnosticContext_)) {
        return diagnosticContext_;
    }
    return nullptr;
}

std::mutex& Runtime::contextMutex() {
    return contextMutex_;
}

std::string Runtime::claimedVersionString() const {
    // Declarative constant (Phase 8X Landing C). See
    // CoverageStore::claimedVersion for the rationale — this is what
    // glGetString(GL_VERSION) reports, independent of coverage walk.
    return CoverageStore::claimedVersion();
}

void Runtime::refreshCurrentContextClaimedVersion() {
    if (gCurrentContext != nullptr) {
        if (hotpathInvariantVersionStringEnabled_ &&
            gCurrentContext->claimedVersionStringSeeded()) {
            return;
        }
        gCurrentContext->setClaimedVersionString(claimedVersionString());
    }
}

void Runtime::noteRenderer(std::string renderer) {
    rendererString_ = std::move(renderer);
}

void Runtime::recordShaderTranslation(ShaderTranslationRecord record) {
    std::lock_guard<std::mutex> lock(translationMutex_);
    // Keep last 32 translations to avoid unbounded growth. The lifetime
    // counter below is intentionally independent of the ring size so test
    // harnesses can measure "how many records were pushed in this window"
    // as a simple (after - before) delta even after the ring has wrapped.
    if (shaderTranslations_.size() >= 32) {
        shaderTranslations_.erase(shaderTranslations_.begin());
    }
    shaderTranslations_.push_back(std::move(record));
    ++shaderTranslationsEverPushed_;
}

std::uint64_t Runtime::shaderTranslationCount() {
    std::lock_guard<std::mutex> lock(translationMutex_);
    return shaderTranslationsEverPushed_;
}

std::vector<Runtime::ShaderTranslationRecord> Runtime::shaderTranslationSnapshot() {
    std::lock_guard<std::mutex> lock(translationMutex_);
    return shaderTranslations_;
}

void Runtime::recordError(ErrorRecord record) {
    std::lock_guard<std::mutex> lock(errorLogMutex_);
    // Every observed error event bumps the lifetime counter, including
    // the dedupe-collapse path below. Test harnesses use the counter
    // delta to assert "this call recorded an error" in a way that is
    // robust to ring eviction AND duplicate collapsing — asserting on
    // errorLog_.size() fails in both of those cases even though the
    // error was correctly captured.
    ++errorLogEventsObserved_;
    // Collapse into the previous entry if it's the same function+error enum.
    // Spammy stub paths (e.g. a thousand copies of "glFoo is not implemented"
    // fired every frame) otherwise fill the 64-entry ring immediately and hide
    // everything that came before them.
    if (!errorLog_.empty()) {
        auto& back = errorLog_.back();
        if (back.function == record.function && back.errorEnum == record.errorEnum) {
            ++back.count;
            return;
        }
    }
    if (errorLog_.size() >= 64) {
        errorLog_.erase(errorLog_.begin());
    }
    record.count = 1;
    errorLog_.push_back(std::move(record));
}

std::uint64_t Runtime::errorLogCount() {
    std::lock_guard<std::mutex> lock(errorLogMutex_);
    return errorLogEventsObserved_;
}

std::vector<Runtime::ErrorRecord> Runtime::errorLogSnapshot() {
    std::lock_guard<std::mutex> lock(errorLogMutex_);
    return errorLog_;
}

std::size_t Runtime::writeCoverageSnapshotJSON(char* out, std::size_t cap) {
    const std::string payload = coverageStore_.buildSnapshotJson(rendererString_, traceLog_.snapshot());
    const std::size_t required = payload.size() + 1;
    if (out == nullptr || cap == 0) {
        return required;
    }
    const std::size_t bytesToCopy = std::min(required - 1, cap - 1);
    std::memcpy(out, payload.data(), bytesToCopy);
    out[bytesToCopy] = '\0';
    return required;
}

std::size_t Runtime::writeDiagnosticsJSON(char* out, std::size_t cap) {
    // Hold the context mutex for the entire inventory walk so that a concurrent
    // context destruction (from any thread) cannot free the pointer we are
    // dereferencing. If `gCurrentContext` was cleared by unregisterContext on
    // this thread, the liveness check below will cleanly take the null branch.
    std::lock_guard<std::mutex> contextLock(contextMutex_);
    GLContext* const currentContext = diagnosticContextLocked();
    const bool contextIsLive = isContextLiveLocked(currentContext);

    std::ostringstream stream;
    stream << "{";
    stream << "\"renderer\":\"" << jsonEscape(rendererString_) << "\",";
    stream << "\"hasCurrentContext\":" << (contextIsLive ? "true" : "false") << ",";
    // Tells external tooling whether the objectStore/pipelineCache fields
    // reflect the CURRENT live context or the most recently destroyed context's
    // final snapshot. This is how BAR can distinguish an honest post-mortem
    // dump from a cold-boot dump with nothing to report.
    //
    // `metricsSource` mirrors `inventorySource` in the full writer (both the
    // object store and pipeline cache come from the same source). It's emitted
    // so tooling that polls both `appglDiagnosticsJSON` and
    // `appglLiveDiagnosticsJSON` can use a single uniform key.
    const char* const provenance =
        contextIsLive ? "live" : (lastKnownInventory_.valid ? "post-mortem-snapshot" : "empty");
    stream << "\"inventorySource\":\"" << provenance << "\",";
    stream << "\"metricsSource\":\"" << provenance << "\",";

    // ── Object store inventory ──
    // Live path: walk the current context's object store directly.
    // Post-mortem path: replay the snapshot captured at unregisterContext,
    // which reflects the most recently destroyed context's final state.
    // Cold-boot fallthrough: no live context, no snapshot — genuinely empty.
    stream << "\"objectStore\":{";
    std::uint64_t pipelineCacheHits = 0;
    std::uint64_t pipelineCacheMisses = 0;
    std::uint64_t pipelineBuildAttempts = 0;
    std::uint64_t pipelineBuildFailures = 0;
    double pipelineCumulativeBuildMillis = 0.0;
    GLContext::MetalResourceInventory metalInventory;
    auto writeExtendedObjectStoreFields =
        [&](const GLContext::MetalResourceInventory& inventory) {
            stream << ",\"genericTextureLevelImages\":"
                   << inventory.genericTextureLevelImages
                   << ",\"genericTextureLevelBytes\":"
                   << inventory.genericTextureLevelBytes
                   << ",\"cubeFaceLevelImages\":" << inventory.cubeFaceLevelImages
                   << ",\"cubeFaceLevelBytes\":" << inventory.cubeFaceLevelBytes
                   << ",\"expandedIndexBuffers\":"
                   << inventory.expandedIndexBuffers
                   << ",\"expandedIndexBytes\":" << inventory.expandedIndexBytes
                   << ",\"fp64SidecarBuffers\":"
                   << inventory.fp64SidecarBuffers
                   << ",\"fp64Sidecars\":" << inventory.fp64Sidecars
                   << ",\"fp64SidecarCpuBytes\":"
                   << inventory.fp64SidecarCpuBytes
                   << ",\"fp64SidecarMetalBuffers\":"
                   << inventory.fp64SidecarMetalBuffers
                   << ",\"fp64SidecarMetalBufferBytes\":"
                   << inventory.fp64SidecarMetalBufferBytes
                   << ",\"fp64SidecarMaxGeneration\":"
                   << inventory.fp64SidecarMaxGeneration
                   << ",\"textureBufferExpansions\":"
                   << inventory.textureBufferExpansionMetalBuffers
                   << ",\"textureBufferExpansionMetalBuffers\":"
                   << inventory.textureBufferExpansionMetalBuffers
                   << ",\"textureBufferExpansionMetalBufferBytes\":"
                   << inventory.textureBufferExpansionMetalBufferBytes
                   << ",\"imageAtomicSidecars\":"
                   << inventory.imageAtomicSidecars
                   << ",\"imageAtomicSidecarBytes\":"
                   << inventory.imageAtomicSidecarBytes
                   << ",\"imageAtomicDirtySidecars\":"
                   << inventory.imageAtomicDirtySidecars
                   << ",\"imageAtomicSidecarMetalBuffers\":"
                   << inventory.imageAtomicSidecarMetalBuffers
                   << ",\"imageAtomicSidecarMetalBufferBytes\":"
                   << inventory.imageAtomicSidecarMetalBufferBytes
                   << ",\"sparseBufferObjects\":"
                   << inventory.sparseBufferObjects
                   << ",\"sparseBufferPageTableBytes\":"
                   << inventory.sparseBufferPageTableBytes
                   << ",\"sparseBufferCommittedPages\":"
                   << inventory.sparseBufferCommittedPages
                   << ",\"sparseBufferCommittedBytes\":"
                   << inventory.sparseBufferCommittedBytes
                   << ",\"sparseTextureStates\":"
                   << inventory.sparseTextureStates
                   << ",\"sparseTextureCommittedRegions\":"
                   << inventory.sparseTextureCommittedRegions
                   << ",\"bufferStorageObjects\":"
                   << inventory.bufferStorageObjects
                   << ",\"bufferMetalObjects\":"
                   << inventory.bufferMetalObjects
                   << ",\"bufferReservedOnlyObjects\":"
                   << inventory.bufferReservedOnlyObjects
                   << ",\"textureInstantiatedObjects\":"
                   << inventory.textureInstantiatedObjects
                   << ",\"textureDefinedObjects\":"
                   << inventory.textureDefinedObjects
                   << ",\"textureViewObjects\":"
                   << inventory.textureViewObjects
                   << ",\"textureSparseObjects\":"
                   << inventory.textureSparseObjects
                   << ",\"textureReservedOnlyObjects\":"
                   << inventory.textureReservedOnlyObjects
                   << ",\"textureShadowHotspots\":{"
                   << "\"limit\":" << inventory.textureShadowHotspotLimit
                   << ",\"rows\":" << inventory.textureShadowHotspotRows
                   << ",\"truncated\":"
                   << inventory.textureShadowHotspotsTruncated
                   << ",\"textures\":[";
            for (std::size_t i = 0;
                 i < inventory.topTextureShadows.size(); ++i) {
                if (i != 0) {
                    stream << ",";
                }
                const auto& entry = inventory.topTextureShadows[i];
                stream << "{"
                       << "\"name\":" << entry.name << ","
                       << "\"target\":"
                       << static_cast<unsigned>(entry.target) << ","
                       << "\"viewSourceTexture\":"
                       << entry.viewSourceTexture << ","
                       << "\"shadowBytes\":" << entry.shadowBytes << ","
                       << "\"rgba8Bytes\":" << entry.rgba8Bytes << ","
                       << "\"nativeBytes\":" << entry.nativeBytes << ","
                       << "\"metalBytes\":" << entry.metalBytes << ","
                       << "\"swizzledViewBytes\":"
                       << entry.swizzledViewBytes << ","
                       << "\"samplingProxyBytes\":"
                       << entry.samplingProxyBytes << ","
                       << "\"imageLevels\":" << entry.imageLevels << ","
                       << "\"shadowImages\":" << entry.shadowImages << ","
                       << "\"definedImages\":" << entry.definedImages << ","
                       << "\"cubeFaceImages\":"
                       << entry.cubeFaceImages << ","
                       << "\"largestImageBytes\":"
                       << entry.largestImageBytes << ","
                       << "\"minLevel\":" << entry.minLevel << ","
                       << "\"maxLevel\":" << entry.maxLevel << ","
                       << "\"largestLevel\":" << entry.largestLevel << ","
                       << "\"internalFormat\":"
                       << static_cast<unsigned>(entry.internalFormat) << ","
                       << "\"sourceFormat\":"
                       << static_cast<unsigned>(entry.sourceFormat) << ","
                       << "\"sourceType\":"
                       << static_cast<unsigned>(entry.sourceType) << ","
                       << "\"width\":" << entry.width << ","
                       << "\"height\":" << entry.height << ","
                       << "\"depth\":" << entry.depth << ","
                       << "\"layers\":" << entry.layers << ","
                       << "\"samples\":" << entry.samples << ","
                       << "\"producerPendingBits\":"
                       << entry.producerPendingBits << ","
                       << "\"instantiated\":"
                       << static_cast<unsigned>(entry.instantiated) << ","
                       << "\"hasMetalTexture\":"
                       << static_cast<unsigned>(entry.hasMetalTexture) << ","
                       << "\"hasSwizzledView\":"
                       << static_cast<unsigned>(entry.hasSwizzledView) << ","
                       << "\"hasSamplingProxy\":"
                       << static_cast<unsigned>(entry.hasSamplingProxy) << ","
                       << "\"wasViewportRenderedTo\":"
                       << static_cast<unsigned>(
                              entry.wasViewportRenderedTo)
                       << ","
                       << "\"wasFramebufferRenderedTo\":"
                       << static_cast<unsigned>(
                              entry.wasFramebufferRenderedTo)
                       << ","
                       << "\"colorShadowAuthoritative\":"
                       << static_cast<unsigned>(
                              entry.colorShadowAuthoritative)
                       << ","
                       << "\"depthStencilShadowAuthoritative\":"
                       << static_cast<unsigned>(
                              entry.depthStencilShadowAuthoritative)
                       << ","
                       << "\"sparseTexture\":"
                       << static_cast<unsigned>(entry.sparseTexture)
                       << "}";
            }
            stream << "]}";
        };
    if (contextIsLive) {
        auto& store = currentContext->objects();

        // Walk buffers/textures explicitly to compute resident byte totals.
        std::uint64_t bufferBytes = 0;
        store.buffers().forEach([&bufferBytes](GLuint, GLBufferObject& buffer) {
            bufferBytes += static_cast<std::uint64_t>(buffer.size > 0 ? buffer.size : 0);
        });
        std::uint64_t textureBytes = 0;
        store.textures().forEach([&textureBytes](GLuint, GLTextureObject& texture) {
            for (const auto& [level, image] : texture.levels) {
                (void)level;
                textureBytes += static_cast<std::uint64_t>(image.rgba8.size())
                    + static_cast<std::uint64_t>(image.nativeData.size());
            }
        });
        std::uint64_t renderbufferBytes = 0;
        store.renderbuffers().forEach([&renderbufferBytes](GLuint, GLRenderbufferObject& rb) {
            renderbufferBytes += static_cast<std::uint64_t>(rb.rgba8.size())
                + static_cast<std::uint64_t>(rb.nativeData.size())
                + static_cast<std::uint64_t>(rb.depth32.size() * sizeof(GLfloat))
                + static_cast<std::uint64_t>(rb.stencil8.size());
        });
        metalInventory = currentContext->metalResourceInventory();

        // C52 opt-pass instrument: the per-draw profilers' stderr dumps are
        // teardown-gated and real apps (WZ autogame) self-exit without
        // teardown — emit the aggregates here so every interval carries them
        // and the analysis reads deltas like every other counter.
        const std::string drawProfileJson =
            currentContext->drawProfileDiagnosticsJson();
        if (!drawProfileJson.empty()) {
            stream << "\"drawProfile\":" << drawProfileJson << ",";
        }

        // S25 Rung-1 instruments: always-on pacing histogram + hitch
        // tiers + parallel-encode share. Cumulative like every other
        // counter here — pacing analysis (p50/p99) takes bucket deltas
        // between intervals.
        const std::string pacingJson =
            currentContext->framePacingDiagnosticsJson();
        if (!pacingJson.empty()) {
            stream << "\"framePacing\":" << pacingJson << ",";
        }

        stream << "\"buffers\":" << store.buffers().size() << ",";
        stream << "\"textures\":" << store.textures().size() << ",";
        stream << "\"samplers\":" << store.samplers().size() << ",";
        stream << "\"renderbuffers\":" << store.renderbuffers().size() << ",";
        stream << "\"framebuffers\":" << store.framebuffers().size() << ",";
        stream << "\"vertexArrays\":" << store.vertexArrays().size() << ",";
        stream << "\"shaders\":" << store.shaders().size() << ",";
        stream << "\"programs\":" << store.programs().size() << ",";
        stream << "\"queries\":" << store.queries().size() << ",";
        stream << "\"syncs\":" << store.syncs().size() << ",";
        stream << "\"transformFeedbacks\":" << store.transformFeedbacks().size() << ",";
        stream << "\"bufferBytes\":" << bufferBytes << ",";
        stream << "\"textureBytes\":" << textureBytes << ",";
        stream << "\"renderbufferBytes\":" << renderbufferBytes;
        writeExtendedObjectStoreFields(metalInventory);

        const auto metrics = currentContext->pipelineCacheMetrics();
        pipelineCacheHits = metrics.hits;
        pipelineCacheMisses = metrics.misses;
        pipelineBuildAttempts = metrics.buildAttempts;
        pipelineBuildFailures = metrics.buildFailures;
        pipelineCumulativeBuildMillis = metrics.cumulativeBuildMillis;
    } else if (lastKnownInventory_.valid) {
        const auto& snap = lastKnownInventory_;
        metalInventory = snap.metalInventory;
        stream << "\"buffers\":" << snap.buffers << ",";
        stream << "\"textures\":" << snap.textures << ",";
        stream << "\"samplers\":" << snap.samplers << ",";
        stream << "\"renderbuffers\":" << snap.renderbuffers << ",";
        stream << "\"framebuffers\":" << snap.framebuffers << ",";
        stream << "\"vertexArrays\":" << snap.vertexArrays << ",";
        stream << "\"shaders\":" << snap.shaders << ",";
        stream << "\"programs\":" << snap.programs << ",";
        stream << "\"queries\":" << snap.queries << ",";
        stream << "\"syncs\":" << snap.syncs << ",";
        stream << "\"transformFeedbacks\":" << snap.transformFeedbacks << ",";
        stream << "\"bufferBytes\":" << snap.bufferBytes << ",";
        stream << "\"textureBytes\":" << snap.textureBytes << ",";
        stream << "\"renderbufferBytes\":" << snap.renderbufferBytes;
        writeExtendedObjectStoreFields(metalInventory);

        pipelineCacheHits = snap.pipelineCacheHits;
        pipelineCacheMisses = snap.pipelineCacheMisses;
        pipelineBuildAttempts = snap.pipelineBuildAttempts;
        pipelineBuildFailures = snap.pipelineBuildFailures;
        pipelineCumulativeBuildMillis = snap.pipelineCumulativeBuildMillis;
        metalInventory.deviceAllocatedBytes = snap.metalDeviceAllocatedBytes;
        metalInventory.bufferCount = snap.metalBufferCount;
        metalInventory.bufferBytes = snap.metalBufferBytes;
        metalInventory.textureCount = snap.metalTextureCount;
        metalInventory.textureBytes = snap.metalTextureBytes;
        metalInventory.renderbufferTextureCount = snap.metalRenderbufferTextureCount;
        metalInventory.renderbufferTextureBytes = snap.metalRenderbufferTextureBytes;
        metalInventory.textureViewCount = snap.metalTextureViewCount;
        metalInventory.textureViewBytes = snap.metalTextureViewBytes;
        metalInventory.samplerCount = snap.metalSamplerCount;
        metalInventory.renderPipelineCount = snap.metalRenderPipelineCount;
        metalInventory.computePipelineCount = snap.metalComputePipelineCount;
        metalInventory.functionCount = snap.metalFunctionCount;
        metalInventory.libraryCacheEntries = snap.metalLibraryCacheEntries;
        metalInventory.frameGraphBufferCount = snap.metalFrameGraphBufferCount;
        metalInventory.frameGraphBufferBytes = snap.metalFrameGraphBufferBytes;
        metalInventory.frameGraphTextureCount = snap.metalFrameGraphTextureCount;
        metalInventory.frameGraphTextureBytes = snap.metalFrameGraphTextureBytes;
        metalInventory.frameGraphDrawableCount = snap.metalFrameGraphDrawableCount;
        metalInventory.frameGraphDrawableTextureBytes = snap.metalFrameGraphDrawableTextureBytes;
        metalInventory.frameGraphSamplerCount = snap.metalFrameGraphSamplerCount;
        metalInventory.frameGraphRenderPipelineCount = snap.metalFrameGraphRenderPipelineCount;
        metalInventory.frameGraphComputePipelineCount = snap.metalFrameGraphComputePipelineCount;
        metalInventory.frameGraphFunctionCount = snap.metalFrameGraphFunctionCount;
        metalInventory.frameGraphLibraryCount = snap.metalFrameGraphLibraryCount;
        metalInventory.frameGraphDepthStencilStateCount = snap.metalFrameGraphDepthStencilStateCount;
        metalInventory.frameGraphBinaryArchiveCount = snap.metalFrameGraphBinaryArchiveCount;
    } else {
        stream << "\"buffers\":0,\"textures\":0,\"samplers\":0,\"renderbuffers\":0,"
                  "\"framebuffers\":0,\"vertexArrays\":0,\"shaders\":0,\"programs\":0,"
                  "\"queries\":0,\"syncs\":0,\"transformFeedbacks\":0,"
                  "\"bufferBytes\":0,\"textureBytes\":0,\"renderbufferBytes\":0";
        writeExtendedObjectStoreFields(metalInventory);
    }
    stream << "},";

    // R4 pressure observation is sampled only from the full diagnostics path.
    // Lock order is contextMutex_ -> MemoryPressureObserver::stateMutex. The
    // observer never calls Runtime/GLContext or takes contextMutex_, and the
    // dispatch event handler writes atomics only, so this cannot invert with
    // context teardown or live diagnostics.
    const auto pressureSnapshot = sampleMemoryPressure(metalInventory.pressure);
    const auto& pressureInputs = pressureSnapshot.inputs;
    const auto& pressureWatermarks = pressureSnapshot.watermarks;
    if (metalInventory.r8HeapSegmentation.enabled != 0) {
        metalInventory.r8HeapSegmentation.osPressure =
            pressureInputs.osPressure;
        metalInventory.r8HeapSegmentation.pressureState =
            pressureSnapshot.state;
        metalInventory.r8HeapSegmentation.workingSetRatioPermyriad =
            pressureSnapshot.workingSetRatioPermyriad;
        metalInventory.r8HeapSegmentation.memoryClass =
            pressureInputs.memoryClass;
        metalInventory.r8HeapSegmentation.pendingPressurePeak =
            pressureInputs.pendingPressurePeak;
        metalInventory.r8HeapSegmentation.warningEventCount =
            pressureInputs.warningEventCount;
        metalInventory.r8HeapSegmentation.criticalEventCount =
            pressureInputs.criticalEventCount;
    }

    stream << "\"metalResources\":{"
           << "\"deviceAllocatedBytes\":" << metalInventory.deviceAllocatedBytes << ","
           << "\"pressure\":{"
           << "\"currentAllocatedBytes\":"
           << pressureInputs.currentAllocatedBytes << ","
           << "\"recommendedWorkingSetBytes\":"
           << pressureInputs.recommendedWorkingSetBytes << ","
           << "\"recommendedWorkingSetAvailable\":"
           << pressureInputs.recommendedWorkingSetAvailable << ","
           << "\"workingSetRatio\":"
           << pressureSnapshot.workingSetRatio << ","
           << "\"workingSetRatioValid\":"
           << pressureSnapshot.workingSetRatioValid << ","
           << "\"workingSetRatioPermyriad\":"
           << pressureSnapshot.workingSetRatioPermyriad << ","
           << "\"osPressure\":" << pressureInputs.osPressure << ","
           << "\"state\":" << pressureSnapshot.state << ","
           << "\"softTargetPermyriad\":"
           << pressureWatermarks.softTargetPermyriad << ","
           << "\"hardTargetPermyriad\":"
           << pressureWatermarks.hardTargetPermyriad << ","
           << "\"criticalTargetPermyriad\":"
           << pressureWatermarks.criticalTargetPermyriad << ","
           << "\"softExitPermyriad\":"
           << pressureWatermarks.softExitPermyriad << ","
           << "\"hardExitPermyriad\":"
           << pressureWatermarks.hardExitPermyriad << ","
           << "\"criticalExitPermyriad\":"
           << pressureWatermarks.criticalExitPermyriad << ","
           << "\"lastPressureEvent\":"
           << pressureInputs.lastPressureEvent << ","
           << "\"lastPressureEventSequence\":"
           << pressureInputs.lastPressureEventSequence << ","
           << "\"pendingPressurePeak\":"
           << pressureInputs.pendingPressurePeak << ","
           << "\"pendingPressureEventSequence\":"
           << pressureInputs.pendingPressureEventSequence << ","
           << "\"stateTransitionCount\":"
           << pressureSnapshot.stateTransitionCount << ","
           << "\"softTransitionCount\":"
           << pressureSnapshot.softTransitionCount << ","
           << "\"hardTransitionCount\":"
           << pressureSnapshot.hardTransitionCount << ","
           << "\"criticalTransitionCount\":"
           << pressureSnapshot.criticalTransitionCount << ","
           << "\"warningEventCount\":"
           << pressureInputs.warningEventCount << ","
           << "\"criticalEventCount\":"
           << pressureInputs.criticalEventCount << ","
           << "\"trackedHostHeapBytes\":"
           << pressureInputs.trackedHostHeapBytes << ","
           << "\"trackedHostCacheBytes\":"
           << pressureInputs.trackedHostCacheBytes << ","
           << "\"processResidentBytes\":"
           << pressureInputs.processResidentBytes << ","
           << "\"processResidentAvailable\":"
           << pressureInputs.processResidentAvailable << ","
           << "\"processPhysicalFootprintBytes\":"
           << pressureInputs.processPhysicalFootprintBytes << ","
           << "\"processPhysicalFootprintAvailable\":"
           << pressureInputs.processPhysicalFootprintAvailable << ","
           << "\"processHeapBytes\":"
           << pressureInputs.processHeapBytes << ","
           << "\"processHeapAvailable\":"
           << pressureInputs.processHeapAvailable << ","
           << "\"processHeapBlocksInUse\":"
           << pressureInputs.processHeapBlocksInUse << ","
           << "\"processHeapMaxBytesInUse\":"
           << pressureInputs.processHeapMaxBytesInUse << ","
           << "\"processHeapAllocatedBytes\":"
           << pressureInputs.processHeapAllocatedBytes << ","
           << "\"processHeapMinusTrackedHostCacheBytes\":"
           << pressureInputs.processHeapMinusTrackedHostCacheBytes << ","
           << "\"processHeapAllocatedMinusTrackedHostCacheBytes\":"
           << pressureInputs.processHeapAllocatedMinusTrackedHostCacheBytes
           << ","
           << "\"processHeapAllZonesBytes\":"
           << pressureInputs.processHeapAllZonesBytes << ","
           << "\"processHeapAllZonesBlocksInUse\":"
           << pressureInputs.processHeapAllZonesBlocksInUse << ","
           << "\"processHeapAllZonesMaxBytesInUse\":"
           << pressureInputs.processHeapAllZonesMaxBytesInUse << ","
           << "\"processHeapAllZonesAllocatedBytes\":"
           << pressureInputs.processHeapAllZonesAllocatedBytes << ","
           << "\"processHeapAllZonesCount\":"
           << pressureInputs.processHeapAllZonesCount << ","
           << "\"processHeapNonDefaultZoneBytes\":"
           << pressureInputs.processHeapNonDefaultZoneBytes << ","
           << "\"processHeapNonDefaultZoneBlocksInUse\":"
           << pressureInputs.processHeapNonDefaultZoneBlocksInUse << ","
           << "\"processHeapNonDefaultZoneAllocatedBytes\":"
           << pressureInputs.processHeapNonDefaultZoneAllocatedBytes << ","
           << "\"processMachPortsEnabled\":"
           << pressureInputs.processMachPortsEnabled << ","
           << "\"processMachPortsAvailable\":"
           << pressureInputs.processMachPortsAvailable << ","
           << "\"processMachPortSampleKernReturn\":"
           << pressureInputs.processMachPortSampleKernReturn << ","
           << "\"processMachPortNames\":"
           << pressureInputs.processMachPortNames << ","
           << "\"processMachPortTypeNames\":"
           << pressureInputs.processMachPortTypeNames << ","
           << "\"processMachPortTypeCountMismatch\":"
           << pressureInputs.processMachPortTypeCountMismatch << ","
           << "\"processMachPortSendNames\":"
           << pressureInputs.processMachPortSendNames << ","
           << "\"processMachPortReceiveNames\":"
           << pressureInputs.processMachPortReceiveNames << ","
           << "\"processMachPortSendOnceNames\":"
           << pressureInputs.processMachPortSendOnceNames << ","
           << "\"processMachPortPortSetNames\":"
           << pressureInputs.processMachPortPortSetNames << ","
           << "\"processMachPortDeadNameNames\":"
           << pressureInputs.processMachPortDeadNameNames << ","
           << "\"processMachPortDnRequestNames\":"
           << pressureInputs.processMachPortDnRequestNames << ","
           << "\"processMachPortSpRequestNames\":"
           << pressureInputs.processMachPortSpRequestNames << ","
           << "\"processMachPortSpRequestDelayedNames\":"
           << pressureInputs.processMachPortSpRequestDelayedNames << ","
           << "\"processMachPortGuardedNames\":"
           << pressureInputs.processMachPortGuardedNames << ","
           << "\"processMachPortImmovableReceiveNames\":"
           << pressureInputs.processMachPortImmovableReceiveNames << ","
           << "\"processMachPortUnknownTypeNames\":"
           << pressureInputs.processMachPortUnknownTypeNames << ","
           << "\"processMachPortUnknownTypeMask\":"
           << pressureInputs.processMachPortUnknownTypeMask << ","
           << "\"memoryClass\":" << pressureInputs.memoryClass << ","
           << "\"cbPressureReserveSlots\":"
           << pressureInputs.cbPressureReserveSlots << ","
           << "\"cbPressureSoftCapSlots\":"
           << pressureInputs.cbPressureSoftCapSlots << ","
           << "\"cbPressureFlushCount\":"
           << pressureInputs.cbPressureFlushCount << ","
           << "\"cbCurrentInFlight\":"
           << pressureInputs.cbCurrentInFlight << ","
           << "\"cbInFlightBound\":"
           << pressureInputs.cbInFlightBound << "},";
    stream << "\"mallocZones\":{"
           << "\"limit\":" << metalInventory.mallocZoneLimit << ","
           << "\"rows\":" << metalInventory.mallocZoneRows << ","
           << "\"truncated\":" << metalInventory.mallocZonesTruncated
           << ",\"zones\":[";
    for (std::size_t i = 0; i < metalInventory.topMallocZones.size(); ++i) {
        if (i != 0) {
            stream << ",";
        }
        const auto& zone = metalInventory.topMallocZones[i];
        stream << "{"
               << "\"name\":\"" << jsonEscape(zone.name) << "\","
               << "\"bytesInUse\":" << zone.bytesInUse << ","
               << "\"blocksInUse\":" << zone.blocksInUse << ","
               << "\"maxBytesInUse\":" << zone.maxBytesInUse << ","
               << "\"allocatedBytes\":" << zone.allocatedBytes << ","
               << "\"isDefaultZone\":" << zone.isDefaultZone
               << "}";
    }
    stream << "]},";
    const double pacingInterPresentGapUsMean =
        metalInventory.pacingFrames > 0
            ? metalInventory.pacingFrameTimeUsTotal /
                  static_cast<double>(metalInventory.pacingFrames)
            : 0.0;
    stream << "\"pacing\":{"
           << "\"frames\":" << metalInventory.pacingFrames << ","
           << "\"frameTimeUsTotal\":"
           << metalInventory.pacingFrameTimeUsTotal << ","
           << "\"frameTimeUsSquaredTotal\":"
           << metalInventory.pacingFrameTimeUsSquaredTotal << ","
           << "\"frameTimeUsMax\":"
           << metalInventory.pacingFrameTimeUsMax << ","
           << "\"interPresentGapUsMean\":"
           << pacingInterPresentGapUsMean << ","
           << "\"interPresentGapUsStdDev\":"
           << metalInventory.pacingInterPresentGapUsStdDev << ","
           << "\"interPresentGapUsCoV\":"
           << metalInventory.pacingInterPresentGapUsCoV << ","
           << "\"hitch25\":" << metalInventory.pacingHitch25 << ","
           << "\"hitch50\":" << metalInventory.pacingHitch50 << ","
           << "\"hitch100\":" << metalInventory.pacingHitch100 << ","
           << "\"drawableWaitUs\":"
           << metalInventory.pacingDrawableWaitUs << ","
           << "\"drawableWaitCount\":"
           << metalInventory.pacingDrawableWaitCount
           << "},";
    auto emitCommandReasonCounts = [&](const char* name,
                                       const auto& counts) {
        stream << "\"" << name << "\":[";
        bool firstRow = true;
        for (std::size_t i = 0;
             i < static_cast<std::size_t>(AppGLCommandReason::Count);
             ++i) {
            const std::uint64_t count = counts[i];
            if (count == 0) {
                continue;
            }
            if (!firstRow) {
                stream << ",";
            }
            firstRow = false;
            const auto reason = static_cast<AppGLCommandReason>(i);
            const auto& record = appGLCommandReasonRecord(reason);
            stream << "{"
                   << "\"reason\":\"" << record.name << "\","
                   << "\"submitMode\":\""
                   << appGLSubmitModeName(record.submitMode) << "\","
                   << "\"dependencyClass\":\""
                   << appGLDependencyClassName(record.dependencyClass) << "\","
                   << "\"count\":" << count
                   << "}";
        }
        stream << "]";
    };

    stream << "\"commandBuffers\":{"
           << "\"submittedCommandBuffers\":"
           << metalInventory.commandBuffers.submittedCommandBuffers << ","
           << "\"commandBuffersCommitted\":"
           << metalInventory.commandBuffers.submittedCommandBuffers << ","
           << "\"completedCommandBuffers\":"
           << metalInventory.commandBuffers.completedCommandBuffers << ",";
    emitCommandReasonCounts(
        "allocatedByReason",
        metalInventory.commandBuffers.allocatedByReason);
    stream << ",";
    emitCommandReasonCounts(
        "submittedByReason",
        metalInventory.commandBuffers.submittedByReason);
    stream << ",";
    emitCommandReasonCounts(
        "completedByReason",
        metalInventory.commandBuffers.completedByReason);
    stream << ","
           << "\"currentInFlight\":"
           << metalInventory.commandBuffers.currentInFlight << ","
           << "\"peakInFlight\":"
           << metalInventory.commandBuffers.peakInFlight << ","
           << "\"inFlightBound\":"
           << metalInventory.commandBuffers.inFlightBound << ","
           << "\"drainAllCalls\":"
           << metalInventory.commandBuffers.drainAllCalls << ","
           << "\"drainAllWaitUsTotal\":"
           << metalInventory.commandBuffers.drainAllWaitUsTotal << ","
           << "\"inFlightTokenWaitCount\":"
           << metalInventory.commandBuffers.inFlightTokenWaitCount << ","
           << "\"inFlightTokenWaitUsTotal\":"
           << metalInventory.commandBuffers.inFlightTokenWaitUsTotal << ","
           << "\"ringSlotWaitCount\":"
           << metalInventory.commandBuffers.ringSlotWaitCount << ","
           << "\"ringSlotWaitUsTotal\":"
           << metalInventory.commandBuffers.ringSlotWaitUsTotal << ","
           << "\"completionWaitCount\":"
           << metalInventory.commandBuffers.completionWaitCount << ","
           << "\"completionWaitUsTotal\":"
           << metalInventory.commandBuffers.completionWaitUsTotal << ","
           << "\"plainCommandBufferAllocations\":"
           << metalInventory.commandBuffers.plainCommandBufferAllocations << ","
           << "\"autoreleaseDrainedCommandBufferAllocations\":"
           << metalInventory.commandBuffers
                  .autoreleaseDrainedCommandBufferAllocations << ","
           << "\"retainedObjectsAdopted\":"
           << metalInventory.commandBuffers.retainedObjectsAdopted << ","
           << "\"retainedObjectsReleased\":"
           << metalInventory.commandBuffers.retainedObjectsReleased << ","
           << "\"retainedObjectsLive\":"
           << metalInventory.commandBuffers.retainedObjectsLive << ","
           << "\"retainedObjectsPeakLive\":"
           << metalInventory.commandBuffers.retainedObjectsPeakLive << ","
           << "\"retainedObjectApproxBytesAdopted\":"
           << metalInventory.commandBuffers.retainedObjectApproxBytesAdopted
           << ","
           << "\"retainedObjectApproxBytesReleased\":"
           << metalInventory.commandBuffers.retainedObjectApproxBytesReleased
           << ","
           << "\"retainedObjectApproxBytesLive\":"
           << metalInventory.commandBuffers.retainedObjectApproxBytesLive
           << ","
           << "\"retainedObjectApproxBytesPeakLive\":"
           << metalInventory.commandBuffers.retainedObjectApproxBytesPeakLive
           << ","
           << "\"retainedCommandBuffersLive\":"
           << metalInventory.commandBuffers.retainedCommandBuffersLive << ","
           << "\"retainedCommandBuffersPeakLive\":"
           << metalInventory.commandBuffers.retainedCommandBuffersPeakLive
           << ","
           << "\"retainedCommandBuffersReleased\":"
           << metalInventory.commandBuffers.retainedCommandBuffersReleased
           << ","
           << "\"retainedReleaseCalls\":"
           << metalInventory.commandBuffers.retainedReleaseCalls << ","
           << "\"retainedReleaseObjectMaxCount\":"
           << metalInventory.commandBuffers.retainedReleaseObjectMaxCount
           << ","
           << "\"retainedReleaseObjectMaxBytes\":"
           << metalInventory.commandBuffers.retainedReleaseObjectMaxBytes
           << "},"
           << "\"buffers\":" << metalInventory.bufferCount << ","
           << "\"bufferBytes\":" << metalInventory.bufferBytes << ","
           << "\"textures\":" << metalInventory.textureCount << ","
           << "\"textureBytes\":" << metalInventory.textureBytes << ","
           << "\"genericTextures\":" << metalInventory.genericTextureCount << ","
           << "\"genericTextureBytes\":" << metalInventory.genericTextureBytes << ","
           << "\"renderbufferTextures\":" << metalInventory.renderbufferTextureCount << ","
           << "\"renderbufferTextureBytes\":" << metalInventory.renderbufferTextureBytes << ","
           << "\"textureViews\":" << metalInventory.textureViewCount << ","
           << "\"textureViewBytes\":" << metalInventory.textureViewBytes << ","
           << "\"samplers\":" << metalInventory.samplerCount << ","
           << "\"renderPipelines\":" << metalInventory.renderPipelineCount << ","
           << "\"computePipelines\":" << metalInventory.computePipelineCount << ","
           << "\"functions\":" << metalInventory.functionCount << ","
           << "\"libraryCacheEntries\":" << metalInventory.libraryCacheEntries << ","
           << "\"mslLibraryCacheSourceBytes\":"
           << metalInventory.mslLibraryCacheSourceBytes << ","
           << "\"mslLibraryCacheSourceKeyBytes\":"
           << metalInventory.mslLibraryCacheSourceKeyBytes << ","
           << "\"mslLibraryCompileTransientSourceBytes\":"
           << metalInventory.mslLibraryCompileTransientSourceBytes << ","
           << "\"mslLibraryCacheHits\":"
           << metalInventory.mslLibraryCacheHits << ","
           << "\"mslLibraryCacheMisses\":"
           << metalInventory.mslLibraryCacheMisses << ","
           << "\"mslLibrarySourceNSStringCreations\":"
           << metalInventory.mslLibrarySourceNSStringCreations << ","
           << "\"fp64SidecarBuffers\":" << metalInventory.fp64SidecarBuffers << ","
           << "\"fp64Sidecars\":" << metalInventory.fp64Sidecars << ","
           << "\"fp64SidecarCpuBytes\":" << metalInventory.fp64SidecarCpuBytes << ","
           << "\"fp64SidecarMetalBuffers\":"
           << metalInventory.fp64SidecarMetalBuffers << ","
           << "\"fp64SidecarMetalBufferBytes\":"
           << metalInventory.fp64SidecarMetalBufferBytes << ","
           << "\"fp64SidecarMaxGeneration\":"
           << metalInventory.fp64SidecarMaxGeneration << ","
           << "\"textureBufferExpansionBuffers\":"
           << metalInventory.textureBufferExpansionMetalBuffers << ","
           << "\"textureBufferExpansionBufferBytes\":"
           << metalInventory.textureBufferExpansionMetalBufferBytes << ","
           << "\"imageAtomicSidecarBuffers\":"
           << metalInventory.imageAtomicSidecarMetalBuffers << ","
           << "\"imageAtomicSidecarBufferBytes\":"
           << metalInventory.imageAtomicSidecarMetalBufferBytes << ","
           << "\"sparseTextureHeaps\":" << metalInventory.sparseTextureHeaps << ","
           << "\"sparseTextureHeapBytes\":"
           << metalInventory.sparseTextureHeapBytes << ","
           << "\"sparseTextureCommittedRegions\":"
           << metalInventory.sparseTextureCommittedRegions << ","
           << "\"sparseStorageImageSidecars\":"
           << metalInventory.sparseStorageImageSidecars << ","
           << "\"sparseStorageImageSidecarBytes\":"
           << metalInventory.sparseStorageImageSidecarBytes << ","
           << "\"multisampleStorageImageSidecars\":"
           << metalInventory.multisampleStorageImageSidecars << ","
           << "\"multisampleStorageImageSidecarBytes\":"
           << metalInventory.multisampleStorageImageSidecarBytes << ","
           << "\"frameGraph\":{"
           << "\"buffers\":" << metalInventory.frameGraphBufferCount << ","
           << "\"bufferBytes\":" << metalInventory.frameGraphBufferBytes << ","
           << "\"textures\":" << metalInventory.frameGraphTextureCount << ","
           << "\"textureBytes\":" << metalInventory.frameGraphTextureBytes << ","
           << "\"drawables\":" << metalInventory.frameGraphDrawableCount << ","
           << "\"drawableTextureBytes\":" << metalInventory.frameGraphDrawableTextureBytes << ","
           << "\"drawableAcquireCalls\":"
           << metalInventory.frameGraphDrawableAcquireCalls << ","
           << "\"drawableAcquireHits\":"
           << metalInventory.frameGraphDrawableAcquireHits << ","
           << "\"drawableAcquireSuccesses\":"
           << metalInventory.frameGraphDrawableAcquireSuccesses << ","
           << "\"drawableAcquireFailures\":"
           << metalInventory.frameGraphDrawableAcquireFailures << ","
           << "\"drawablePresentCalls\":"
           << metalInventory.frameGraphDrawablePresentCalls << ","
           << "\"presentCalls\":"
           << metalInventory.frameGraphPresentCalls << ","
           << "\"fboClearsDeferred\":"
           << metalInventory.frameGraphFboClearsDeferred << ","
           << "\"fboClearsFolded\":"
           << metalInventory.frameGraphFboClearsFolded << ","
           << "\"fboClearsMaterialized\":"
           << metalInventory.frameGraphFboClearsMaterialized << ","
           << "\"fboClearsCoalesced\":"
           << metalInventory.frameGraphFboClearsCoalesced << ","
           << "\"encoderOpensFboDraw\":"
           << metalInventory.frameGraphEncoderOpensFboDraw << ","
           << "\"encoderOpensDefaultFb\":"
           << metalInventory.frameGraphEncoderOpensDefaultFb << ","
           << "\"encoderClosesFboTargetChange\":"
           << metalInventory.frameGraphEncoderClosesFboTargetChange << ","
           << "\"encoderClosesShadingRateChange\":"
           << metalInventory.frameGraphEncoderClosesShadingRateChange << ","
           << "\"encoderClosesViewportRequestInvalidate\":"
           << metalInventory.frameGraphEncoderClosesViewportRequestInvalidate << ","
           << "\"encoderClosesReadback\":"
           << metalInventory.frameGraphEncoderClosesReadback << ","
           << "\"encoderClosesCommandBufferCommit\":"
           << metalInventory.frameGraphEncoderClosesCommandBufferCommit << ","
           << "\"encoderClosesClear\":"
           << metalInventory.frameGraphEncoderClosesClear << ","
           << "\"encoderClosesFboDrawTail\":"
           << metalInventory.frameGraphEncoderClosesFboDrawTail << ","
           << "\"prepMemoHits\":"
           << metalInventory.prepMemoHits << ","
           << "\"prepMemoPlanKeyReuses\":"
           << metalInventory.prepMemoPlanKeyReuses << ","
           << "\"prepMemoBustsByDomain\":["
           << metalInventory.prepMemoBustsByDomain[0] << ","
           << metalInventory.prepMemoBustsByDomain[1] << ","
           << metalInventory.prepMemoBustsByDomain[2] << ","
           << metalInventory.prepMemoBustsByDomain[3] << ","
           << metalInventory.prepMemoBustsByDomain[4] << ","
           << metalInventory.prepMemoBustsByDomain[5] << "],"
           << "\"prepMemoMisses\":"
           << metalInventory.prepMemoMisses << ","
           << "\"samplerResolveCache\":["
           << metalInventory.samplerResolveCacheHits << ","
           << metalInventory.samplerResolveCacheMisses << ","
           << metalInventory.samplerResolveCacheBusts << ","
           << metalInventory.samplerResolveCacheBypasses << "],"
           << "\"defaultUniformGenerationBindCache\":{"
           << "\"capacityPerStage\":"
           << metalInventory.defaultUniformGenerationBindCacheCapacity
           << ",\"lookups\":"
           << metalInventory.defaultUniformGenerationBindCacheLookups
           << ",\"hits\":"
           << metalInventory.defaultUniformGenerationBindCacheHits
           << ",\"activeHits\":"
           << metalInventory.defaultUniformGenerationBindCacheActiveHits
           << ",\"rebinds\":"
           << metalInventory.defaultUniformGenerationBindCacheRebinds
           << ",\"misses\":"
           << metalInventory.defaultUniformGenerationBindCacheMisses
           << ",\"stores\":"
           << metalInventory.defaultUniformGenerationBindCacheStores
           << ",\"evictions\":"
           << metalInventory.defaultUniformGenerationBindCacheEvictions
           << ",\"liveEntries\":"
           << metalInventory.defaultUniformGenerationBindCacheLiveEntries
           << ",\"peakEntries\":"
           << metalInventory.defaultUniformGenerationBindCachePeakEntries
           << ",\"activeInvalidations\":"
           << metalInventory.defaultUniformGenerationBindCacheActiveInvalidations
           << ",\"resetInvalidations\":"
           << metalInventory.defaultUniformGenerationBindCacheResetInvalidations
           << ",\"resetInvalidatedEntries\":"
           << metalInventory.defaultUniformGenerationBindCacheResetInvalidatedEntries
           << ",\"obs\":{"
           << "\"draws\":"
           << metalInventory.defaultUniformGenerationBindCacheObsDraws
           << ",\"bind_skip_hits\":"
           << metalInventory.defaultUniformGenerationBindCacheObsBindSkipHits
           << ",\"generation_hits\":"
           << metalInventory.defaultUniformGenerationBindCacheObsGenerationHits
           << ",\"hash_free_rebind_hits\":"
           << metalInventory.defaultUniformGenerationBindCacheObsHashFreeRebindHits
           << ",\"misses\":"
           << metalInventory.defaultUniformGenerationBindCacheObsMisses
           << ",\"hashes_skipped_on_miss\":"
           << metalInventory.defaultUniformGenerationBindCacheObsHashesSkippedOnMiss
           << ",\"hashes_run\":"
           << metalInventory.defaultUniformGenerationBindCacheObsHashesRun
           << "}"
           << "},"
           << "\"orderedTextureUploads\":"
           << metalInventory.orderedTextureUploads << ","
           << "\"prepMemoBusts\":"
           << metalInventory.prepMemoBusts << ","
           << "\"shadowClearsDeferred\":"
           << metalInventory.shadowClearsDeferred << ","
           << "\"shadowClearsCoalesced\":"
           << metalInventory.shadowClearsCoalesced << ","
           << "\"shadowClearsMaterialized\":"
           << metalInventory.shadowClearsMaterialized << ","
           << "\"shadowClearMaterializeBytes\":"
           << metalInventory.shadowClearMaterializeBytes << ","
           << "\"bufferRenames\":"
           << metalInventory.bufferRenames << ","
           << "\"bufferRenameBytes\":"
           << metalInventory.bufferRenameBytes << ","
           << "\"bufferRenameSkips\":"
           << metalInventory.bufferRenameSkips << ","
           << "\"bufferRespecifyInPlace\":"
           << metalInventory.bufferRespecifyInPlace << ","
           << "\"bufferRespecifyInPlaceBytes\":"
           << metalInventory.bufferRespecifyInPlaceBytes << ","
           << "\"bufferRespecifyReallocations\":"
           << metalInventory.bufferRespecifyReallocations << ","
           << "\"bufferRespecifyReallocationBytes\":"
           << metalInventory.bufferRespecifyReallocationBytes << ","
           << "\"bufferRespecifyFlushes\":"
           << metalInventory.bufferRespecifyFlushes << ","
           << "\"translatedDrawEncodeCalls\":"
           << metalInventory.frameGraphTranslatedDrawEncodeCalls << ","
           << "\"passDescriptorBuilds\":"
           << metalInventory.frameGraphPassDescriptorBuilds << ","
           << "\"passDescriptorBuildUsTotal\":"
           << metalInventory.frameGraphPassDescriptorBuildUsTotal << ","
           << "\"fboPassContinuations\":"
           << metalInventory.frameGraphFboPassContinuations << ","
           << "\"fboPassSignatureMisses\":"
           << metalInventory.frameGraphFboPassSignatureMisses << ","
           << "\"presentFromFlushCalls\":"
           << metalInventory.frameGraphPresentFromFlushCalls << ","
           << "\"presentFromSwapBuffersCalls\":"
           << metalInventory.frameGraphPresentFromSwapBuffersCalls << ","
           << "\"presentInternalCalls\":"
           << metalInventory.frameGraphPresentInternalCalls << ","
           << "\"presentPendingTrueCalls\":"
           << metalInventory.frameGraphPresentPendingTrueCalls << ","
           << "\"presentPendingFalseCalls\":"
           << metalInventory.frameGraphPresentPendingFalseCalls << ","
           << "\"presentCommandBufferPresentCalls\":"
           << metalInventory.frameGraphPresentCommandBufferPresentCalls << ","
           << "\"presentCommandBufferNilCalls\":"
           << metalInventory.frameGraphPresentCommandBufferNilCalls << ","
           << "\"commandBuffersCommitted\":"
           << metalInventory.frameGraphCommandBuffersCommitted << ","
           << "\"presentNoWorkReturns\":"
           << metalInventory.frameGraphPresentNoWorkReturns << ","
           << "\"presentCommitAttempts\":"
           << metalInventory.frameGraphPresentCommitAttempts << ","
           << "\"presentCommitSuccesses\":"
           << metalInventory.frameGraphPresentCommitSuccesses << ","
           << "\"presentCommitFailures\":"
           << metalInventory.frameGraphPresentCommitFailures << ","
           << "\"drawableNilAfterPresent\":"
           << metalInventory.frameGraphDrawableNilAfterPresent << ","
           << "\"drawableResizeCalls\":"
           << metalInventory.frameGraphDrawableResizeCalls << ","
           << "\"drawableResizeNoops\":"
           << metalInventory.frameGraphDrawableResizeNoops << ","
           << "\"drawableResizeGrowOnlySkips\":"
           << metalInventory.frameGraphDrawableResizeGrowOnlySkips << ","
           << "\"drawableResizeDepthTextureReleases\":"
           << metalInventory.frameGraphDrawableResizeDepthTextureReleases
           << ","
           << "\"drawableResizeOffscreenTextureReleases\":"
           << metalInventory.frameGraphDrawableResizeOffscreenTextureReleases
           << ","
           << "\"drawableResizeLastRequestedWidth\":"
           << metalInventory.frameGraphDrawableResizeLastRequestedWidth
           << ","
           << "\"drawableResizeLastRequestedHeight\":"
           << metalInventory.frameGraphDrawableResizeLastRequestedHeight
           << ","
           << "\"drawableResizeLastEffectiveWidth\":"
           << metalInventory.frameGraphDrawableResizeLastEffectiveWidth
           << ","
           << "\"drawableResizeLastEffectiveHeight\":"
           << metalInventory.frameGraphDrawableResizeLastEffectiveHeight
           << ","
           << "\"drawableRetainCalls\":"
           << metalInventory.frameGraphDrawableRetainCalls << ","
           << "\"drawableReleaseCalls\":"
           << metalInventory.frameGraphDrawableReleaseCalls << ","
           << "\"drawableLiveRetains\":"
           << metalInventory.frameGraphDrawableLiveRetains << ","
           << "\"drawablePeakLiveRetains\":"
           << metalInventory.frameGraphDrawablePeakLiveRetains << ","
           << "\"renderEncoderOpenCalls\":"
           << metalInventory.frameGraphRenderEncoderOpenCalls << ","
           << "\"renderEncoderReleaseCalls\":"
           << metalInventory.frameGraphRenderEncoderReleaseCalls << ","
           << "\"renderEncoderLiveRetains\":"
           << metalInventory.frameGraphRenderEncoderLiveRetains << ","
           << "\"renderEncoderPeakLiveRetains\":"
           << metalInventory.frameGraphRenderEncoderPeakLiveRetains << ","
           << "\"currentDrawablePresent\":"
           << metalInventory.frameGraphCurrentDrawablePresent << ","
           << "\"currentDrawableTextureBytes\":"
           << metalInventory.frameGraphCurrentDrawableTextureBytes << ","
           << "\"currentDrawableWidth\":"
           << metalInventory.frameGraphCurrentDrawableWidth << ","
           << "\"currentDrawableHeight\":"
           << metalInventory.frameGraphCurrentDrawableHeight << ","
           << "\"currentDrawablePixelFormat\":"
           << metalInventory.frameGraphCurrentDrawablePixelFormat << ","
           << "\"currentDrawableStorageMode\":"
           << metalInventory.frameGraphCurrentDrawableStorageMode << ","
           << "\"currentDrawableUsage\":"
           << metalInventory.frameGraphCurrentDrawableUsage << ","
           << "\"currentDrawableSampleCount\":"
           << metalInventory.frameGraphCurrentDrawableSampleCount << ","
           << "\"observedDrawableTextures\":"
           << metalInventory.frameGraphObservedDrawableTextures << ","
           << "\"observedDrawableTexturePeak\":"
           << metalInventory.frameGraphObservedDrawableTexturePeak << ","
           << "\"observedDrawableTextureBytes\":"
           << metalInventory.frameGraphObservedDrawableTextureBytes << ","
           << "\"observedDrawableTextureBytesPeak\":"
           << metalInventory.frameGraphObservedDrawableTextureBytesPeak << ","
           << "\"observedDrawableTextureLimit\":"
           << metalInventory.frameGraphObservedDrawableTextureLimit << ","
           << "\"observedDrawableTextureTruncated\":"
           << metalInventory.frameGraphObservedDrawableTextureTruncated << ","
           << "\"layerDrawableWidth\":"
           << metalInventory.frameGraphLayerDrawableWidth << ","
           << "\"layerDrawableHeight\":"
           << metalInventory.frameGraphLayerDrawableHeight << ","
           << "\"layerPixelFormat\":"
           << metalInventory.frameGraphLayerPixelFormat << ","
           << "\"layerFramebufferOnly\":"
           << metalInventory.frameGraphLayerFramebufferOnly << ","
           << "\"layerMaximumDrawableCount\":"
           << metalInventory.frameGraphLayerMaximumDrawableCount << ","
           << "\"layerMaximumDrawableCountAvailable\":"
           << metalInventory.frameGraphLayerMaximumDrawableCountAvailable << ","
           << "\"layerDisplaySyncEnabled\":"
           << metalInventory.frameGraphLayerDisplaySyncEnabled << ","
           << "\"layerDisplaySyncEnabledAvailable\":"
           << metalInventory.frameGraphLayerDisplaySyncEnabledAvailable << ","
           << "\"depthStencilTextureBytes\":"
           << metalInventory.frameGraphDepthStencilTextureBytes << ","
           << "\"depthStencilTextureWidth\":"
           << metalInventory.frameGraphDepthStencilTextureWidth << ","
           << "\"depthStencilTextureHeight\":"
           << metalInventory.frameGraphDepthStencilTextureHeight << ","
           << "\"depthStencilTextureSampleCount\":"
           << metalInventory.frameGraphDepthStencilTextureSampleCount << ","
           << "\"depthStencilTexturePixelFormat\":"
           << metalInventory.frameGraphDepthStencilTexturePixelFormat << ","
           << "\"depthStencilRebuilds\":"
           << metalInventory.frameGraphDepthStencilRebuilds << ","
           << "\"depthStencilReleases\":"
           << metalInventory.frameGraphDepthStencilReleases << ","
           << "\"depthStencilAllocatedBytes\":"
           << metalInventory.frameGraphDepthStencilAllocatedBytes << ","
           << "\"depthStencilRebuildsFromEnsure\":"
           << metalInventory.frameGraphDepthStencilRebuildsFromEnsure << ","
           << "\"depthStencilRebuildsFromColorSizeMismatch\":"
           << metalInventory.frameGraphDepthStencilRebuildsFromColorSizeMismatch
           << ","
           << "\"depthStencilRebuildsFromSampleMismatch\":"
           << metalInventory.frameGraphDepthStencilRebuildsFromSampleMismatch
           << ","
           << "\"offscreenColorTextureBytes\":"
           << metalInventory.frameGraphOffscreenColorTextureBytes << ","
           << "\"offscreenColorTextureWidth\":"
           << metalInventory.frameGraphOffscreenColorTextureWidth << ","
           << "\"offscreenColorTextureHeight\":"
           << metalInventory.frameGraphOffscreenColorTextureHeight << ","
           << "\"offscreenColorTextureSampleCount\":"
           << metalInventory.frameGraphOffscreenColorTextureSampleCount << ","
           << "\"offscreenColorTexturePixelFormat\":"
           << metalInventory.frameGraphOffscreenColorTexturePixelFormat << ","
           << "\"offscreenColorRebuilds\":"
           << metalInventory.frameGraphOffscreenColorRebuilds << ","
           << "\"offscreenColorReleases\":"
           << metalInventory.frameGraphOffscreenColorReleases << ","
           << "\"offscreenColorAllocatedBytes\":"
           << metalInventory.frameGraphOffscreenColorAllocatedBytes << ","
           << "\"defaultMsaaColorTextureBytes\":"
           << metalInventory.frameGraphDefaultMsaaColorTextureBytes << ","
           << "\"defaultMsaaColorTextureWidth\":"
           << metalInventory.frameGraphDefaultMsaaColorTextureWidth << ","
           << "\"defaultMsaaColorTextureHeight\":"
           << metalInventory.frameGraphDefaultMsaaColorTextureHeight << ","
           << "\"defaultMsaaColorTextureSampleCount\":"
           << metalInventory.frameGraphDefaultMsaaColorTextureSampleCount << ","
           << "\"defaultMsaaColorTexturePixelFormat\":"
           << metalInventory.frameGraphDefaultMsaaColorTexturePixelFormat << ","
           << "\"defaultMsaaColorRebuilds\":"
           << metalInventory.frameGraphDefaultMsaaColorRebuilds << ","
           << "\"defaultMsaaColorReleases\":"
           << metalInventory.frameGraphDefaultMsaaColorReleases << ","
           << "\"defaultMsaaColorAllocatedBytes\":"
           << metalInventory.frameGraphDefaultMsaaColorAllocatedBytes << ","
           << "\"defaultMsaaDepthStencilTextureBytes\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilTextureBytes << ","
           << "\"defaultMsaaDepthStencilTextureWidth\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilTextureWidth << ","
           << "\"defaultMsaaDepthStencilTextureHeight\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilTextureHeight << ","
           << "\"defaultMsaaDepthStencilTextureSampleCount\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilTextureSampleCount << ","
           << "\"defaultMsaaDepthStencilTexturePixelFormat\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilTexturePixelFormat << ","
           << "\"defaultMsaaDepthStencilRebuilds\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilRebuilds << ","
           << "\"defaultMsaaDepthStencilReleases\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilReleases << ","
           << "\"defaultMsaaDepthStencilAllocatedBytes\":"
           << metalInventory.frameGraphDefaultMsaaDepthStencilAllocatedBytes << ","
           << "\"defaultMsaaColorResolveDirty\":"
           << metalInventory.frameGraphDefaultMsaaColorResolveDirty << ","
           << "\"dummyColorTextureAllocations\":"
           << metalInventory.frameGraphDummyColorTextureAllocations << ","
           << "\"dummyColorTextureAllocatedBytes\":"
           << metalInventory.frameGraphDummyColorTextureAllocatedBytes << ","
           << "\"dummyColorTextureCacheHits\":"
           << metalInventory.frameGraphDummyColorTextureCacheHits << ","
           << "\"dummyColorTextureCacheTextures\":"
           << metalInventory.frameGraphDummyColorTextureCacheTextures << ","
           << "\"dummyColorTextureCacheBytes\":"
           << metalInventory.frameGraphDummyColorTextureCacheBytes << ","
           << "\"samplers\":" << metalInventory.frameGraphSamplerCount << ","
           << "\"renderPipelines\":" << metalInventory.frameGraphRenderPipelineCount << ","
           << "\"computePipelines\":" << metalInventory.frameGraphComputePipelineCount << ","
           << "\"functions\":" << metalInventory.frameGraphFunctionCount << ","
           << "\"libraries\":" << metalInventory.frameGraphLibraryCount << ","
           << "\"depthStencilStates\":" << metalInventory.frameGraphDepthStencilStateCount << ","
           << "\"binaryArchives\":" << metalInventory.frameGraphBinaryArchiveCount << ","
           << "\"ringBuffers\":" << metalInventory.frameGraphRingBufferCount << ","
           << "\"ringBufferBytes\":" << metalInventory.frameGraphRingBufferBytes << ","
           << "\"ringFallbackAllocations\":"
           << metalInventory.frameGraphRingFallbackAllocations << ","
           << "\"ringFallbackBytes\":"
           << metalInventory.frameGraphRingFallbackBytes << ","
           << "\"ringFallbackMaxBytes\":"
           << metalInventory.frameGraphRingFallbackMaxBytes
           << "},";
    stream << "\"residency\":{"
           << "\"records\":" << metalInventory.residency.records << ","
           << "\"retainedBytes\":" << metalInventory.residency.retainedBytes
           << ","
           << "\"metalBytes\":" << metalInventory.residency.metalBytes << ","
           << "\"hostBytes\":" << metalInventory.residency.hostBytes << ","
           << "\"authoritativeRecords\":"
           << metalInventory.residency.authoritativeRecords << ","
           << "\"authoritativeBytes\":"
           << metalInventory.residency.authoritativeBytes << ","
           << "\"reconstructableRecords\":"
           << metalInventory.residency.reconstructableRecords << ","
           << "\"reconstructableBytes\":"
           << metalInventory.residency.reconstructableBytes << ","
           << "\"transientRecords\":"
           << metalInventory.residency.transientRecords << ","
           << "\"transientBytes\":" << metalInventory.residency.transientBytes
           << ","
           << "\"sparseSpecialRecords\":"
           << metalInventory.residency.sparseSpecialRecords << ","
           << "\"sparseSpecialBytes\":"
           << metalInventory.residency.sparseSpecialBytes << ","
           << "\"unknownRecords\":"
           << metalInventory.residency.unknownRecords << ","
           << "\"unknownBytes\":" << metalInventory.residency.unknownBytes
           << ","
           << "\"hostRecords\":" << metalInventory.residency.hostRecords
           << ","
           << "\"metalDeviceRecords\":"
           << metalInventory.residency.metalDeviceRecords << ","
           << "\"frameGraphRecords\":"
           << metalInventory.residency.frameGraphRecords << ","
           << "\"cacheRecords\":" << metalInventory.residency.cacheRecords
           << ","
           << "\"sidecarRecords\":"
           << metalInventory.residency.sidecarRecords << ","
           << "\"sparseRecords\":" << metalInventory.residency.sparseRecords
           << "},";
    stream << "\"r5DryRun\":{"
           << "\"dryRunPasses\":" << metalInventory.r5DryRun.dryRunPasses
           << ","
           << "\"recordsSeen\":" << metalInventory.r5DryRun.recordsSeen << ","
           << "\"reconstructableRecords\":"
           << metalInventory.r5DryRun.reconstructableRecords << ","
           << "\"reconstructableBytes\":"
           << metalInventory.r5DryRun.reconstructableBytes << ","
           << "\"authoritativeRecords\":"
           << metalInventory.r5DryRun.authoritativeRecords << ","
           << "\"authoritativeBytes\":"
           << metalInventory.r5DryRun.authoritativeBytes << ","
           << "\"unknownKindRecords\":"
           << metalInventory.r5DryRun.unknownKindRecords << ","
           << "\"unknownKindBytes\":"
           << metalInventory.r5DryRun.unknownKindBytes << ","
           << "\"unknownAuthorityRecords\":"
           << metalInventory.r5DryRun.unknownAuthorityRecords << ","
           << "\"unknownAuthorityBytes\":"
           << metalInventory.r5DryRun.unknownAuthorityBytes << ","
           << "\"transientExcludedRecords\":"
           << metalInventory.r5DryRun.transientExcludedRecords << ","
           << "\"transientExcludedBytes\":"
           << metalInventory.r5DryRun.transientExcludedBytes << ","
           << "\"sparseExcludedRecords\":"
           << metalInventory.r5DryRun.sparseExcludedRecords << ","
           << "\"sparseExcludedBytes\":"
           << metalInventory.r5DryRun.sparseExcludedBytes << ","
           << "\"candidateRecords\":"
           << metalInventory.r5DryRun.candidateRecords << ","
           << "\"candidateBytes\":"
           << metalInventory.r5DryRun.candidateBytes << ","
           << "\"candidateHostBytes\":"
           << metalInventory.r5DryRun.candidateHostBytes << ","
           << "\"candidateMetalBytes\":"
           << metalInventory.r5DryRun.candidateMetalBytes << ","
           << "\"candidateHostHeapBytes\":"
           << metalInventory.r5DryRun.candidateHostHeapBytes << ","
           << "\"candidateMetalDeviceHeapBytes\":"
           << metalInventory.r5DryRun.candidateMetalDeviceHeapBytes << ","
           << "\"candidateFrameGraphHeapBytes\":"
           << metalInventory.r5DryRun.candidateFrameGraphHeapBytes << ","
           << "\"candidateCacheHeapBytes\":"
           << metalInventory.r5DryRun.candidateCacheHeapBytes << ","
           << "\"candidateSidecarHeapBytes\":"
           << metalInventory.r5DryRun.candidateSidecarHeapBytes << ","
           << "\"candidateSparseHeapBytes\":"
           << metalInventory.r5DryRun.candidateSparseHeapBytes << ","
           << "\"candidateUnknownHeapBytes\":"
           << metalInventory.r5DryRun.candidateUnknownHeapBytes << ","
           << "\"futurePurgeableEligibleRecords\":"
           << metalInventory.r5DryRun.futurePurgeableEligibleRecords << ","
           << "\"futurePurgeableEligibleBytes\":"
           << metalInventory.r5DryRun.futurePurgeableEligibleBytes << ","
           << "\"pressureMutationAttempts\":"
           << metalInventory.r5DryRun.pressureMutationAttempts << ","
           << "\"purgeableStateCalls\":"
           << metalInventory.r5DryRun.purgeableStateCalls << ","
           << "\"drainRequests\":"
           << metalInventory.r5DryRun.drainRequests
           << "},";
    stream << "\"r5Eviction\":{"
           << "\"version\":" << metalInventory.r5Eviction.version << ","
           << "\"enabled\":" << metalInventory.r5Eviction.enabled << ","
           << "\"explicitTriggerRequests\":"
           << metalInventory.r5Eviction.explicitTriggerRequests << ","
           << "\"softPressureRequests\":"
           << metalInventory.r5Eviction.softPressureRequests << ","
           << "\"hardPressureRequests\":"
           << metalInventory.r5Eviction.hardPressureRequests << ","
           << "\"criticalPressureRequests\":"
           << metalInventory.r5Eviction.criticalPressureRequests << ","
           << "\"passesTriggered\":"
           << metalInventory.r5Eviction.passesTriggered << ","
           << "\"passesSkippedHysteresis\":"
           << metalInventory.r5Eviction.passesSkippedHysteresis << ","
           << "\"passAttempts\":"
           << metalInventory.r5Eviction.passAttempts << ","
           << "\"passCompleted\":"
           << metalInventory.r5Eviction.passCompleted << ","
           << "\"passSkippedDisabled\":"
           << metalInventory.r5Eviction.passSkippedDisabled << ","
           << "\"passSkippedPressure\":"
           << metalInventory.r5Eviction.passSkippedPressure << ","
           << "\"candidatesGatedInFlight\":"
           << metalInventory.r5Eviction.candidatesGatedInFlight << ","
           << "\"drainRequests\":"
           << metalInventory.r5Eviction.drainRequests << ","
           << "\"drainFailures\":"
           << metalInventory.r5Eviction.drainFailures << ","
           << "\"candidatesSeen\":"
           << metalInventory.r5Eviction.candidatesSeen << ","
           << "\"eligibleSeen\":"
           << metalInventory.r5Eviction.eligibleSeen << ","
           << "\"selectedRecords\":"
           << metalInventory.r5Eviction.selectedRecords << ","
           << "\"mutatedRecords\":"
           << metalInventory.r5Eviction.mutatedRecords << ","
           << "\"budgetSkippedRecords\":"
           << metalInventory.r5Eviction.budgetSkippedRecords << ","
           << "\"unknownLastUseSkipped\":"
           << metalInventory.r5Eviction.unknownLastUseSkipped << ","
           << "\"scopeSkipped\":"
           << metalInventory.r5Eviction.scopeSkipped << ","
           << "\"objectMissingSkipped\":"
           << metalInventory.r5Eviction.objectMissingSkipped << ","
           << "\"handleMissingSkipped\":"
           << metalInventory.r5Eviction.handleMissingSkipped << ","
           << "\"generationMismatchSkipped\":"
           << metalInventory.r5Eviction.generationMismatchSkipped << ","
           << "\"lastUseMismatchSkipped\":"
           << metalInventory.r5Eviction.lastUseMismatchSkipped << ","
           << "\"samplingProxySkipped\":"
           << metalInventory.r5Eviction.samplingProxySkipped << ","
           << "\"textureViewBaseReleaseAttempts\":"
           << metalInventory.r5Eviction.textureViewBaseReleaseAttempts << ","
           << "\"textureViewBaseReleaseSuccesses\":"
           << metalInventory.r5Eviction.textureViewBaseReleaseSuccesses << ","
           << "\"swizzledViewReleaseAttempts\":"
           << metalInventory.r5Eviction.swizzledViewReleaseAttempts << ","
           << "\"swizzledViewReleaseSuccesses\":"
           << metalInventory.r5Eviction.swizzledViewReleaseSuccesses << ","
           << "\"depthCompareViewReleaseAttempts\":"
           << metalInventory.r5Eviction.depthCompareViewReleaseAttempts << ","
           << "\"depthCompareViewReleaseSuccesses\":"
           << metalInventory.r5Eviction.depthCompareViewReleaseSuccesses << ","
           << "\"expandedIndexClearAttempts\":"
           << metalInventory.r5Eviction.expandedIndexClearAttempts << ","
           << "\"expandedIndexClearSuccesses\":"
           << metalInventory.r5Eviction.expandedIndexClearSuccesses << ","
           << "\"primaryTextureReleaseAttempts\":"
           << metalInventory.r5Eviction.primaryTextureReleaseAttempts << ","
           << "\"primaryTextureReleaseSuccesses\":"
           << metalInventory.r5Eviction.primaryTextureReleaseSuccesses << ","
           << "\"authoritativePrimaryEvictAttempts\":"
           << metalInventory.r5Eviction.authoritativePrimaryEvictAttempts
           << ","
           << "\"primaryBufferReleaseAttempts\":"
           << metalInventory.r5Eviction.primaryBufferReleaseAttempts << ","
           << "\"hostShadowMutationAttempts\":"
           << metalInventory.r5Eviction.hostShadowMutationAttempts << ","
           << "\"setPurgeableStateCalls\":"
           << metalInventory.r5Eviction.setPurgeableStateCalls << ","
           << "\"lastBudget\":"
           << metalInventory.r5Eviction.lastBudget << ","
           << "\"lastPreTextureViewCount\":"
           << metalInventory.r5Eviction.lastPreTextureViewCount << ","
           << "\"lastPostTextureViewCount\":"
           << metalInventory.r5Eviction.lastPostTextureViewCount << ","
           << "\"lastPreTextureViewBytes\":"
           << metalInventory.r5Eviction.lastPreTextureViewBytes << ","
           << "\"lastPostTextureViewBytes\":"
           << metalInventory.r5Eviction.lastPostTextureViewBytes << ","
           << "\"lastPreExpandedIndexBuffers\":"
           << metalInventory.r5Eviction.lastPreExpandedIndexBuffers << ","
           << "\"lastPostExpandedIndexBuffers\":"
           << metalInventory.r5Eviction.lastPostExpandedIndexBuffers << ","
           << "\"lastPreExpandedIndexBytes\":"
           << metalInventory.r5Eviction.lastPreExpandedIndexBytes << ","
           << "\"lastPostExpandedIndexBytes\":"
           << metalInventory.r5Eviction.lastPostExpandedIndexBytes << ","
           << "\"pressureLevelAtEvict\":"
           << metalInventory.r5Eviction.pressureLevelAtEvict << ","
           << "\"recordsEvictedByBucket\":{"
           << "\"textureView\":"
           << metalInventory.r5Eviction.recordsEvictedTextureView << ","
           << "\"swizzledTextureView\":"
           << metalInventory.r5Eviction.recordsEvictedSwizzledTextureView
           << ","
           << "\"depthCompareTextureView\":"
           << metalInventory.r5Eviction.recordsEvictedDepthCompareView
           << ","
           << "\"expandedIndexCache\":"
           << metalInventory.r5Eviction.recordsEvictedExpandedIndexCache
           << ","
           << "\"primaryTexture\":"
           << metalInventory.r5Eviction.reconstructablePrimariesEvicted
           << "},"
           << "\"recordsEvictedTextureView\":"
           << metalInventory.r5Eviction.recordsEvictedTextureView << ","
           << "\"recordsEvictedSwizzledTextureView\":"
           << metalInventory.r5Eviction.recordsEvictedSwizzledTextureView
           << ","
           << "\"recordsEvictedDepthCompareView\":"
           << metalInventory.r5Eviction.recordsEvictedDepthCompareView
           << ","
           << "\"recordsEvictedExpandedIndexCache\":"
           << metalInventory.r5Eviction.recordsEvictedExpandedIndexCache
           << ","
           << "\"reconstructablePrimariesEvicted\":"
           << metalInventory.r5Eviction.reconstructablePrimariesEvicted
           << ","
           << "\"deviceBytesFreed\":"
           << metalInventory.r5Eviction.deviceBytesFreed << ","
           << "\"reclaimedMetalViewBytes\":"
           << metalInventory.r5Eviction.reclaimedMetalViewBytes << ","
           << "\"reclaimedHostCacheBytes\":"
           << metalInventory.r5Eviction.reclaimedHostCacheBytes << ","
           << "\"evictedPrimaryBytesByClass\":{"
           << "\"reconstructable\":"
           << metalInventory.r5Eviction.evictedPrimaryReconstructableBytes
           << ","
           << "\"authoritative\":"
           << metalInventory.r5Eviction.evictedPrimaryAuthoritativeBytes
           << "},"
           << "\"textureViewRebuildsAfterR5Evict\":"
           << metalInventory.r5Eviction.textureViewRebuildsAfterR5Evict << ","
           << "\"swizzledViewRebuildsAfterR5Evict\":"
           << metalInventory.r5Eviction.swizzledViewRebuildsAfterR5Evict << ","
           << "\"depthCompareViewRebuildsAfterR5Evict\":"
           << metalInventory.r5Eviction.depthCompareViewRebuildsAfterR5Evict
           << ","
           << "\"expandedIndexRebuildsAfterR5Evict\":"
           << metalInventory.r5Eviction.expandedIndexRebuildsAfterR5Evict << ","
           << "\"primaryReconstructions\":"
           << metalInventory.r5Eviction.primaryReconstructions << ","
           << "\"primaryReconstructionFailures\":"
           << metalInventory.r5Eviction.primaryReconstructionFailures << ","
           << "\"primaryVolatileRestoreAttempts\":"
           << metalInventory.r5Eviction.primaryVolatileRestoreAttempts << ","
           << "\"primaryVolatileRestoreKept\":"
           << metalInventory.r5Eviction.primaryVolatileRestoreKept << ","
           << "\"primaryVolatileRestoreEmpty\":"
           << metalInventory.r5Eviction.primaryVolatileRestoreEmpty << ","
           << "\"reconstructionFailures\":"
           << metalInventory.r5Eviction.reconstructionFailures << ","
           << "\"pendingPressureBoundaryConsumes\":"
           << metalInventory.r5Eviction.pendingPressureBoundaryConsumes
           << ","
           << "\"pendingPressurePeakAtBoundary\":"
           << metalInventory.r5Eviction.pendingPressurePeakAtBoundary << ","
           << "\"criticalPressureExhaustionLatches\":"
           << metalInventory.r5Eviction.criticalPressureExhaustionLatches
           << ","
           << "\"criticalPressureOOMErrors\":"
           << metalInventory.r5Eviction.criticalPressureOOMErrors << ","
           << "\"criticalPressureNoCandidateLatches\":"
           << metalInventory.r5Eviction.criticalPressureNoCandidateLatches
           << ","
           << "\"criticalPressureNoReliefLatches\":"
           << metalInventory.r5Eviction.criticalPressureNoReliefLatches
           << ","
           << "\"criticalPressureBudgetExhaustedLatches\":"
           << metalInventory.r5Eviction.criticalPressureBudgetExhaustedLatches
           << ","
           << "\"criticalPressureStillCriticalLatches\":"
           << metalInventory.r5Eviction.criticalPressureStillCriticalLatches
           << ","
           << "\"pressureMemoryClassAtEvict\":"
           << metalInventory.r5Eviction.pressureMemoryClassAtEvict << ","
           << "\"pressurePolicySoftBudget\":"
           << metalInventory.r5Eviction.pressurePolicySoftBudget << ","
           << "\"pressurePolicyHardBudget\":"
           << metalInventory.r5Eviction.pressurePolicyHardBudget << ","
           << "\"pressurePolicyCriticalBudget\":"
           << metalInventory.r5Eviction.pressurePolicyCriticalBudget << ","
           << "\"pressurePolicyMinIdleBoundaryAge\":"
           << metalInventory.r5Eviction.pressurePolicyMinIdleBoundaryAge
           << ","
           << "\"policyRetentionSkippedRecords\":"
           << metalInventory.r5Eviction.policyRetentionSkippedRecords << ","
           << "\"lowMemoryPolicyPasses\":"
           << metalInventory.r5Eviction.lowMemoryPolicyPasses << ","
           << "\"midMemoryPolicyPasses\":"
           << metalInventory.r5Eviction.midMemoryPolicyPasses << ","
           << "\"highMemoryPolicyPasses\":"
           << metalInventory.r5Eviction.highMemoryPolicyPasses << ","
           << "\"highMemoryRetentionSkippedRecords\":"
           << metalInventory.r5Eviction.highMemoryRetentionSkippedRecords
           << ","
           << "\"highMemoryCriticalReliefPasses\":"
           << metalInventory.r5Eviction.highMemoryCriticalReliefPasses
           << ","
           << "\"highMemoryDeviceBytesFreed\":"
           << metalInventory.r5Eviction.highMemoryDeviceBytesFreed
           << "},";
    stream << "\"r8HeapSegmentation\":{"
           << "\"version\":" << metalInventory.r8HeapSegmentation.version
           << ","
           << "\"enabled\":" << metalInventory.r8HeapSegmentation.enabled
           << ","
           << "\"dryRunPasses\":"
           << metalInventory.r8HeapSegmentation.dryRunPasses << ","
           << "\"rowsSeen\":"
           << metalInventory.r8HeapSegmentation.rowsSeen << ","
           << "\"rowsClassified\":"
           << metalInventory.r8HeapSegmentation.rowsClassified << ","
           << "\"rowsTruncated\":"
           << metalInventory.r8HeapSegmentation.rowsTruncated << ","
           << "\"allocationChanges\":"
           << metalInventory.r8HeapSegmentation.allocationChanges << ","
           << "\"heapCreations\":"
           << metalInventory.r8HeapSegmentation.heapCreations << ","
           << "\"setPurgeableStateCalls\":"
           << metalInventory.r8HeapSegmentation.setPurgeableStateCalls
           << ","
           << "\"drainRequests\":"
           << metalInventory.r8HeapSegmentation.drainRequests << ","
           << "\"reconstructableRecords\":"
           << metalInventory.r8HeapSegmentation.reconstructableRecords
           << ","
           << "\"reconstructableBytes\":"
           << metalInventory.r8HeapSegmentation.reconstructableBytes << ","
           << "\"authoritativeRecords\":"
           << metalInventory.r8HeapSegmentation.authoritativeRecords << ","
           << "\"authoritativeBytes\":"
           << metalInventory.r8HeapSegmentation.authoritativeBytes << ","
           << "\"transientRecords\":"
           << metalInventory.r8HeapSegmentation.transientRecords << ","
           << "\"transientBytes\":"
           << metalInventory.r8HeapSegmentation.transientBytes << ","
           << "\"sparseSpecialRecords\":"
           << metalInventory.r8HeapSegmentation.sparseSpecialRecords << ","
           << "\"sparseSpecialBytes\":"
           << metalInventory.r8HeapSegmentation.sparseSpecialBytes << ","
           << "\"unknownRecords\":"
           << metalInventory.r8HeapSegmentation.unknownRecords << ","
           << "\"unknownBytes\":"
           << metalInventory.r8HeapSegmentation.unknownBytes << ","
           << "\"heapOccupancy\":{"
           << "\"hostRecords\":"
           << metalInventory.r8HeapSegmentation.hostHeapRecords << ","
           << "\"hostBytes\":"
           << metalInventory.r8HeapSegmentation.hostHeapBytes << ","
           << "\"metalDeviceRecords\":"
           << metalInventory.r8HeapSegmentation.metalDeviceHeapRecords
           << ","
           << "\"metalDeviceBytes\":"
           << metalInventory.r8HeapSegmentation.metalDeviceHeapBytes
           << ","
           << "\"frameGraphRecords\":"
           << metalInventory.r8HeapSegmentation.frameGraphHeapRecords
           << ","
           << "\"frameGraphBytes\":"
           << metalInventory.r8HeapSegmentation.frameGraphHeapBytes
           << ","
           << "\"cacheRecords\":"
           << metalInventory.r8HeapSegmentation.cacheHeapRecords << ","
           << "\"cacheBytes\":"
           << metalInventory.r8HeapSegmentation.cacheHeapBytes << ","
           << "\"sidecarRecords\":"
           << metalInventory.r8HeapSegmentation.sidecarHeapRecords << ","
           << "\"sidecarBytes\":"
           << metalInventory.r8HeapSegmentation.sidecarHeapBytes << ","
           << "\"sparseRecords\":"
           << metalInventory.r8HeapSegmentation.sparseHeapRecords << ","
           << "\"sparseBytes\":"
           << metalInventory.r8HeapSegmentation.sparseHeapBytes << ","
           << "\"unknownRecords\":"
           << metalInventory.r8HeapSegmentation.unknownHeapRecords << ","
           << "\"unknownBytes\":"
           << metalInventory.r8HeapSegmentation.unknownHeapBytes << "},"
           << "\"frameGraphTransientExcludedRecords\":"
           << metalInventory.r8HeapSegmentation
                  .frameGraphTransientExcludedRecords
           << ","
           << "\"frameGraphTransientExcludedBytes\":"
           << metalInventory.r8HeapSegmentation
                  .frameGraphTransientExcludedBytes
           << ","
           << "\"sparseSpecialExcludedRecords\":"
           << metalInventory.r8HeapSegmentation.sparseSpecialExcludedRecords
           << ","
           << "\"sparseSpecialExcludedBytes\":"
           << metalInventory.r8HeapSegmentation.sparseSpecialExcludedBytes
           << ","
           << "\"unknownKindExcludedRecords\":"
           << metalInventory.r8HeapSegmentation.unknownKindExcludedRecords
           << ","
           << "\"unknownKindExcludedBytes\":"
           << metalInventory.r8HeapSegmentation.unknownKindExcludedBytes
           << ","
           << "\"unknownAuthorityExcludedRecords\":"
           << metalInventory.r8HeapSegmentation
                  .unknownAuthorityExcludedRecords
           << ","
           << "\"unknownAuthorityExcludedBytes\":"
           << metalInventory.r8HeapSegmentation
                  .unknownAuthorityExcludedBytes
           << ","
           << "\"authoritativeExcludedRecords\":"
           << metalInventory.r8HeapSegmentation.authoritativeExcludedRecords
           << ","
           << "\"authoritativeExcludedBytes\":"
           << metalInventory.r8HeapSegmentation.authoritativeExcludedBytes
           << ","
           << "\"exclusions\":{"
           << "\"frameGraphTransientRecords\":"
           << metalInventory.r8HeapSegmentation
                  .frameGraphTransientExcludedRecords
           << ","
           << "\"frameGraphTransientBytes\":"
           << metalInventory.r8HeapSegmentation
                  .frameGraphTransientExcludedBytes
           << ","
           << "\"sparseSpecialRecords\":"
           << metalInventory.r8HeapSegmentation.sparseSpecialExcludedRecords
           << ","
           << "\"sparseSpecialBytes\":"
           << metalInventory.r8HeapSegmentation.sparseSpecialExcludedBytes
           << ","
           << "\"unknownKindRecords\":"
           << metalInventory.r8HeapSegmentation.unknownKindExcludedRecords
           << ","
           << "\"unknownKindBytes\":"
           << metalInventory.r8HeapSegmentation.unknownKindExcludedBytes
           << ","
           << "\"unknownAuthorityRecords\":"
           << metalInventory.r8HeapSegmentation
                  .unknownAuthorityExcludedRecords
           << ","
           << "\"unknownAuthorityBytes\":"
           << metalInventory.r8HeapSegmentation
                  .unknownAuthorityExcludedBytes
           << ","
           << "\"authoritativeRecords\":"
           << metalInventory.r8HeapSegmentation.authoritativeExcludedRecords
           << ","
           << "\"authoritativeBytes\":"
           << metalInventory.r8HeapSegmentation.authoritativeExcludedBytes
           << "},"
           << "\"candidateRecords\":"
           << metalInventory.r8HeapSegmentation.candidateRecords << ","
           << "\"candidateBytes\":"
           << metalInventory.r8HeapSegmentation.candidateBytes << ","
           << "\"candidateMetalBytes\":"
           << metalInventory.r8HeapSegmentation.candidateMetalBytes << ","
           << "\"candidateHostBytes\":"
           << metalInventory.r8HeapSegmentation.candidateHostBytes << ","
           << "\"prospectiveBucketCount\":"
           << metalInventory.r8HeapSegmentation.prospectiveBucketCount
           << ","
           << "\"prospectiveBucketRecords\":"
           << metalInventory.r8HeapSegmentation.prospectiveBucketRecords
           << ","
           << "\"prospectiveBucketBytes\":"
           << metalInventory.r8HeapSegmentation.prospectiveBucketBytes
           << ","
           << "\"reconstructableUnbucketedRecords\":"
           << metalInventory.r8HeapSegmentation
                  .reconstructableUnbucketedRecords
           << ","
           << "\"reconstructableUnbucketedBytes\":"
           << metalInventory.r8HeapSegmentation
                  .reconstructableUnbucketedBytes
           << ","
           << "\"compatibilityUnknownRows\":"
           << metalInventory.r8HeapSegmentation.compatibilityUnknownRows
           << ","
           << "\"compatibilityUnknownBytes\":"
           << metalInventory.r8HeapSegmentation.compatibilityUnknownBytes
           << ","
           << "\"inFlightExcludedRows\":"
           << metalInventory.r8HeapSegmentation.inFlightExcludedRows
           << ","
           << "\"inFlightExcludedBytes\":"
           << metalInventory.r8HeapSegmentation.inFlightExcludedBytes
           << ","
           << "\"hotLifetimeRows\":"
           << metalInventory.r8HeapSegmentation.hotLifetimeRows << ","
           << "\"hotLifetimeBytes\":"
           << metalInventory.r8HeapSegmentation.hotLifetimeBytes << ","
           << "\"warmLifetimeRows\":"
           << metalInventory.r8HeapSegmentation.warmLifetimeRows << ","
           << "\"warmLifetimeBytes\":"
           << metalInventory.r8HeapSegmentation.warmLifetimeBytes << ","
           << "\"coldLifetimeRows\":"
           << metalInventory.r8HeapSegmentation.coldLifetimeRows << ","
           << "\"coldLifetimeBytes\":"
           << metalInventory.r8HeapSegmentation.coldLifetimeBytes << ","
           << "\"unknownLifetimeRows\":"
           << metalInventory.r8HeapSegmentation.unknownLifetimeRows << ","
           << "\"unknownLifetimeBytes\":"
           << metalInventory.r8HeapSegmentation.unknownLifetimeBytes << ","
           << "\"bucketRowsTruncated\":"
           << metalInventory.r8HeapSegmentation.bucketRowsTruncated << ","
           << "\"bucketBytesTruncated\":"
           << metalInventory.r8HeapSegmentation.bucketBytesTruncated << ","
           << "\"bucketTruncationPermyriad\":"
           << metalInventory.r8HeapSegmentation.bucketTruncationPermyriad
           << ","
           << "\"purgeAttempts\":"
           << metalInventory.r8HeapSegmentation.purgeAttempts << ","
           << "\"purgeSuccesses\":"
           << metalInventory.r8HeapSegmentation.purgeSuccesses << ","
           << "\"purgeFailures\":"
           << metalInventory.r8HeapSegmentation.purgeFailures << ","
           << "\"purgeAffectedObjects\":"
           << metalInventory.r8HeapSegmentation.purgeAffectedObjects << ","
           << "\"purgeBytes\":"
           << metalInventory.r8HeapSegmentation.purgeBytes << ","
           << "\"purgeSkippedFlagOff\":"
           << metalInventory.r8HeapSegmentation.purgeSkippedFlagOff << ","
           << "\"purgeSkippedNoAllocator\":"
           << metalInventory.r8HeapSegmentation.purgeSkippedNoAllocator
           << ","
           << "\"reconstructionSuccesses\":"
           << metalInventory.r8HeapSegmentation.reconstructionSuccesses
           << ","
           << "\"reconstructionFailures\":"
           << metalInventory.r8HeapSegmentation.reconstructionFailures
           << ","
           << "\"reconstructionLatencySamples\":"
           << metalInventory.r8HeapSegmentation.reconstructionLatencySamples
           << ","
           << "\"reconstructionLatencyTotalNs\":"
           << metalInventory.r8HeapSegmentation.reconstructionLatencyTotalNs
           << ","
           << "\"reconstructionLatencyMaxNs\":"
           << metalInventory.r8HeapSegmentation.reconstructionLatencyMaxNs
           << ","
           << "\"deviceAllocatedBytesBefore\":"
           << metalInventory.r8HeapSegmentation.deviceAllocatedBytesBefore
           << ","
           << "\"deviceAllocatedBytesAfter\":"
           << metalInventory.r8HeapSegmentation.deviceAllocatedBytesAfter
           << ","
           << "\"deviceAllocatedBytesDelta\":"
           << metalInventory.r8HeapSegmentation.deviceAllocatedBytesDelta
           << ","
           << "\"deviceBytesFreed\":"
           << metalInventory.r8HeapSegmentation.deviceBytesFreed << ","
           << "\"prospectivePurgeableMetalBytes\":"
           << metalInventory.r8HeapSegmentation
                  .prospectivePurgeableMetalBytes
           << ","
           << "\"osPressure\":"
           << metalInventory.r8HeapSegmentation.osPressure << ","
           << "\"pressureState\":"
           << metalInventory.r8HeapSegmentation.pressureState << ","
           << "\"workingSetRatioPermyriad\":"
           << metalInventory.r8HeapSegmentation.workingSetRatioPermyriad
           << ","
           << "\"memoryClass\":"
           << metalInventory.r8HeapSegmentation.memoryClass << ","
           << "\"pendingPressurePeak\":"
           << metalInventory.r8HeapSegmentation.pendingPressurePeak << ","
           << "\"warningEventCount\":"
           << metalInventory.r8HeapSegmentation.warningEventCount << ","
           << "\"criticalEventCount\":"
           << metalInventory.r8HeapSegmentation.criticalEventCount << ","
           << "\"criticalPressureExhaustionLatches\":"
           << metalInventory.r8HeapSegmentation
                  .criticalPressureExhaustionLatches
           << ","
           << "\"criticalPressureOOMErrors\":"
           << metalInventory.r8HeapSegmentation.criticalPressureOOMErrors
           << ","
           << "\"criticalPressureNoCandidateLatches\":"
           << metalInventory.r8HeapSegmentation
                  .criticalPressureNoCandidateLatches
           << ","
           << "\"criticalPressureNoReliefLatches\":"
           << metalInventory.r8HeapSegmentation
                  .criticalPressureNoReliefLatches
           << ","
           << "\"criticalPressureBudgetExhaustedLatches\":"
           << metalInventory.r8HeapSegmentation
                  .criticalPressureBudgetExhaustedLatches
           << ","
           << "\"criticalPressureStillCriticalLatches\":"
           << metalInventory.r8HeapSegmentation
                  .criticalPressureStillCriticalLatches
           << "},";
    stream << "\"r8HeapBuckets\":[";
    for (std::size_t bucketIndex = 0;
         bucketIndex < metalInventory.r8HeapBuckets.size();
         ++bucketIndex) {
        const auto& bucket = metalInventory.r8HeapBuckets[bucketIndex];
        if (bucketIndex != 0) {
            stream << ",";
        }
        stream << "{"
               << "\"bucketId\":" << bucket.bucketId << ","
               << "\"resourceClass\":"
               << static_cast<unsigned>(bucket.resourceClass) << ","
               << "\"resourceClassName\":\""
               << metalR8ResourceClassName(bucket.resourceClass) << "\","
               << "\"textureClass\":"
               << static_cast<unsigned>(bucket.textureClass) << ","
               << "\"textureClassName\":\""
               << metalR8TextureClassName(bucket.textureClass) << "\","
               << "\"lifetimeBucket\":"
               << static_cast<unsigned>(bucket.lifetimeBucket) << ","
               << "\"lifetimeBucketName\":\""
               << metalR8LifetimeBucketName(bucket.lifetimeBucket) << "\","
               << "\"storageMode\":" << bucket.storageMode << ","
               << "\"cpuCacheMode\":" << bucket.cpuCacheMode << ","
               << "\"hazardTrackingMode\":"
               << bucket.hazardTrackingMode << ","
               << "\"resourceOptions\":"
               << bucket.resourceOptions << ","
               << "\"textureUsage\":" << bucket.textureUsage << ","
               << "\"textureType\":" << bucket.textureType << ","
               << "\"pixelFormat\":" << bucket.pixelFormat << ","
               << "\"sampleCount\":" << bucket.sampleCount << ","
               << "\"mipmapLevels\":" << bucket.mipmapLevels << ","
               << "\"arrayLength\":" << bucket.arrayLength << ","
               << "\"sizeBucket\":" << bucket.sizeBucket << ","
               << "\"records\":" << bucket.records << ","
               << "\"retainedBytes\":" << bucket.retainedBytes << ","
               << "\"metalBytes\":" << bucket.metalBytes << ","
               << "\"hostBytes\":" << bucket.hostBytes << ","
               << "\"oldestLastUseCommandSerial\":"
               << bucket.oldestLastUseCommandSerial << ","
               << "\"newestLastUseCommandSerial\":"
               << bucket.newestLastUseCommandSerial << ","
               << "\"inFlightRecords\":" << bucket.inFlightRecords
               << "}";
    }
    stream << "],";
    stream << "\"r5Touches\":{"
           << "\"serial\":" << metalInventory.r5Touches.serial << ","
           << "\"totalTouches\":" << metalInventory.r5Touches.totalTouches
           << ","
           << "\"bufferBindTouches\":"
           << metalInventory.r5Touches.bufferBindTouches << ","
           << "\"textureBindTouches\":"
           << metalInventory.r5Touches.textureBindTouches << ","
           << "\"samplerBindTouches\":"
           << metalInventory.r5Touches.samplerBindTouches << ","
           << "\"renderbufferBindTouches\":"
           << metalInventory.r5Touches.renderbufferBindTouches << ","
           << "\"framebufferBindTouches\":"
           << metalInventory.r5Touches.framebufferBindTouches << ","
           << "\"vertexArrayBindTouches\":"
           << metalInventory.r5Touches.vertexArrayBindTouches << ","
           << "\"vertexBufferBindTouches\":"
           << metalInventory.r5Touches.vertexBufferBindTouches << ","
           << "\"programBindTouches\":"
           << metalInventory.r5Touches.programBindTouches << ","
           << "\"drawTouches\":" << metalInventory.r5Touches.drawTouches
           << ","
           << "\"dispatchTouches\":"
           << metalInventory.r5Touches.dispatchTouches
           << "},";
    auto writeResidencyRow = [&](const ResourceResidencyRecord& record) {
        const MetalR5EvictionScope scope =
            metalR5EvictionScopeForRecord(record);
        stream << "{"
               << "\"recordId\":" << record.recordId << ","
               << "\"owner\":" << static_cast<unsigned>(record.owner) << ","
               << "\"ownerName\":\"" << metalResidencyOwnerName(record.owner)
               << "\","
               << "\"glName\":" << record.glName << ","
               << "\"kind\":" << static_cast<unsigned>(record.kind) << ","
               << "\"kindName\":\"" << metalResidencyKindName(record.kind)
               << "\","
               << "\"authority\":"
               << static_cast<unsigned>(record.authority) << ","
               << "\"authorityName\":\""
               << metalResidencyAuthorityName(record.authority) << "\","
               << "\"heapClass\":"
               << static_cast<unsigned>(record.heapClass) << ","
               << "\"heapClassName\":\""
               << metalResidencyHeapClassName(record.heapClass) << "\","
               << "\"retainedBytes\":" << record.retainedBytes << ","
               << "\"metalBytes\":" << record.metalBytes << ","
               << "\"hostBytes\":" << record.hostBytes << ","
               << "\"recipeId\":" << record.recipeId << ","
               << "\"sourceGeneration\":" << record.sourceGeneration << ","
               << "\"lastUseFrame\":" << record.lastUseFrame << ","
               << "\"lastUseCommandSerial\":"
               << record.lastUseCommandSerial << ","
               << "\"inFlightSerial\":" << record.inFlightSerial << ","
               << "\"purgeableEligible\":"
               << static_cast<unsigned>(record.purgeableEligible) << ","
               << "\"diagnosticBucketId\":"
               << record.diagnosticBucketId << ","
               << "\"r5EvictionScope\":\""
               << metalR5EvictionScopeName(scope) << "\","
               << "\"lastUseKnown\":"
               << (metalR5LastUseKnown(record) ? "true" : "false")
               << "}";
    };
    stream << "\"r5Ordering\":{"
           << "\"version\":" << metalInventory.r5Ordering.version << ","
           << "\"resourceUseSerial\":"
           << metalInventory.r5Ordering.resourceUseSerial << ","
           << "\"boundarySerial\":"
           << metalInventory.r5Ordering.boundarySerial << ","
           << "\"rowLimit\":" << metalInventory.r5Ordering.rowLimit << ","
           << "\"candidateLimit\":"
           << metalInventory.r5Ordering.candidateLimit << ","
           << "\"rowsSeen\":" << metalInventory.r5Ordering.rowsSeen << ","
           << "\"rowsExported\":"
           << metalInventory.r5Ordering.rowsExported << ","
           << "\"rowsTruncated\":"
           << metalInventory.r5Ordering.rowsTruncated << ","
           << "\"snapshotRowsStripped\":"
           << metalInventory.r5Ordering.snapshotRowsStripped << ","
           << "\"candidateRows\":"
           << metalInventory.r5Ordering.candidateRows << ","
           << "\"candidateBytes\":"
           << metalInventory.r5Ordering.candidateBytes << ","
           << "\"candidateMetalBytes\":"
           << metalInventory.r5Ordering.candidateMetalBytes << ","
           << "\"candidateHostBytes\":"
           << metalInventory.r5Ordering.candidateHostBytes << ","
           << "\"textureViewCandidateRows\":"
           << metalInventory.r5Ordering.textureViewCandidateRows << ","
           << "\"textureViewCandidateBytes\":"
           << metalInventory.r5Ordering.textureViewCandidateBytes << ","
           << "\"expandedIndexCandidateRows\":"
           << metalInventory.r5Ordering.expandedIndexCandidateRows << ","
           << "\"expandedIndexCandidateBytes\":"
           << metalInventory.r5Ordering.expandedIndexCandidateBytes << ","
           << "\"primaryTextureCandidateRows\":"
           << metalInventory.r5Ordering.primaryTextureCandidateRows << ","
           << "\"primaryTextureCandidateBytes\":"
           << metalInventory.r5Ordering.primaryTextureCandidateBytes << ","
           << "\"missingLastUseCandidateRows\":"
           << metalInventory.r5Ordering.missingLastUseCandidateRows << ","
           << "\"oldestLastUseCommandSerial\":"
           << metalInventory.r5Ordering.oldestLastUseCommandSerial << ","
           << "\"newestLastUseCommandSerial\":"
           << metalInventory.r5Ordering.newestLastUseCommandSerial << ","
           << "\"candidatesExported\":"
           << metalInventory.r5Ordering.candidatesExported << ","
           << "\"candidatesTruncated\":"
           << metalInventory.r5Ordering.candidatesTruncated << ","
           << "\"candidates\":[";
    for (std::size_t i = 0; i < metalInventory.r5OrderingCandidates.size(); ++i) {
        if (i != 0) {
            stream << ",";
        }
        writeResidencyRow(metalInventory.r5OrderingCandidates[i]);
    }
    stream << "],\"rows\":[";
    for (std::size_t i = 0; i < metalInventory.residencyRows.size(); ++i) {
        if (i != 0) {
            stream << ",";
        }
        writeResidencyRow(metalInventory.residencyRows[i]);
    }
    stream << "]},";
    stream << "\"hostCaches\":{"
           << "\"totalBytes\":" << metalInventory.hostCaches.totalBytes
           << ","
           << "\"bufferShadowObjects\":"
           << metalInventory.hostCaches.bufferShadowObjects << ","
           << "\"bufferShadowBytes\":"
           << metalInventory.hostCaches.bufferShadowBytes << ","
           << "\"textureShadowImages\":"
           << metalInventory.hostCaches.textureShadowImages << ","
           << "\"textureShadowBytes\":"
           << metalInventory.hostCaches.textureShadowBytes << ","
           << "\"textureShadowRgba8Bytes\":"
           << metalInventory.hostCaches.textureShadowRgba8Bytes << ","
           << "\"textureShadowNativeBytes\":"
           << metalInventory.hostCaches.textureShadowNativeBytes << ","
           << "\"textureShadowCapacityBytes\":"
           << metalInventory.hostCaches.textureShadowCapacityBytes << ","
           << "\"textureShadowPrimaryImages\":"
           << metalInventory.hostCaches.textureShadowPrimaryImages << ","
           << "\"textureShadowPrimaryBytes\":"
           << metalInventory.hostCaches.textureShadowPrimaryBytes << ","
           << "\"textureShadowPrimaryRgba8Bytes\":"
           << metalInventory.hostCaches.textureShadowPrimaryRgba8Bytes << ","
           << "\"textureShadowPrimaryNativeBytes\":"
           << metalInventory.hostCaches.textureShadowPrimaryNativeBytes << ","
           << "\"textureShadowPrimaryCapacityBytes\":"
           << metalInventory.hostCaches.textureShadowPrimaryCapacityBytes
           << ","
           << "\"textureShadowMipImages\":"
           << metalInventory.hostCaches.textureShadowMipImages << ","
           << "\"textureShadowMipBytes\":"
           << metalInventory.hostCaches.textureShadowMipBytes << ","
           << "\"textureShadowMipRgba8Bytes\":"
           << metalInventory.hostCaches.textureShadowMipRgba8Bytes << ","
           << "\"textureShadowMipNativeBytes\":"
           << metalInventory.hostCaches.textureShadowMipNativeBytes << ","
           << "\"textureShadowMipCapacityBytes\":"
           << metalInventory.hostCaches.textureShadowMipCapacityBytes << ","
           << "\"textureMipShadowEviction\":{"
           << "\"enabled\":"
           << metalInventory.hostCaches.textureMipShadowEviction.enabled
           << ","
           << "\"uploadedMipDropEnabled\":"
           << metalInventory.hostCaches.textureMipShadowEviction.uploadedMipDropEnabled
           << ","
           << "\"evictCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.evictCalls
           << ","
           << "\"evictedImages\":"
           << metalInventory.hostCaches.textureMipShadowEviction.evictedImages
           << ","
           << "\"evictedRgba8Bytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.evictedRgba8Bytes
           << ","
           << "\"evictedNativeBytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.evictedNativeBytes
           << ","
           << "\"evictedBytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.evictedBytes
           << ","
           << "\"liveEvictedImages\":"
           << metalInventory.hostCaches.textureMipShadowEviction.liveEvictedImages
           << ","
           << "\"liveEvictedRgba8Bytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.liveEvictedRgba8Bytes
           << ","
           << "\"liveEvictedNativeBytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.liveEvictedNativeBytes
           << ","
           << "\"liveEvictedBytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.liveEvictedBytes
           << ","
           << "\"materializeCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeCalls
           << ","
           << "\"materializeBytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeBytes
           << ","
           << "\"materializeFailures\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeFailures
           << ","
           << "\"materializeGetTextureImageCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeGetTextureImageCalls
           << ","
           << "\"materializeGetTextureSubImageCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeGetTextureSubImageCalls
           << ","
           << "\"materializeCopyImageSubDataCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeCopyImageSubDataCalls
           << ","
           << "\"materializeTexSubImageCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeTexSubImageCalls
           << ","
           << "\"materializeClearTexCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeClearTexCalls
           << ","
           << "\"materializeGenerateMipmapCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeGenerateMipmapCalls
           << ","
           << "\"materializeUploadRebuildCalls\":"
           << metalInventory.hostCaches.textureMipShadowEviction.materializeUploadRebuildCalls
           << ","
           << "\"blockLevelZeroOrNegative\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockLevelZeroOrNegative
           << ","
           << "\"blockNotGeneratedOrImmutable\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockNotGeneratedOrImmutable
           << ","
           << "\"blockNotInstantiated\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockNotInstantiated
           << ","
           << "\"blockNoMetalTexture\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockNoMetalTexture
           << ","
           << "\"blockObjectState\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockObjectState
           << ","
           << "\"blockViewSource\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockViewSource
           << ","
           << "\"blockDependentView\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockDependentView
           << ","
           << "\"blockSparse\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockSparse
           << ","
           << "\"blockImageAtomic\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockImageAtomic
           << ","
           << "\"blockAuthoritative\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockAuthoritative
           << ","
           << "\"blockRendered\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockRendered
           << ","
           << "\"blockPending\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockPending
           << ","
           << "\"blockSamplingProxy\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockSamplingProxy
           << ","
           << "\"blockUnsupportedTarget\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockUnsupportedTarget
           << ","
           << "\"blockUnsupportedFormat\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockUnsupportedFormat
           << ","
           << "\"blockPrivateStorage\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockPrivateStorage
           << ","
           << "\"blockNoShadowBytes\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockNoShadowBytes
           << ","
           << "\"blockMetalLevelOob\":"
           << metalInventory.hostCaches.textureMipShadowEviction.blockMetalLevelOob
           << "},"
           << "\"depth32fDropDryRun\":{"
           << "\"candidateTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunCandidateTextures
           << ","
           << "\"candidateRgba8Bytes\":"
           << metalInventory.hostCaches.depth32fDropDryRunCandidateRgba8Bytes
           << ","
           << "\"eligibleTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunEligibleTextures
           << ","
           << "\"eligibleRgba8Bytes\":"
           << metalInventory.hostCaches.depth32fDropDryRunEligibleRgba8Bytes
           << ","
           << "\"blockedTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunBlockedTextures
           << ","
           << "\"blockedRgba8Bytes\":"
           << metalInventory.hostCaches.depth32fDropDryRunBlockedRgba8Bytes
           << ","
           << "\"flagViewTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagViewTextures
           << ","
           << "\"flagViewRgba8Bytes\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagViewRgba8Bytes
           << ","
           << "\"flagSparseTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagSparseTextures
           << ","
           << "\"flagSparseRgba8Bytes\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagSparseRgba8Bytes
           << ","
           << "\"flagImageAtomicTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagImageAtomicTextures
           << ","
           << "\"flagImageAtomicRgba8Bytes\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagImageAtomicRgba8Bytes
           << ","
           << "\"flagColorAuthoritativeTextures\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagColorAuthoritativeTextures
           << ","
           << "\"flagColorAuthoritativeRgba8Bytes\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagColorAuthoritativeRgba8Bytes
           << ","
           << "\"flagDepthAuthoritativeTextures\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagDepthAuthoritativeTextures
           << ","
           << "\"flagDepthAuthoritativeRgba8Bytes\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagDepthAuthoritativeRgba8Bytes
           << ","
           << "\"flagRenderedTextures\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagRenderedTextures
           << ","
           << "\"flagRenderedRgba8Bytes\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagRenderedRgba8Bytes
           << ","
           << "\"flagPendingTextures\":"
           << metalInventory.hostCaches.depth32fDropDryRunFlagPendingTextures
           << ","
           << "\"flagPendingRgba8Bytes\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagPendingRgba8Bytes
           << ","
           << "\"flagSamplingProxyTextures\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagSamplingProxyTextures
           << ","
           << "\"flagSamplingProxyRgba8Bytes\":"
           << metalInventory.hostCaches
                  .depth32fDropDryRunFlagSamplingProxyRgba8Bytes
           << "},"
           << "\"cubeFaceShadowImages\":"
           << metalInventory.hostCaches.cubeFaceShadowImages << ","
           << "\"cubeFaceShadowBytes\":"
           << metalInventory.hostCaches.cubeFaceShadowBytes << ","
           << "\"cubeFaceShadowRgba8Bytes\":"
           << metalInventory.hostCaches.cubeFaceShadowRgba8Bytes << ","
           << "\"cubeFaceShadowNativeBytes\":"
           << metalInventory.hostCaches.cubeFaceShadowNativeBytes << ","
           << "\"cubeFaceShadowCapacityBytes\":"
           << metalInventory.hostCaches.cubeFaceShadowCapacityBytes << ","
           << "\"renderbufferShadowObjects\":"
           << metalInventory.hostCaches.renderbufferShadowObjects << ","
           << "\"renderbufferShadowBytes\":"
           << metalInventory.hostCaches.renderbufferShadowBytes << ","
           << "\"renderbufferShadowRgba8Bytes\":"
           << metalInventory.hostCaches.renderbufferShadowRgba8Bytes << ","
           << "\"renderbufferShadowNativeBytes\":"
           << metalInventory.hostCaches.renderbufferShadowNativeBytes << ","
           << "\"renderbufferShadowDepth32Bytes\":"
           << metalInventory.hostCaches.renderbufferShadowDepth32Bytes << ","
           << "\"renderbufferShadowStencil8Bytes\":"
           << metalInventory.hostCaches.renderbufferShadowStencil8Bytes
           << ","
           << "\"renderbufferShadowCapacityBytes\":"
           << metalInventory.hostCaches.renderbufferShadowCapacityBytes << ","
           << "\"expandedIndexBuffers\":"
           << metalInventory.hostCaches.expandedIndexBuffers << ","
           << "\"expandedIndexBytes\":"
           << metalInventory.hostCaches.expandedIndexBytes << ","
           << "\"fp64Sidecars\":" << metalInventory.hostCaches.fp64Sidecars
           << ","
           << "\"fp64SidecarCpuBytes\":"
           << metalInventory.hostCaches.fp64SidecarCpuBytes << ","
           << "\"shaderSourceBytes\":"
           << metalInventory.hostCaches.shaderSourceBytes << ","
           << "\"shaderSpirvBytes\":"
           << metalInventory.hostCaches.shaderSpirvBytes << ","
           << "\"programMslSourceBytes\":"
           << metalInventory.hostCaches.programMslSourceBytes << ","
           << "\"mslLibraryCacheSourceBytes\":"
           << metalInventory.hostCaches.mslLibraryCacheSourceBytes << ","
           << "\"mslLibraryCacheSourceKeyBytes\":"
           << metalInventory.hostCaches.mslLibraryCacheSourceKeyBytes << ","
           << "\"mslLibraryCompileTransientSourceBytes\":"
           << metalInventory.hostCaches.mslLibraryCompileTransientSourceBytes
           << ","
           << "\"sparseBufferPageTableBytes\":"
           << metalInventory.hostCaches.sparseBufferPageTableBytes << ","
           << "\"textureBufferExpansionMetalBuffers\":"
           << metalInventory.hostCaches.textureBufferExpansionMetalBuffers
           << ","
           << "\"textureBufferExpansionMetalBufferBytes\":"
           << metalInventory.hostCaches.textureBufferExpansionMetalBufferBytes
           << ","
           << "\"imageAtomicSidecars\":"
           << metalInventory.hostCaches.imageAtomicSidecars << ","
           << "\"imageAtomicSidecarBytes\":"
           << metalInventory.hostCaches.imageAtomicSidecarBytes << ","
           << "\"sparseTextureHeaps\":"
           << metalInventory.hostCaches.sparseTextureHeaps << ","
           << "\"sparseTextureHeapBytes\":"
           << metalInventory.hostCaches.sparseTextureHeapBytes << ","
           << "\"sparseStorageImageSidecars\":"
           << metalInventory.hostCaches.sparseStorageImageSidecars << ","
           << "\"sparseStorageImageSidecarBytes\":"
           << metalInventory.hostCaches.sparseStorageImageSidecarBytes << ","
           << "\"multisampleStorageImageSidecars\":"
           << metalInventory.hostCaches.multisampleStorageImageSidecars
           << ","
           << "\"multisampleStorageImageSidecarBytes\":"
           << metalInventory.hostCaches.multisampleStorageImageSidecarBytes
           << "}"
           << "},";
    {
        const auto& depth32f = metalInventory.depth32fReadback;
        stream << "\"depth32fReadback\":{"
               << "\"readbackCalls\":" << depth32f.readbackCalls << ","
               << "\"readbackDepth32FCalls\":"
               << depth32f.readbackDepth32FCalls << ","
               << "\"readbackDepth32FS8Calls\":"
               << depth32f.readbackDepth32FS8Calls << ","
               << "\"readbackRawBytes\":" << depth32f.readbackRawBytes << ","
               << "\"readbackRawMaxBytes\":"
               << depth32f.readbackRawMaxBytes << ","
               << "\"readbackStagingCalls\":"
               << depth32f.readbackStagingCalls << ","
               << "\"readbackStagingBytes\":"
               << depth32f.readbackStagingBytes << ","
               << "\"readbackStagingMaxBytes\":"
               << depth32f.readbackStagingMaxBytes << ","
               << "\"readbackConsumerSyncCalls\":"
               << depth32f.readbackConsumerSyncCalls << ","
               << "\"readbackConsumerRgba8SubImageCalls\":"
               << depth32f.readbackConsumerRgba8SubImageCalls << ","
               << "\"readbackConsumerAttachmentCalls\":"
               << depth32f.readbackConsumerAttachmentCalls << ","
               << "\"readbackConsumerOtherCalls\":"
               << depth32f.readbackConsumerOtherCalls << ","
               << "\"syncCalls\":" << depth32f.syncCalls << ","
               << "\"syncSuccesses\":" << depth32f.syncSuccesses << ","
               << "\"syncFailures\":" << depth32f.syncFailures << ","
               << "\"syncNativeBytes\":" << depth32f.syncNativeBytes << ","
               << "\"syncNativeMaxBytes\":"
               << depth32f.syncNativeMaxBytes << ","
               << "\"syncDepthValueBytes\":"
               << depth32f.syncDepthValueBytes << ","
               << "\"syncDepthValueMaxBytes\":"
               << depth32f.syncDepthValueMaxBytes << ","
               << "\"syncSlices\":" << depth32f.syncSlices << ","
               << "\"rgba8SubImageCalls\":"
               << depth32f.rgba8SubImageCalls << ","
               << "\"rgba8SubImageSuccesses\":"
               << depth32f.rgba8SubImageSuccesses << ","
               << "\"rgba8SubImageFailures\":"
               << depth32f.rgba8SubImageFailures << ","
               << "\"rgba8SubImageOutputBytes\":"
               << depth32f.rgba8SubImageOutputBytes << ","
               << "\"rgba8SubImageDepthValueBytes\":"
               << depth32f.rgba8SubImageDepthValueBytes << ","
               << "\"rgba8SubImageSlices\":"
               << depth32f.rgba8SubImageSlices
               << "},";
    }

    // ── Pipeline cache metrics ──
    // Entries remains the lifetime success count for compatibility with
    // existing tooling. Live retained pipeline objects are reported under
    // `metalResources.renderPipelines`.
    //
    // Phase 8X Group 4d follow-up⁴ — `buildAttempts` and `buildFailures` are
    // emitted alongside hits/misses so BAR-side tooling can disambiguate
    // {hits:0,misses:0}: attempts==0 means "translated path never reached
    // the build branch" (one of the four pre-encode gates fired); attempts>0
    // with failures==attempts means "build branch ran every time and Metal
    // rejected the result every time" (the encode-failed gate). Invariant
    // after every draw: buildAttempts == misses + buildFailures.
    const std::uint64_t pipelineEntries = pipelineCacheMisses;
    const double averageBuildMillis = pipelineCacheMisses > 0
        ? pipelineCumulativeBuildMillis / static_cast<double>(pipelineCacheMisses)
        : 0.0;
    stream << "\"glCallCensus\":";
    coverageStore_.appendCallCensusJson(stream, 48);
    stream << ",";
    stream << "\"pipelineCache\":{"
           << "\"entries\":" << pipelineEntries << ","
           << "\"hits\":" << pipelineCacheHits << ","
           << "\"misses\":" << pipelineCacheMisses << ","
           << "\"buildAttempts\":" << pipelineBuildAttempts << ","
           << "\"buildFailures\":" << pipelineBuildFailures << ","
           << "\"averageBuildMillis\":" << averageBuildMillis << ","
           << "\"cacheLimits\":{"
           << "\"mslLibraries\":" << metalInventory.cacheLimitMslLibraryEntries << ","
           << "\"translatedDrawPlans\":"
           << metalInventory.cacheLimitTranslatedDrawPlans << ","
           << "\"translatedDrawMSLSlots\":"
           << metalInventory.cacheLimitTranslatedDrawMSLSlots << ","
           << "\"translatedSampleMaskSlots\":"
           << metalInventory.cacheLimitTranslatedSampleMaskSlots << ","
           << "\"renderPsoTotal\":"
           << metalInventory.cacheLimitRenderPsoTotal << ","
           << "\"renderPsoPerProgram\":"
           << metalInventory.cacheLimitRenderPsoPerProgram << ","
           << "\"gsPassThroughPsoPerProgram\":"
           << metalInventory.cacheLimitGsPassThroughPsoPerProgram << ","
           << "\"tessVertexComputePsoPerProgram\":"
           << metalInventory.cacheLimitTessVertexComputePsoPerProgram << ","
           << "\"vsTfComputePsoPerProgram\":"
           << metalInventory.cacheLimitVsTfComputePsoPerProgram << ","
           << "\"gsVsComputePsoPerProgram\":"
           << metalInventory.cacheLimitGsVsComputePsoPerProgram
           << "},"
           << "\"evictions\":{"
           << "\"mslLibraries\":" << metalInventory.cacheEvictionsMslLibraries << ","
           << "\"translatedDrawMSLSlots\":"
           << metalInventory.cacheEvictionsTranslatedDrawMSLSlots << ","
           << "\"translatedSampleMaskSlots\":"
           << metalInventory.cacheEvictionsTranslatedSampleMaskSlots << ","
           << "\"renderPsoGlobal\":"
           << metalInventory.cacheEvictionsRenderPsoGlobal << ","
           << "\"renderPso\":" << metalInventory.cacheEvictionsRenderPso << ","
           << "\"gsPassThroughPso\":"
           << metalInventory.cacheEvictionsGsPassThroughPso << ","
           << "\"tessVertexComputePso\":"
           << metalInventory.cacheEvictionsTessVertexComputePso << ","
           << "\"vsTfComputePso\":"
           << metalInventory.cacheEvictionsVsTfComputePso << ","
           << "\"gsVsComputePso\":"
           << metalInventory.cacheEvictionsGsVsComputePso
           << "},"
           << "\"liveEntries\":{"
           << "\"mslLibraries\":" << metalInventory.cacheLiveMslLibraries << ","
           << "\"translatedDrawMSLSlots\":"
           << metalInventory.cacheLiveTranslatedDrawMSLSlots << ","
           << "\"translatedSampleMaskSlots\":"
           << metalInventory.cacheLiveTranslatedSampleMaskSlots << ","
           << "\"translatedDrawPlans\":"
           << metalInventory.cacheLiveTranslatedDrawPlans << ","
           << "\"translatedDrawPlanBuckets\":"
           << metalInventory.cacheLiveTranslatedDrawPlanBuckets << ","
           << "\"translatedDrawPlanApproxBytes\":"
           << metalInventory.cacheLiveTranslatedDrawPlanApproxBytes << ","
           << "\"renderPsoTotal\":"
           << metalInventory.cacheLiveRenderPsoTotal << ","
           << "\"renderPso\":" << metalInventory.cacheLiveRenderPso << ","
           << "\"gsPassThroughPso\":"
           << metalInventory.cacheLiveGsPassThroughPso << ","
           << "\"tessVertexComputePso\":"
           << metalInventory.cacheLiveTessVertexComputePso << ","
           << "\"vsTfComputePso\":"
           << metalInventory.cacheLiveVsTfComputePso << ","
           << "\"gsVsComputePso\":"
           << metalInventory.cacheLiveGsVsComputePso
           << "},"
           << "\"highWater\":{"
           << "\"renderPsoTotal\":"
           << metalInventory.cacheHighWaterRenderPsoTotal
           << "},"
           << "\"topRenderPsoPrograms\":{"
           << "\"limit\":" << metalInventory.renderPsoProgramHotspotLimit << ","
           << "\"rows\":" << metalInventory.renderPsoProgramHotspotRows << ","
           << "\"truncated\":"
           << metalInventory.renderPsoProgramHotspotsTruncated << ","
           << "\"programs\":[";
    for (std::size_t i = 0;
         i < metalInventory.topRenderPsoPrograms.size(); ++i) {
        if (i != 0) {
            stream << ",";
        }
        const auto& row = metalInventory.topRenderPsoPrograms[i];
        stream << "{"
               << "\"program\":" << row.program << ","
               << "\"renderPsoLive\":" << row.renderPsoLive << ","
               << "\"renderPsoHighWater\":" << row.renderPsoHighWater << ","
               << "\"renderPsoHits\":" << row.renderPsoHits << ","
               << "\"renderPsoMisses\":" << row.renderPsoMisses << ","
               << "\"renderPsoEvictions\":" << row.renderPsoEvictions << ","
               << "\"renderPsoGlobalEvictions\":"
               << row.renderPsoGlobalEvictions << ","
               << "\"renderPsoLastUseMin\":" << row.renderPsoLastUseMin << ","
               << "\"renderPsoLastUseMax\":" << row.renderPsoLastUseMax << ","
               << "\"renderPsoScalarMirrorPresent\":"
               << row.renderPsoScalarMirrorPresent << ","
               << "\"gsPassThroughPsoLive\":"
               << row.gsPassThroughPsoLive << ","
               << "\"gsPassThroughPsoHighWater\":"
               << row.gsPassThroughPsoHighWater << ","
               << "\"gsPassThroughPsoHits\":"
               << row.gsPassThroughPsoHits << ","
               << "\"gsPassThroughPsoMisses\":"
               << row.gsPassThroughPsoMisses << ","
               << "\"gsPassThroughPsoEvictions\":"
               << row.gsPassThroughPsoEvictions << ","
               << "\"gsPassThroughPsoGlobalEvictions\":"
               << row.gsPassThroughPsoGlobalEvictions << ","
               << "\"gsPassThroughPsoLastUseMin\":"
               << row.gsPassThroughPsoLastUseMin << ","
               << "\"gsPassThroughPsoLastUseMax\":"
               << row.gsPassThroughPsoLastUseMax << ","
               << "\"gsPassThroughPsoScalarMirrorPresent\":"
               << row.gsPassThroughPsoScalarMirrorPresent << ","
               << "\"vertexSourceHash\":\""
               << jsonEscape(row.vertexSourceHash) << "\","
               << "\"fragmentSourceHash\":\""
               << jsonEscape(row.fragmentSourceHash) << "\""
               << "}";
    }
    stream << "]}"
           << "},";

    // ── Shader translation log ──
    {
        std::lock_guard<std::mutex> lock(translationMutex_);
        stream << "\"shaderTranslations\":[";
        for (std::size_t i = 0; i < shaderTranslations_.size(); ++i) {
            if (i != 0) stream << ",";
            const auto& rec = shaderTranslations_[i];
            stream << "{"
                   << "\"id\":\"" << jsonEscape(rec.id) << "\","
                   << "\"stage\":\"" << jsonEscape(rec.stage) << "\","
                   << "\"sourceHash\":\"" << jsonEscape(rec.sourceHash) << "\","
                   << "\"vertexSourceHash\":\"" << jsonEscape(rec.vertexSourceHash) << "\","
                   << "\"fragmentSourceHash\":\"" << jsonEscape(rec.fragmentSourceHash) << "\","
                   << "\"glslangLog\":\"" << jsonEscape(rec.glslangLog) << "\","
                   << "\"mslPreview\":\"" << jsonEscape(rec.mslPreview) << "\","
                   << "\"success\":" << (rec.success ? "true" : "false")
                   << "}";
        }
        stream << "],";
    }

    // ── GL error stream ──
    // Ring buffer of the last 64 distinct (function, error enum) pairs seen by
    // recordValidationError() or recordUnimplemented(). Consecutive duplicates
    // collapse into a single record with a `count` field so a single frame of
    // unimplemented-stub spam cannot wipe older context from the ring.
    {
        std::lock_guard<std::mutex> lock(errorLogMutex_);
        stream << "\"errorLog\":[";
        for (std::size_t i = 0; i < errorLog_.size(); ++i) {
            if (i != 0) stream << ",";
            const auto& rec = errorLog_[i];
            stream << "{"
                   << "\"function\":\"" << jsonEscape(rec.function) << "\","
                   << "\"errorEnum\":" << rec.errorEnum << ","
                   << "\"message\":\"" << jsonEscape(rec.message) << "\","
                   << "\"count\":" << rec.count
                   << "}";
        }
        stream << "]";
    }

    stream << "}";

    const std::string payload = stream.str();
    const std::size_t required = payload.size() + 1;
    if (out == nullptr || cap == 0) {
        return required;
    }
    const std::size_t bytesToCopy = std::min(required - 1, cap - 1);
    std::memcpy(out, payload.data(), bytesToCopy);
    out[bytesToCopy] = '\0';
    return required;
}

std::size_t Runtime::writeLiveDiagnosticsJSON(char* out, std::size_t cap) {
    // Lightweight poll-friendly subset of writeDiagnosticsJSON. Skips the
    // object-store inventory walk entirely so the cost is bounded by the size
    // of the ring buffers (32 shader translations + 64 error records) plus
    // a single pipelineCacheMetrics() read.
    //
    // Locks are taken in sequence — not nested — so this entry point is safe
    // to call from any thread concurrently with any other diagnostics path.

    // 1. Pipeline cache metrics (held briefly).
    std::uint64_t pipelineCacheHits = 0;
    std::uint64_t pipelineCacheMisses = 0;
    std::uint64_t pipelineBuildAttempts = 0;
    std::uint64_t pipelineBuildFailures = 0;
    double pipelineCumulativeBuildMillis = 0.0;
    bool haveMetrics = false;
    bool contextIsLive = false;
    std::string rendererCopy;
    {
        std::lock_guard<std::mutex> contextLock(contextMutex_);
        rendererCopy = rendererString_;
        GLContext* const currentContext = diagnosticContextLocked();
        contextIsLive = isContextLiveLocked(currentContext);
        if (contextIsLive) {
            const auto m = currentContext->pipelineCacheMetrics();
            pipelineCacheHits = m.hits;
            pipelineCacheMisses = m.misses;
            pipelineBuildAttempts = m.buildAttempts;
            pipelineBuildFailures = m.buildFailures;
            pipelineCumulativeBuildMillis = m.cumulativeBuildMillis;
            haveMetrics = true;
        } else if (lastKnownInventory_.valid) {
            pipelineCacheHits = lastKnownInventory_.pipelineCacheHits;
            pipelineCacheMisses = lastKnownInventory_.pipelineCacheMisses;
            pipelineBuildAttempts = lastKnownInventory_.pipelineBuildAttempts;
            pipelineBuildFailures = lastKnownInventory_.pipelineBuildFailures;
            pipelineCumulativeBuildMillis = lastKnownInventory_.pipelineCumulativeBuildMillis;
            haveMetrics = true;
        }
    }

    std::ostringstream stream;
    stream << "{";
    stream << "\"renderer\":\"" << jsonEscape(rendererCopy) << "\",";
    stream << "\"hasCurrentContext\":" << (contextIsLive ? "true" : "false") << ",";
    stream << "\"metricsSource\":\""
           << (contextIsLive ? "live" : (haveMetrics ? "post-mortem-snapshot" : "empty"))
           << "\",";

    // Phase 8X Group 4d follow-up⁴ — see writeDiagnosticsJSON for the full
    // rationale on the buildAttempts/buildFailures emission.
    const std::uint64_t pipelineEntries = pipelineCacheMisses;
    const double averageBuildMillis = pipelineCacheMisses > 0
        ? pipelineCumulativeBuildMillis / static_cast<double>(pipelineCacheMisses)
        : 0.0;
    stream << "\"glCallCensus\":";
    coverageStore_.appendCallCensusJson(stream, 48);
    stream << ",";
    stream << "\"pipelineCache\":{"
           << "\"entries\":" << pipelineEntries << ","
           << "\"hits\":" << pipelineCacheHits << ","
           << "\"misses\":" << pipelineCacheMisses << ","
           << "\"buildAttempts\":" << pipelineBuildAttempts << ","
           << "\"buildFailures\":" << pipelineBuildFailures << ","
           << "\"averageBuildMillis\":" << averageBuildMillis
           << "},";

    // 2. Shader translations (held briefly, in isolation).
    {
        std::lock_guard<std::mutex> lock(translationMutex_);
        stream << "\"shaderTranslations\":[";
        for (std::size_t i = 0; i < shaderTranslations_.size(); ++i) {
            if (i != 0) stream << ",";
            const auto& rec = shaderTranslations_[i];
            stream << "{"
                   << "\"id\":\"" << jsonEscape(rec.id) << "\","
                   << "\"stage\":\"" << jsonEscape(rec.stage) << "\","
                   << "\"sourceHash\":\"" << jsonEscape(rec.sourceHash) << "\","
                   << "\"vertexSourceHash\":\"" << jsonEscape(rec.vertexSourceHash) << "\","
                   << "\"fragmentSourceHash\":\"" << jsonEscape(rec.fragmentSourceHash) << "\","
                   << "\"glslangLog\":\"" << jsonEscape(rec.glslangLog) << "\","
                   << "\"mslPreview\":\"" << jsonEscape(rec.mslPreview) << "\","
                   << "\"success\":" << (rec.success ? "true" : "false")
                   << "}";
        }
        stream << "],";
    }

    // 3. Error log (held briefly, in isolation).
    {
        std::lock_guard<std::mutex> lock(errorLogMutex_);
        stream << "\"errorLog\":[";
        for (std::size_t i = 0; i < errorLog_.size(); ++i) {
            if (i != 0) stream << ",";
            const auto& rec = errorLog_[i];
            stream << "{"
                   << "\"function\":\"" << jsonEscape(rec.function) << "\","
                   << "\"errorEnum\":" << rec.errorEnum << ","
                   << "\"message\":\"" << jsonEscape(rec.message) << "\","
                   << "\"count\":" << rec.count
                   << "}";
        }
        stream << "]";
    }

    stream << "}";

    const std::string payload = stream.str();
    const std::size_t required = payload.size() + 1;
    if (out == nullptr || cap == 0) {
        return required;
    }
    const std::size_t bytesToCopy = std::min(required - 1, cap - 1);
    std::memcpy(out, payload.data(), bytesToCopy);
    out[bytesToCopy] = '\0';
    return required;
}

CoverageStore& Runtime::coverageStore() {
    return coverageStore_;
}

TraceLog& Runtime::traceLog() {
    return traceLog_;
}

namespace impl {

void APIENTRY glClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    auto* context = requireCurrentContext("glClearColor");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [red, green, blue, alpha] { glClearColor(red, green, blue, alpha); })) {
        return;
    }
    context->setClearColor(red, green, blue, alpha);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glClearColor,
        kBootstrapTestId,
        "Animated clear loop drives the Metal-backed default framebuffer."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace(
        "glClearColor(" + formatFloat(red) + ", " + formatFloat(green) + ", " + formatFloat(blue) + ", " + formatFloat(alpha) + ")"
    );
}

void APIENTRY glClearColorIiEXT(GLint red, GLint green, GLint blue, GLint alpha) {
    auto* context = requireCurrentContext("glClearColorIiEXT");
    if (context == nullptr) {
        return;
    }
    context->setClearColorI(red, green, blue, alpha);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glClearColorIiEXT,
        kPhaseAStateTestId,
        "EXT_texture_integer signed integer clear-color state is live."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace(
        "glClearColorIiEXT(" + std::to_string(red) + ", " +
        std::to_string(green) + ", " + std::to_string(blue) + ", " +
        std::to_string(alpha) + ")"
    );
}

void APIENTRY glClearColorIuiEXT(GLuint red, GLuint green, GLuint blue, GLuint alpha) {
    auto* context = requireCurrentContext("glClearColorIuiEXT");
    if (context == nullptr) {
        return;
    }
    context->setClearColorUI(red, green, blue, alpha);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glClearColorIuiEXT,
        kPhaseAStateTestId,
        "EXT_texture_integer unsigned integer clear-color state is live."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace(
        "glClearColorIuiEXT(" + std::to_string(red) + ", " +
        std::to_string(green) + ", " + std::to_string(blue) + ", " +
        std::to_string(alpha) + ")"
    );
}

void APIENTRY glClear(GLbitfield mask) {
    auto* context = requireCurrentContext("glClear");
    if (context == nullptr) {
        return;
    }
    constexpr GLbitfield validMask = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT;
    if ((mask & ~validMask) != 0) {
        recordValidationError(context, "glClear", GL_INVALID_VALUE, "mask contains unsupported bits");
        return;
    }
    context->clear(mask);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glClear,
        kBootstrapTestId,
        "Bootstrap clear path encodes a Metal render pass and presents it."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glClear(mask=" + std::to_string(mask) + ")");
}

void APIENTRY glClearDepth(GLdouble depth) {
    auto* context = requireCurrentContext("glClearDepth");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [depth] { glClearDepth(depth); })) {
        return;
    }
    context->setClearDepth(depth);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glClearDepth,
        "phase-a.read-pixels",
        "Default framebuffer depth clear state is tracked."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glClearDepth(" + formatFloat(static_cast<GLfloat>(depth)) + ")");
}

void APIENTRY glClearStencil(GLint stencil) {
    auto* context = requireCurrentContext("glClearStencil");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [stencil] { glClearStencil(stencil); })) {
        return;
    }
    context->setClearStencil(stencil);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glClearStencil,
        "phase-a.read-pixels",
        "Default framebuffer stencil clear state is tracked."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glClearStencil(" + std::to_string(stencil) + ")");
}

void APIENTRY glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    auto* context = requireCurrentContext("glViewport");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [x, y, width, height] { glViewport(x, y, width, height); })) {
        return;
    }
    if (width < 0 || height < 0) {
        recordValidationError(context, "glViewport", GL_INVALID_VALUE, "width and height must be non-negative");
        return;
    }
    context->setViewport(x, y, width, height);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glViewport,
        kBootstrapTestId,
        "Viewport updates drive the CAMetalLayer drawable size."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace(
        "glViewport(" + std::to_string(x) + ", " + std::to_string(y) + ", "
        + std::to_string(width) + ", " + std::to_string(height) + ")"
    );
}

void APIENTRY glScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    auto* context = requireCurrentContext("glScissor");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [x, y, width, height] { glScissor(x, y, width, height); })) {
        return;
    }
    if (width < 0 || height < 0) {
        recordValidationError(context, "glScissor", GL_INVALID_VALUE, "width and height must be non-negative");
        return;
    }
    context->setScissor(x, y, width, height);
    markStateFunction(FunctionId::glScissor, "Scissor box state is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace(
        "glScissor(" + std::to_string(x) + ", " + std::to_string(y) + ", "
        + std::to_string(width) + ", " + std::to_string(height) + ")"
    );
}

void APIENTRY glDepthRange(GLdouble nearValue, GLdouble farValue) {
    auto* context = requireCurrentContext("glDepthRange");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [nearValue, farValue] { glDepthRange(nearValue, farValue); })) {
        return;
    }
    context->setDepthRange(nearValue, farValue);
    markStateFunction(FunctionId::glDepthRange, "Depth range state is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace(
        "glDepthRange(" + formatFloat(static_cast<GLfloat>(nearValue)) + ", "
        + formatFloat(static_cast<GLfloat>(farValue)) + ")"
    );
}

void APIENTRY glDepthRangef(GLfloat nearValue, GLfloat farValue) {
    auto* context = requireCurrentContext("glDepthRangef");
    if (context == nullptr) {
        return;
    }
    context->setDepthRange(nearValue, farValue);
    markStateFunction(FunctionId::glDepthRangef, "Depth range float alias updates the canonical state.");
    Runtime::shared().recordBootstrapTrace(
        "glDepthRangef(" + formatFloat(nearValue) + ", " + formatFloat(farValue) + ")"
    );
}

void APIENTRY glFlush(void) {
    auto* context = requireCurrentContext("glFlush");
    if (context == nullptr) {
        return;
    }
    context->flush();
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glFlush,
        kBootstrapTestId,
        "Bootstrap flush presents the pending CAMetalLayer drawable."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glFlush()");
}

void APIENTRY glReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels) {
    auto* context = requireCurrentContext("glReadPixels");
    if (context == nullptr) {
        return;
    }
    context->readPixelsClient(x, y, width, height, format, type, pixels);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glReadPixels,
        "phase-a.read-pixels",
        "RGBA/UNSIGNED_BYTE readback drives golden capture."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace(
        "glReadPixels(" + std::to_string(width) + "x" + std::to_string(height) + ")"
    );
}

void APIENTRY glGetFragmentShadingRatesEXT(GLsizei samples, GLsizei maxCount, GLsizei* count, GLenum* shadingRates) {
    auto* context = requireCurrentContext("glGetFragmentShadingRatesEXT");
    if (context == nullptr) {
        return;
    }
    if (!context->getFragmentShadingRatesEXT(samples, maxCount, count, shadingRates)) {
        return;
    }
    markStateFunction(
        FunctionId::glGetFragmentShadingRatesEXT,
        "GL_EXT_fragment_shading_rate reports base Metal-supported rates."
    );
    Runtime::shared().recordBootstrapTrace("glGetFragmentShadingRatesEXT(" + std::to_string(samples) + ")");
}

void APIENTRY glShadingRateEXT(GLenum rate) {
    auto* context = requireCurrentContext("glShadingRateEXT");
    if (context == nullptr) {
        return;
    }
    if (!context->shadingRateEXT(rate)) {
        return;
    }
    markStateFunction(FunctionId::glShadingRateEXT, "GL_EXT_fragment_shading_rate draw-call rate is tracked.");
    Runtime::shared().recordBootstrapTrace("glShadingRateEXT(" + std::to_string(rate) + ")");
}

void APIENTRY glShadingRateCombinerOpsEXT(GLenum combinerOp0, GLenum combinerOp1) {
    auto* context = requireCurrentContext("glShadingRateCombinerOpsEXT");
    if (context == nullptr) {
        return;
    }
    if (!context->shadingRateCombinerOpsEXT(combinerOp0, combinerOp1)) {
        return;
    }
    markStateFunction(
        FunctionId::glShadingRateCombinerOpsEXT,
        "GL_EXT_fragment_shading_rate combiner ops track attachment-side non-trivial ops; primitive remains gated."
    );
    Runtime::shared().recordBootstrapTrace("glShadingRateCombinerOpsEXT()");
}

void APIENTRY glFramebufferShadingRateEXT(GLenum target,
                                          GLenum attachment,
                                          GLuint texture,
                                          GLint baseLayer,
                                          GLsizei numLayers,
                                          GLsizei texelWidth,
                                          GLsizei texelHeight) {
    auto* context = requireCurrentContext("glFramebufferShadingRateEXT");
    if (context == nullptr) {
        return;
    }
    (void)context->framebufferShadingRateEXT(
        target,
        attachment,
        texture,
        baseLayer,
        numLayers,
        texelWidth,
        texelHeight
    );
}

void APIENTRY glGetBooleanv(GLenum pname, GLboolean* data) {
    auto* context = requireCurrentContext("glGetBooleanv");
    if (context == nullptr) {
        return;
    }
    // GL_AMD_framebuffer_multisample_advanced: its limits and its modes,
    // NUM_SUPPORTED_MULTISAMPLE_MODES_AMD triples.
    {
        GLint64 values[kMultisampleAdvancedMaxValues] = {};
        if (const int n = multisampleAdvancedValues(context, pname, values)) {
            for (int i = 0; data != nullptr && i < n; ++i) data[i] = values[i] != 0 ? GL_TRUE : GL_FALSE;
            return;
        }
    }
    // GL_EXT_memory_object / GL_EXT_semaphore: NUM_DEVICE_UUIDS_EXT.
    GLint64 externalObjectsValue = 0;
    if (queryExternalObjectsState(pname, externalObjectsValue)) {
        if (data != nullptr) data[0] = externalObjectsValue != 0 ? GL_TRUE : GL_FALSE;
    } else {
        (void)context->queryBoolean(pname, data);
    }
    markStateFunction(FunctionId::glGetBooleanv, "Boolean state and capability queries route through the context.");
    Runtime::shared().recordBootstrapTrace("glGetBooleanv(" + std::to_string(pname) + ")");
}

void APIENTRY glGetIntegerv(GLenum pname, GLint* data) {
    auto* context = requireCurrentContext("glGetIntegerv");
    if (context == nullptr) {
        return;
    }
    // GL_AMD_framebuffer_multisample_advanced: its limits and its modes,
    // NUM_SUPPORTED_MULTISAMPLE_MODES_AMD triples.
    {
        GLint64 values[kMultisampleAdvancedMaxValues] = {};
        if (const int n = multisampleAdvancedValues(context, pname, values)) {
            for (int i = 0; data != nullptr && i < n; ++i) data[i] = static_cast<GLint>(values[i]);
            return;
        }
    }
    // GL_EXT_memory_object / GL_EXT_semaphore: NUM_DEVICE_UUIDS_EXT.
    GLint64 externalObjectsValue = 0;
    if (queryExternalObjectsState(pname, externalObjectsValue)) {
        if (data != nullptr) data[0] = static_cast<GLint>(externalObjectsValue);
    } else {
        (void)context->queryInteger(pname, data);
    }
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glGetIntegerv,
        "phase-a.capabilities",
        "Capability integer queries route through GLCapabilities."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glGetIntegerv(" + std::to_string(pname) + ")");
}

void APIENTRY glGetInteger64v(GLenum pname, GLint64* data) {
    auto* context = requireCurrentContext("glGetInteger64v");
    if (context == nullptr) {
        return;
    }
    // GL_AMD_framebuffer_multisample_advanced: its limits and its modes,
    // NUM_SUPPORTED_MULTISAMPLE_MODES_AMD triples.
    {
        GLint64 values[kMultisampleAdvancedMaxValues] = {};
        if (const int n = multisampleAdvancedValues(context, pname, values)) {
            for (int i = 0; data != nullptr && i < n; ++i) data[i] = values[i];
            return;
        }
    }
    // GL_EXT_memory_object / GL_EXT_semaphore: NUM_DEVICE_UUIDS_EXT.
    GLint64 externalObjectsValue = 0;
    if (queryExternalObjectsState(pname, externalObjectsValue)) {
        if (data != nullptr) data[0] = externalObjectsValue;
    } else {
        (void)context->queryInteger64(pname, data);
    }
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glGetInteger64v,
        "phase-a.capabilities",
        "Capability integer64 queries route through GLCapabilities."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glGetInteger64v(" + std::to_string(pname) + ")");
}

void APIENTRY glGetFloatv(GLenum pname, GLfloat* data) {
    auto* context = requireCurrentContext("glGetFloatv");
    if (context == nullptr) {
        return;
    }
    // GL_AMD_framebuffer_multisample_advanced: its limits and its modes,
    // NUM_SUPPORTED_MULTISAMPLE_MODES_AMD triples.
    {
        GLint64 values[kMultisampleAdvancedMaxValues] = {};
        if (const int n = multisampleAdvancedValues(context, pname, values)) {
            for (int i = 0; data != nullptr && i < n; ++i) data[i] = static_cast<GLfloat>(values[i]);
            return;
        }
    }
    // GL_EXT_memory_object / GL_EXT_semaphore: NUM_DEVICE_UUIDS_EXT.
    GLint64 externalObjectsValue = 0;
    if (queryExternalObjectsState(pname, externalObjectsValue)) {
        if (data != nullptr) data[0] = static_cast<GLfloat>(externalObjectsValue);
    } else {
        (void)context->queryFloat(pname, data);
    }
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glGetFloatv,
        "phase-a.capabilities",
        "Capability float queries route through GLCapabilities."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glGetFloatv(" + std::to_string(pname) + ")");
}

void APIENTRY glGetDoublev(GLenum pname, GLdouble* data) {
    auto* context = requireCurrentContext("glGetDoublev");
    if (context == nullptr) {
        return;
    }
    // GL_AMD_framebuffer_multisample_advanced: its limits and its modes,
    // NUM_SUPPORTED_MULTISAMPLE_MODES_AMD triples.
    {
        GLint64 values[kMultisampleAdvancedMaxValues] = {};
        if (const int n = multisampleAdvancedValues(context, pname, values)) {
            for (int i = 0; data != nullptr && i < n; ++i) data[i] = static_cast<GLdouble>(values[i]);
            return;
        }
    }
    // GL_EXT_memory_object / GL_EXT_semaphore: NUM_DEVICE_UUIDS_EXT.
    GLint64 externalObjectsValue = 0;
    if (queryExternalObjectsState(pname, externalObjectsValue)) {
        if (data != nullptr) data[0] = static_cast<GLdouble>(externalObjectsValue);
    } else {
        (void)context->queryDouble(pname, data);
    }
    markStateFunction(FunctionId::glGetDoublev, "Double state and capability queries route through the context.");
    Runtime::shared().recordBootstrapTrace("glGetDoublev(" + std::to_string(pname) + ")");
}

void APIENTRY glGenBuffers(GLsizei n, GLuint* buffers) {
    auto* context = requireCurrentContext("glGenBuffers");
    if (context == nullptr) {
        return;
    }
    if (context->genBuffers(n, buffers)) {
        markBufferFunction(FunctionId::glGenBuffers, "Buffer names are generated in the object store.");
        Runtime::shared().recordBootstrapTrace("glGenBuffers(" + std::to_string(n) + ")");
    }
}

void APIENTRY glDeleteBuffers(GLsizei n, const GLuint* buffers) {
    auto* context = requireCurrentContext("glDeleteBuffers");
    if (context == nullptr) {
        return;
    }
    if (context->deleteBuffers(n, buffers)) {
        markBufferFunction(FunctionId::glDeleteBuffers, "Buffer names are deleted and stale bindings are cleared.");
        Runtime::shared().recordBootstrapTrace("glDeleteBuffers(" + std::to_string(n) + ")");
    }
}

GLboolean APIENTRY glIsBuffer(GLuint buffer) {
    auto* context = requireCurrentContext("glIsBuffer");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markBufferFunction(FunctionId::glIsBuffer, "Buffer object existence queries are live.");
    Runtime::shared().recordBootstrapTrace("glIsBuffer(" + std::to_string(buffer) + ")");
    return context->isBuffer(buffer) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindBuffer(GLenum target, GLuint buffer) {
    auto* context = requireCurrentContext("glBindBuffer");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glBindBuffer", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (context->bindBuffer(target, buffer)) {
        markBufferFunction(FunctionId::glBindBuffer, "Generic buffer binding points are tracked.");
        Runtime::shared().recordBootstrapTrace("glBindBuffer(" + std::to_string(target) + ", " + std::to_string(buffer) + ")");
    }
}

void APIENTRY glBindBufferBase(GLenum target, GLuint index, GLuint buffer) {
    auto* context = requireCurrentContext("glBindBufferBase");
    if (context == nullptr) {
        return;
    }
    if (!isValidIndexedBufferTarget(target)) {
        recordValidationError(context, "glBindBufferBase", GL_INVALID_ENUM, "target is not an indexed buffer binding point");
        return;
    }
    if (index >= maxIndexedBindings(target)) {
        recordValidationError(context, "glBindBufferBase", GL_INVALID_VALUE, "binding index exceeds maximum for target");
        return;
    }
    // Sprint 7 #9 (CKPT65): GL 4.6 §6.1.1 + §13.2.2 — the precise spec
    // restriction is on binding a buffer that's CURRENTLY part of an
    // active (non-paused) TF object's binding points, NOT "any TF
    // active". Tests like `transform_feedback.draw_xfb` switch TF
    // objects via glBindTransformFeedback during paused state and bind
    // buffers to the new TF object's slots — that's spec-allowed. The
    // narrow check we'd ideally do (buffer-bound-to-current-active-TF
    // slot) needs per-TF-object state we don't yet track; relax to
    // "active && !paused" to unblock the cluster while the runtime
    // catches up.
    if (target == GL_TRANSFORM_FEEDBACK_BUFFER &&
        context->isTransformFeedbackActive() &&
        !context->isTransformFeedbackPaused()) {
        recordValidationError(context, "glBindBufferBase", GL_INVALID_OPERATION, "cannot bind transform feedback buffer while transform feedback is actively recording");
        return;
    }
    if (context->bindBufferBase(target, index, buffer)) {
        markBufferFunction(FunctionId::glBindBufferBase, "Indexed buffer-base bindings are tracked.");
        Runtime::shared().recordBootstrapTrace("glBindBufferBase(" + std::to_string(target) + ", " + std::to_string(index) + ")");
    }
}

void APIENTRY glBindBufferRange(GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size) {
    auto* context = requireCurrentContext("glBindBufferRange");
    if (context == nullptr) {
        return;
    }
    if (!isValidIndexedBufferTarget(target)) {
        recordValidationError(context, "glBindBufferRange", GL_INVALID_ENUM, "target is not an indexed buffer binding point");
        return;
    }
    if (index >= maxIndexedBindings(target)) {
        recordValidationError(context, "glBindBufferRange", GL_INVALID_VALUE, "binding index exceeds maximum for target");
        return;
    }
    // Sprint 7 #9 (CKPT65) — see glBindBufferBase rationale above.
    if (target == GL_TRANSFORM_FEEDBACK_BUFFER &&
        context->isTransformFeedbackActive() &&
        !context->isTransformFeedbackPaused()) {
        recordValidationError(context, "glBindBufferRange", GL_INVALID_OPERATION, "cannot bind transform feedback buffer while transform feedback is actively recording");
        return;
    }
    // GL 4.6 §6.1.1: "An INVALID_VALUE error is generated if size is less
    // than or equal to zero." Only `size < 0` was rejected (down in
    // GLContext::bindBufferRange), so a zero-length range bound against a
    // real buffer silently succeeded. The rule is scoped to buffer != 0 here:
    // GLContext::bindBufferOffset and GLContext::bindBufferBase both route
    // their unbind path through bindBufferRange(target, index, 0, 0, 0), and
    // size == 0 is the internal "whole buffer, live size" sentinel.
    if (buffer != 0 && size <= 0) {
        recordValidationError(context, "glBindBufferRange", GL_INVALID_VALUE, "size must be greater than zero");
        return;
    }
    // GL 4.6 §6.1.1: For TRANSFORM_FEEDBACK_BUFFER, offset and size must
    // additionally be word-aligned (multiple of 4).
    if (target == GL_TRANSFORM_FEEDBACK_BUFFER && buffer != 0) {
        if (offset % 4 != 0) {
            recordValidationError(context, "glBindBufferRange", GL_INVALID_VALUE, "offset must be word-aligned for transform feedback buffer");
            return;
        }
        if (size % 4 != 0) {
            recordValidationError(context, "glBindBufferRange", GL_INVALID_VALUE, "size must be word-aligned for transform feedback buffer");
            return;
        }
    }
    if (context->bindBufferRange(target, index, buffer, offset, size)) {
        markBufferFunction(FunctionId::glBindBufferRange, "Indexed buffer-range bindings are tracked.");
        Runtime::shared().recordBootstrapTrace("glBindBufferRange(" + std::to_string(target) + ", " + std::to_string(index) + ")");
    }
}

void APIENTRY glBindBufferOffsetEXT(GLenum target, GLuint index, GLuint buffer, GLintptr offset) {
    auto* context = requireCurrentContext("glBindBufferOffsetEXT");
    if (context == nullptr) return;
    if (!isValidIndexedBufferTarget(target)) {
        recordValidationError(context, "glBindBufferOffsetEXT", GL_INVALID_ENUM, "target is not an indexed buffer binding point");
        return;
    }
    if (index >= maxIndexedBindings(target)) {
        recordValidationError(context, "glBindBufferOffsetEXT", GL_INVALID_VALUE, "binding index exceeds maximum for target");
        return;
    }
    if (target == GL_TRANSFORM_FEEDBACK_BUFFER && context->isTransformFeedbackActive() && !context->isTransformFeedbackPaused()) {
        recordValidationError(context, "glBindBufferOffsetEXT", GL_INVALID_OPERATION, "cannot bind transform feedback buffer while transform feedback is actively recording");
        return;
    }
    if (context->bindBufferOffset(target, index, buffer, offset)) {
        Runtime::shared().recordBootstrapTrace("glBindBufferOffsetEXT(" + std::to_string(target) + ", " + std::to_string(index) + ")");
    }
}

void APIENTRY glBufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage) {
    auto* context = requireCurrentContext("glBufferData");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glBufferData", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (!isValidBufferUsage(usage)) {
        recordValidationError(context, "glBufferData", GL_INVALID_ENUM, "usage is invalid");
        return;
    }
    if (context->bufferData(target, size, data, usage)) {
        markBufferFunction(FunctionId::glBufferData, "Buffer storage is backed by deterministic shadow bytes.");
        Runtime::shared().recordBootstrapTrace("glBufferData(" + std::to_string(target) + ", " + std::to_string(size) + ")");
    }
}

void APIENTRY glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) {
    auto* context = requireCurrentContext("glBufferSubData");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glBufferSubData", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (context->bufferSubData(target, offset, size, data)) {
        markBufferFunction(FunctionId::glBufferSubData, "Buffer subdata writes update deterministic shadow bytes.");
        Runtime::shared().recordBootstrapTrace("glBufferSubData(" + std::to_string(target) + ", " + std::to_string(size) + ")");
    }
}

void APIENTRY glCopyBufferSubData(
    GLenum readTarget,
    GLenum writeTarget,
    GLintptr readOffset,
    GLintptr writeOffset,
    GLsizeiptr size
) {
    auto* context = requireCurrentContext("glCopyBufferSubData");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(readTarget) || !isValidBufferTarget(writeTarget)) {
        recordValidationError(context, "glCopyBufferSubData", GL_INVALID_ENUM, "read or write target is invalid");
        return;
    }
    if (context->copyBufferSubData(readTarget, writeTarget, readOffset, writeOffset, size)) {
        markBufferFunction(FunctionId::glCopyBufferSubData, "Buffer-to-buffer shadow copy is live.");
        Runtime::shared().recordBootstrapTrace("glCopyBufferSubData(" + std::to_string(size) + ")");
    }
}

void APIENTRY glGetBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, void* data) {
    auto* context = requireCurrentContext("glGetBufferSubData");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glGetBufferSubData", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (context->getBufferSubData(target, offset, size, data)) {
        markBufferFunction(FunctionId::glGetBufferSubData, "Buffer readback from shadow storage is live.");
        Runtime::shared().recordBootstrapTrace("glGetBufferSubData(" + std::to_string(target) + ", " + std::to_string(size) + ")");
    }
}

void* APIENTRY glMapBuffer(GLenum target, GLenum access) {
    auto* context = requireCurrentContext("glMapBuffer");
    if (context == nullptr) {
        return nullptr;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glMapBuffer", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return nullptr;
    }
    if (!isValidMapBufferAccess(access)) {
        recordValidationError(context, "glMapBuffer", GL_INVALID_ENUM, "access must be READ_ONLY, WRITE_ONLY, or READ_WRITE");
        return nullptr;
    }
    void* pointer = context->mapBuffer(target, access);
    if (pointer != nullptr) {
        markBufferFunction(FunctionId::glMapBuffer, "Whole-buffer mapping returns a CPU-visible pointer.");
        Runtime::shared().recordBootstrapTrace("glMapBuffer(" + std::to_string(target) + ")");
    }
    return pointer;
}

void* APIENTRY glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access) {
    auto* context = requireCurrentContext("glMapBufferRange");
    if (context == nullptr) {
        return nullptr;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glMapBufferRange", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return nullptr;
    }
    // Access-flag validation is deferred to context->mapBufferRange,
    // which runs the full GL 4.4 §6.3.1 spec-ordered checks — including
    // storage-flag compatibility (INVALID_OPERATION when access bits
    // aren't set in the buffer's storage flags). CTS
    // `buffer_storage.errors` asserts the storage-compat check wins
    // over the "access needs READ/WRITE" check, and having a wrapper
    // pre-check that raises INVALID_VALUE on access=PERSISTENT alone
    // shadows the spec-correct INVALID_OPERATION.
    void* pointer = context->mapBufferRange(target, offset, length, access);
    if (pointer != nullptr) {
        markBufferFunction(FunctionId::glMapBufferRange, "Range mapping returns a CPU-visible pointer.");
        Runtime::shared().recordBootstrapTrace("glMapBufferRange(" + std::to_string(target) + ", " + std::to_string(length) + ")");
    }
    return pointer;
}

GLboolean APIENTRY glUnmapBuffer(GLenum target) {
    auto* context = requireCurrentContext("glUnmapBuffer");
    if (context == nullptr) {
        return GL_FALSE;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glUnmapBuffer", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return GL_FALSE;
    }
    const GLboolean unmapped = context->unmapBuffer(target);
    if (unmapped == GL_TRUE) {
        markBufferFunction(FunctionId::glUnmapBuffer, "Mapped buffer pointers are released and shadow bytes are synchronized.");
        Runtime::shared().recordBootstrapTrace("glUnmapBuffer(" + std::to_string(target) + ")");
    }
    return unmapped;
}

void APIENTRY glFlushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length) {
    auto* context = requireCurrentContext("glFlushMappedBufferRange");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glFlushMappedBufferRange", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (context->flushMappedBufferRange(target, offset, length)) {
        markBufferFunction(FunctionId::glFlushMappedBufferRange, "Explicit mapped-range flush synchronizes the deterministic mirror.");
        Runtime::shared().recordBootstrapTrace("glFlushMappedBufferRange(" + std::to_string(target) + ", " + std::to_string(length) + ")");
    }
}

void APIENTRY glGetBufferParameteriv(GLenum target, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetBufferParameteriv");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glGetBufferParameteriv", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (!isValidBufferParameterPname(pname)) {
        recordValidationError(context, "glGetBufferParameteriv", GL_INVALID_ENUM, "pname is not a supported buffer parameter");
        return;
    }
    if (context->getBufferParameterInteger(target, pname, params)) {
        markBufferFunction(FunctionId::glGetBufferParameteriv, "Buffer integer parameter queries expose size, usage, and map state.");
        Runtime::shared().recordBootstrapTrace("glGetBufferParameteriv(" + std::to_string(target) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetBufferParameteri64v(GLenum target, GLenum pname, GLint64* params) {
    auto* context = requireCurrentContext("glGetBufferParameteri64v");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glGetBufferParameteri64v", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (!isValidBufferParameterPname(pname)) {
        recordValidationError(context, "glGetBufferParameteri64v", GL_INVALID_ENUM, "pname is not a supported buffer parameter");
        return;
    }
    if (context->getBufferParameterInteger64(target, pname, params)) {
        markBufferFunction(FunctionId::glGetBufferParameteri64v, "Buffer integer64 parameter queries expose size and mapped range metadata.");
        Runtime::shared().recordBootstrapTrace("glGetBufferParameteri64v(" + std::to_string(target) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetBufferPointerv(GLenum target, GLenum pname, void** params) {
    auto* context = requireCurrentContext("glGetBufferPointerv");
    if (context == nullptr) {
        return;
    }
    if (!isValidBufferTarget(target)) {
        recordValidationError(context, "glGetBufferPointerv", GL_INVALID_ENUM, "target is not a supported buffer binding point");
        return;
    }
    if (pname != GL_BUFFER_MAP_POINTER) {
        recordValidationError(context, "glGetBufferPointerv", GL_INVALID_ENUM, "pname must be GL_BUFFER_MAP_POINTER");
        return;
    }
    if (context->getBufferPointer(target, pname, params)) {
        markBufferFunction(FunctionId::glGetBufferPointerv, "Mapped buffer pointer queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetBufferPointerv(" + std::to_string(target) + ")");
    }
}

void APIENTRY glGenVertexArrays(GLsizei n, GLuint* arrays) {
    auto* context = requireCurrentContext("glGenVertexArrays");
    if (context == nullptr) {
        return;
    }
    if (context->genVertexArrays(n, arrays)) {
        markVertexInputFunction(FunctionId::glGenVertexArrays, "Vertex-array names are generated in the object store.");
        Runtime::shared().recordBootstrapTrace("glGenVertexArrays(" + std::to_string(n) + ")");
    }
}

void APIENTRY glDeleteVertexArrays(GLsizei n, const GLuint* arrays) {
    auto* context = requireCurrentContext("glDeleteVertexArrays");
    if (context == nullptr) {
        return;
    }
    if (context->deleteVertexArrays(n, arrays)) {
        markVertexInputFunction(FunctionId::glDeleteVertexArrays, "Vertex arrays are deleted and stale bindings are cleared.");
        Runtime::shared().recordBootstrapTrace("glDeleteVertexArrays(" + std::to_string(n) + ")");
    }
}

GLboolean APIENTRY glIsVertexArray(GLuint array) {
    auto* context = requireCurrentContext("glIsVertexArray");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markVertexInputFunction(FunctionId::glIsVertexArray, "Vertex-array object existence queries are live.");
    Runtime::shared().recordBootstrapTrace("glIsVertexArray(" + std::to_string(array) + ")");
    return context->isVertexArray(array) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindVertexArray(GLuint array) {
    auto* context = requireCurrentContext("glBindVertexArray");
    if (context == nullptr) {
        return;
    }
    if (context->bindVertexArray(array)) {
        markVertexInputFunction(FunctionId::glBindVertexArray, "Current vertex-array binding is tracked.");
        Runtime::shared().recordBootstrapTrace("glBindVertexArray(" + std::to_string(array) + ")");
    }
}

void APIENTRY glEnableVertexAttribArray(GLuint index) {
    auto* context = requireCurrentContext("glEnableVertexAttribArray");
    if (context == nullptr) {
        return;
    }
    if (context->enableVertexAttribArray(index, true)) {
        markVertexInputFunction(FunctionId::glEnableVertexAttribArray, "Vertex attribute enable state is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glEnableVertexAttribArray(" + std::to_string(index) + ")");
    }
}

void APIENTRY glDisableVertexAttribArray(GLuint index) {
    auto* context = requireCurrentContext("glDisableVertexAttribArray");
    if (context == nullptr) {
        return;
    }
    if (context->enableVertexAttribArray(index, false)) {
        markVertexInputFunction(FunctionId::glDisableVertexAttribArray, "Vertex attribute disable state is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glDisableVertexAttribArray(" + std::to_string(index) + ")");
    }
}

void APIENTRY glVertexAttribPointer(
    GLuint index,
    GLint size,
    GLenum type,
    GLboolean normalized,
    GLsizei stride,
    const void* pointer
) {
    auto* context = requireCurrentContext("glVertexAttribPointer");
    if (context == nullptr) {
        return;
    }
    if (!isValidVertexAttribPointerType(type)) {
        recordValidationError(context, "glVertexAttribPointer", GL_INVALID_ENUM, "type is not supported for floating-point attribute arrays");
        return;
    }
    // GL 4.6 section 10.3.2: UNSIGNED_INT_10F_11F_11F_REV packs three
    // components; a size that the table of sizes allows (1, 2, 4 or BGRA)
    // with it is INVALID_OPERATION. A size outside that table, or a
    // negative stride, keeps the INVALID_VALUE the context gives it.
    if (type == GL_UNSIGNED_INT_10F_11F_11F_REV && size != 3 && stride >= 0 &&
        ((size >= 1 && size <= 4) || size == static_cast<GLint>(GL_BGRA))) {
        recordValidationError(context, "glVertexAttribPointer", GL_INVALID_OPERATION, "UNSIGNED_INT_10F_11F_11F_REV takes size 3");
        return;
    }
    if (context->vertexAttribPointer(index, size, type, normalized, stride, pointer)) {
        markVertexInputFunction(FunctionId::glVertexAttribPointer, "Floating-point vertex attribute pointer state captures the current array buffer.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribPointer(" + std::to_string(index) + ")");
    }
}

void APIENTRY glVertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer) {
    auto* context = requireCurrentContext("glVertexAttribIPointer");
    if (context == nullptr) {
        return;
    }
    if (!isValidVertexAttribIPointerType(type)) {
        recordValidationError(context, "glVertexAttribIPointer", GL_INVALID_ENUM, "type is not supported for integer attribute arrays");
        return;
    }
    if (context->vertexAttribIPointer(index, size, type, stride, pointer)) {
        markVertexInputFunction(FunctionId::glVertexAttribIPointer, "Integer vertex attribute pointer state captures the current array buffer.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribIPointer(" + std::to_string(index) + ")");
    }
}

void APIENTRY glVertexAttribDivisor(GLuint index, GLuint divisor) {
    auto* context = requireCurrentContext("glVertexAttribDivisor");
    if (context == nullptr) {
        return;
    }
    if (context->vertexAttribDivisor(index, divisor)) {
        markVertexInputFunction(FunctionId::glVertexAttribDivisor, "Vertex attribute divisors are tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribDivisor(" + std::to_string(index) + ", " + std::to_string(divisor) + ")");
    }
}

// --- GL 4.3: Separated vertex format (ARB_vertex_attrib_binding) ---

void APIENTRY glBindVertexBuffer(GLuint bindingindex, GLuint buffer, GLintptr offset, GLsizei stride) {
    auto* context = requireCurrentContext("glBindVertexBuffer");
    if (context == nullptr) {
        return;
    }
    if (stride < 0) {
        recordValidationError(context, "glBindVertexBuffer", GL_INVALID_VALUE, "stride must be non-negative");
        return;
    }
    if (offset < 0) {
        recordValidationError(context, "glBindVertexBuffer", GL_INVALID_VALUE, "offset must be non-negative");
        return;
    }
    if (context->bindVertexBuffer(bindingindex, buffer, offset, stride)) {
        markVertexInputFunction(FunctionId::glBindVertexBuffer, "Separated vertex format binding point buffer/offset/stride is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glBindVertexBuffer(" + std::to_string(bindingindex) + ", " + std::to_string(buffer) + ")");
    }
}

void APIENTRY glVertexAttribFormat(GLuint attribindex, GLint size, GLenum type, GLboolean normalized, GLuint relativeoffset) {
    auto* context = requireCurrentContext("glVertexAttribFormat");
    if (context == nullptr) {
        return;
    }
    // GL 4.4 §10.3.8 allows size ∈ {1, 2, 3, 4, GL_BGRA}. Context-side
    // vertexAttribFormat handles the GL_BGRA constraints
    // (type/normalized restrictions) and raises INVALID_OPERATION on
    // violation — keep this pre-check narrow enough to let GL_BGRA
    // flow through.
    const bool sizeIsBgra = (size == static_cast<GLint>(GL_BGRA));
    if (!sizeIsBgra && (size < 1 || size > 4)) {
        recordValidationError(context, "glVertexAttribFormat", GL_INVALID_VALUE, "size must be 1, 2, 3, 4, or GL_BGRA");
        return;
    }
    if (!isValidVertexAttribPointerType(type)) {
        recordValidationError(context, "glVertexAttribFormat", GL_INVALID_ENUM, "type is not a valid vertex attribute format type");
        return;
    }
    if (context->vertexAttribFormat(attribindex, size, type, normalized, relativeoffset)) {
        markVertexInputFunction(FunctionId::glVertexAttribFormat, "Separated floating-point vertex attribute format is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribFormat(" + std::to_string(attribindex) + ", size=" + std::to_string(size) + ")");
    }
}

void APIENTRY glVertexAttribIFormat(GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset) {
    auto* context = requireCurrentContext("glVertexAttribIFormat");
    if (context == nullptr) {
        return;
    }
    if (size < 1 || size > 4) {
        recordValidationError(context, "glVertexAttribIFormat", GL_INVALID_VALUE, "size must be 1, 2, 3, or 4");
        return;
    }
    if (!isValidVertexAttribIPointerType(type)) {
        recordValidationError(context, "glVertexAttribIFormat", GL_INVALID_ENUM, "type is not a valid integer vertex attribute format type");
        return;
    }
    if (context->vertexAttribIFormat(attribindex, size, type, relativeoffset)) {
        markVertexInputFunction(FunctionId::glVertexAttribIFormat, "Separated integer vertex attribute format is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribIFormat(" + std::to_string(attribindex) + ", size=" + std::to_string(size) + ")");
    }
}

void APIENTRY glVertexAttribLFormat(GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset) {
    auto* context = requireCurrentContext("glVertexAttribLFormat");
    if (context == nullptr) {
        return;
    }
    if (size < 1 || size > 4) {
        recordValidationError(context, "glVertexAttribLFormat", GL_INVALID_VALUE, "size must be 1, 2, 3, or 4");
        return;
    }
    if (type != GL_DOUBLE) {
        recordValidationError(context, "glVertexAttribLFormat", GL_INVALID_ENUM, "type must be GL_DOUBLE for long vertex attribute format");
        return;
    }
    if (context->vertexAttribLFormat(attribindex, size, type, relativeoffset)) {
        markVertexInputFunction(FunctionId::glVertexAttribLFormat, "Separated double-precision vertex attribute format is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribLFormat(" + std::to_string(attribindex) + ", size=" + std::to_string(size) + ")");
    }
}

void APIENTRY glVertexAttribBinding(GLuint attribindex, GLuint bindingindex) {
    auto* context = requireCurrentContext("glVertexAttribBinding");
    if (context == nullptr) {
        return;
    }
    if (context->vertexAttribBinding(attribindex, bindingindex)) {
        markVertexInputFunction(FunctionId::glVertexAttribBinding, "Vertex attribute to binding point association is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glVertexAttribBinding(" + std::to_string(attribindex) + ", " + std::to_string(bindingindex) + ")");
    }
}

void APIENTRY glVertexBindingDivisor(GLuint bindingindex, GLuint divisor) {
    auto* context = requireCurrentContext("glVertexBindingDivisor");
    if (context == nullptr) {
        return;
    }
    if (context->vertexBindingDivisor(bindingindex, divisor)) {
        markVertexInputFunction(FunctionId::glVertexBindingDivisor, "Separated vertex format binding point divisor is tracked per VAO.");
        Runtime::shared().recordBootstrapTrace("glVertexBindingDivisor(" + std::to_string(bindingindex) + ", " + std::to_string(divisor) + ")");
    }
}

void APIENTRY glGetVertexAttribiv(GLuint index, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetVertexAttribiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidVertexAttribPname(pname)) {
        recordValidationError(context, "glGetVertexAttribiv", GL_INVALID_ENUM, "pname is not a supported vertex attribute query");
        return;
    }
    if (context->getVertexAttribInteger(index, pname, params)) {
        markVertexInputFunction(FunctionId::glGetVertexAttribiv, "Integer vertex attribute state queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetVertexAttribiv(" + std::to_string(index) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetVertexAttribfv(GLuint index, GLenum pname, GLfloat* params) {
    auto* context = requireCurrentContext("glGetVertexAttribfv");
    if (context == nullptr) {
        return;
    }
    if (!isValidVertexAttribPname(pname)) {
        recordValidationError(context, "glGetVertexAttribfv", GL_INVALID_ENUM, "pname is not a supported vertex attribute query");
        return;
    }
    if (context->getVertexAttribFloat(index, pname, params)) {
        markVertexInputFunction(FunctionId::glGetVertexAttribfv, "Float vertex attribute state queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetVertexAttribfv(" + std::to_string(index) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetVertexAttribPointerv(GLuint index, GLenum pname, void** pointer) {
    auto* context = requireCurrentContext("glGetVertexAttribPointerv");
    if (context == nullptr) {
        return;
    }
    if (pname != GL_VERTEX_ATTRIB_ARRAY_POINTER) {
        recordValidationError(context, "glGetVertexAttribPointerv", GL_INVALID_ENUM, "pname must be GL_VERTEX_ATTRIB_ARRAY_POINTER");
        return;
    }
    if (context->getVertexAttribPointer(index, pname, pointer)) {
        markVertexInputFunction(FunctionId::glGetVertexAttribPointerv, "Vertex attribute pointer queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetVertexAttribPointerv(" + std::to_string(index) + ")");
    }
}

void APIENTRY glActiveTexture(GLenum texture) {
    auto* context = requireCurrentContext("glActiveTexture");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [texture] { glActiveTexture(texture); })) {
        return;
    }
    if (texture < GL_TEXTURE0 || texture >= GL_TEXTURE0 + kPhaseAMaxTextureUnits) {
        recordValidationError(context, "glActiveTexture", GL_INVALID_ENUM, "texture unit exceeds Phase A limit");
        return;
    }
    if (context->activeTexture(texture)) {
        markTextureFunction(FunctionId::glActiveTexture, "Active texture unit state is tracked.");
        Runtime::shared().recordBootstrapTrace("glActiveTexture(" + std::to_string(texture) + ")");
    }
}

void APIENTRY glGenTextures(GLsizei n, GLuint* textures) {
    auto* context = requireCurrentContext("glGenTextures");
    if (context == nullptr) {
        return;
    }
    if (context->genTextures(n, textures)) {
        markTextureFunction(FunctionId::glGenTextures, "Texture names are generated in the object store.");
        Runtime::shared().recordBootstrapTrace("glGenTextures(" + std::to_string(n) + ")");
    }
}

void APIENTRY glDeleteTextures(GLsizei n, const GLuint* textures) {
    auto* context = requireCurrentContext("glDeleteTextures");
    if (context == nullptr) {
        return;
    }
    if (context->deleteTextures(n, textures)) {
        markTextureFunction(FunctionId::glDeleteTextures, "Texture names are deleted and stale bindings are cleared.");
        Runtime::shared().recordBootstrapTrace("glDeleteTextures(" + std::to_string(n) + ")");
    }
}

GLboolean APIENTRY glIsTexture(GLuint texture) {
    auto* context = requireCurrentContext("glIsTexture");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markTextureFunction(FunctionId::glIsTexture, "Texture object existence queries are live.");
    Runtime::shared().recordBootstrapTrace("glIsTexture(" + std::to_string(texture) + ")");
    return context->isTexture(texture) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindTexture(GLenum target, GLuint texture) {
    auto* context = requireCurrentContext("glBindTexture");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [target, texture] { glBindTexture(target, texture); })) {
        return;
    }
    if (!isValidTextureTarget(target)) {
        recordValidationError(context, "glBindTexture", GL_INVALID_ENUM, "target is not a Phase A texture target");
        return;
    }
    if (context->bindTexture(target, texture)) {
        markTextureFunction(FunctionId::glBindTexture, "Texture target bindings are tracked per active texture unit.");
        Runtime::shared().recordBootstrapTrace("glBindTexture(" + std::to_string(target) + ", " + std::to_string(texture) + ")");
    }
}

void APIENTRY glTexImage1D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLint border, GLenum format, GLenum type, const void* pixels) {
    auto* context = requireCurrentContext("glTexImage1D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_1D && !isCompatProxyTexImage1DTarget(target)) {
        recordValidationError(context, "glTexImage1D", GL_INVALID_ENUM, "target must be GL_TEXTURE_1D");
        return;
    }
    if (!isTexImageEntryInternalFormat(context, static_cast<GLenum>(internalformat)) || !isValidTextureUploadFormat(format) || !isValidTextureUploadType(type)) {
        recordValidationError(context, "glTexImage1D", GL_INVALID_ENUM, "format/type combination is outside the Phase A RGBA8 upload path");
        warnUploadRejectionOnce("glTexImage1D", format, type, static_cast<GLenum>(internalformat));
        return;
    }
    if (!isFormatTypeCompatible(format, type)) {
        recordValidationError(context, "glTexImage1D", formatTypeCompatibilityError(format, type), "format/type combination is invalid (Table 8.7)");
        return;
    }
    if (!isFormatCompatibleWithInternalFormat(format, static_cast<GLenum>(internalformat))) {
        recordValidationError(context, "glTexImage1D", GL_INVALID_OPERATION, "format/internalformat mismatch");
        return;
    }
    if (context->texImage(target, level, internalformat, width, 1, 1, border, format, type, pixels)) {
        markTextureFunction(FunctionId::glTexImage1D, "1D texture storage and RGBA8 shadow upload are live.");
        Runtime::shared().recordBootstrapTrace("glTexImage1D(" + std::to_string(width) + ")");
    }
}

void APIENTRY glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels) {
    auto* context = requireCurrentContext("glTexImage2D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_2D
        && target != GL_TEXTURE_1D_ARRAY
        && target != GL_TEXTURE_RECTANGLE
        && target != GL_TEXTURE_CUBE_MAP_POSITIVE_X
        && target != GL_TEXTURE_CUBE_MAP_NEGATIVE_X
        && target != GL_TEXTURE_CUBE_MAP_POSITIVE_Y
        && target != GL_TEXTURE_CUBE_MAP_NEGATIVE_Y
        && target != GL_TEXTURE_CUBE_MAP_POSITIVE_Z
        && target != GL_TEXTURE_CUBE_MAP_NEGATIVE_Z
        && !isCompatProxyTexImage2DTarget(target)) {
        recordValidationError(context, "glTexImage2D", GL_INVALID_ENUM, "target must be GL_TEXTURE_2D");
        return;
    }
    // ATI_envmap_bumpmap, while it is available: a two-dimensional image of
    // the DUDV_ATI base format (internalformat DUDV_ATI or its sized form
    // DU8DV8_ATI: two signed components U and V of 8 bits each, the
    // extension's additions to tables 3.15 and 3.16 of GL 1.2.1), stored as
    // RG8_SNORM, and the DUDV_ATI format of the data, two components a group
    // as RG. The image is checked as the RG8_SNORM image it is stored as and
    // keeps DU8DV8_ATI as its internal format.
    GLint requestedInternalformat = internalformat;
    if (extensions::atiEnvmapBumpmapAvailable() &&
        (target == GL_TEXTURE_2D || target == GL_PROXY_TEXTURE_2D)) {
        if (format == GL_DUDV_ATI) {
            format = GL_RG;
        }
        if (internalformat == GL_DUDV_ATI || internalformat == GL_DU8DV8_ATI) {
            internalformat = GL_RG8_SNORM;
            requestedInternalformat = GL_DU8DV8_ATI;
        }
    }
    if (!isTexImageEntryInternalFormat(context, static_cast<GLenum>(internalformat)) || !isValidTextureUploadFormat(format) || !isValidTextureUploadType(type)) {
        recordValidationError(context, "glTexImage2D", GL_INVALID_ENUM, "format/type combination is outside the Phase A RGBA8 upload path");
        warnUploadRejectionOnce("glTexImage2D", format, type, static_cast<GLenum>(internalformat));
        return;
    }
    if (!isFormatTypeCompatible(format, type)) {
        recordValidationError(context, "glTexImage2D", formatTypeCompatibilityError(format, type), "format/type combination is invalid (Table 8.7)");
        return;
    }
    if (!isFormatCompatibleWithInternalFormat(format, static_cast<GLenum>(internalformat))) {
        recordValidationError(context, "glTexImage2D", GL_INVALID_OPERATION, "format/internalformat mismatch");
        return;
    }
    if (context->texImage(target, level, requestedInternalformat, width, height, 1, border, format, type, pixels)) {
        markTextureFunction(FunctionId::glTexImage2D, "2D texture storage and RGBA8 shadow upload are live.");
        Runtime::shared().recordBootstrapTrace("glTexImage2D(" + std::to_string(width) + "x" + std::to_string(height) + ")");
    }
}

void APIENTRY glTexImage3D(
    GLenum target,
    GLint level,
    GLint internalformat,
    GLsizei width,
    GLsizei height,
    GLsizei depth,
    GLint border,
    GLenum format,
    GLenum type,
    const void* pixels
) {
    auto* context = requireCurrentContext("glTexImage3D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_3D
        && target != GL_TEXTURE_2D_ARRAY
        && target != GL_TEXTURE_CUBE_MAP_ARRAY
        && !isCompatProxyTexImage3DTarget(target)) {
        recordValidationError(context, "glTexImage3D", GL_INVALID_ENUM, "target must be GL_TEXTURE_3D");
        return;
    }
    if (!isTexImageEntryInternalFormat(context, static_cast<GLenum>(internalformat)) || !isValidTextureUploadFormat(format) || !isValidTextureUploadType(type)) {
        recordValidationError(context, "glTexImage3D", GL_INVALID_ENUM, "format/type combination is outside the Phase A RGBA8 upload path");
        warnUploadRejectionOnce("glTexImage3D", format, type, static_cast<GLenum>(internalformat));
        return;
    }
    if (!isFormatTypeCompatible(format, type)) {
        recordValidationError(context, "glTexImage3D", formatTypeCompatibilityError(format, type), "format/type combination is invalid (Table 8.7)");
        return;
    }
    if (!isFormatCompatibleWithInternalFormat(format, static_cast<GLenum>(internalformat))) {
        recordValidationError(context, "glTexImage3D", GL_INVALID_OPERATION, "format/internalformat mismatch");
        return;
    }
    if (context->texImage(target, level, internalformat, width, height, depth, border, format, type, pixels)) {
        markTextureFunction(FunctionId::glTexImage3D, "3D texture storage and RGBA8 shadow upload are live.");
        Runtime::shared().recordBootstrapTrace("glTexImage3D(" + std::to_string(width) + "x" + std::to_string(height) + "x" + std::to_string(depth) + ")");
    }
}

void APIENTRY glTexSubImage1D(GLenum target, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void* pixels) {
    auto* context = requireCurrentContext("glTexSubImage1D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_1D) {
        recordValidationError(context, "glTexSubImage1D", GL_INVALID_ENUM, "target must be GL_TEXTURE_1D");
        return;
    }
    if (!isValidTextureUploadFormat(format) || !isValidTextureUploadType(type)) {
        recordValidationError(context, "glTexSubImage1D", GL_INVALID_ENUM, "format/type combination is outside the Phase A RGBA8 upload path");
        warnUploadRejectionOnce("glTexSubImage1D", format, type, 0);
        return;
    }
    if (!isFormatTypeCompatible(format, type)) {
        recordValidationError(context, "glTexSubImage1D", formatTypeCompatibilityError(format, type), "format/type combination is invalid (Table 8.7)");
        return;
    }
    if (context->texSubImage(target, level, xoffset, 0, 0, width, 1, 1, format, type, pixels)) {
        markTextureFunction(FunctionId::glTexSubImage1D, "1D texture subimage uploads update shadow and Metal storage.");
        Runtime::shared().recordBootstrapTrace("glTexSubImage1D(" + std::to_string(width) + ")");
    }
}

void APIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) {
    auto* context = requireCurrentContext("glTexSubImage2D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_2D
        && target != GL_TEXTURE_1D_ARRAY
        && target != GL_TEXTURE_RECTANGLE
        && target != GL_TEXTURE_CUBE_MAP_POSITIVE_X
        && target != GL_TEXTURE_CUBE_MAP_NEGATIVE_X
        && target != GL_TEXTURE_CUBE_MAP_POSITIVE_Y
        && target != GL_TEXTURE_CUBE_MAP_NEGATIVE_Y
        && target != GL_TEXTURE_CUBE_MAP_POSITIVE_Z
        && target != GL_TEXTURE_CUBE_MAP_NEGATIVE_Z) {
        recordValidationError(context, "glTexSubImage2D", GL_INVALID_ENUM, "target must be GL_TEXTURE_2D");
        return;
    }
    if (!isValidTextureUploadFormat(format) || !isValidTextureUploadType(type)) {
        recordValidationError(context, "glTexSubImage2D", GL_INVALID_ENUM, "format/type combination is outside the Phase A RGBA8 upload path");
        warnUploadRejectionOnce("glTexSubImage2D", format, type, 0);
        return;
    }
    if (!isFormatTypeCompatible(format, type)) {
        recordValidationError(context, "glTexSubImage2D", formatTypeCompatibilityError(format, type), "format/type combination is invalid (Table 8.7)");
        return;
    }
    if (context->texSubImage(target, level, xoffset, yoffset, 0, width, height, 1, format, type, pixels)) {
        markTextureFunction(FunctionId::glTexSubImage2D, "2D texture subimage uploads update shadow and Metal storage.");
        Runtime::shared().recordBootstrapTrace("glTexSubImage2D(" + std::to_string(width) + "x" + std::to_string(height) + ")");
    }
}

void APIENTRY glTexSubImage3D(
    GLenum target,
    GLint level,
    GLint xoffset,
    GLint yoffset,
    GLint zoffset,
    GLsizei width,
    GLsizei height,
    GLsizei depth,
    GLenum format,
    GLenum type,
    const void* pixels
) {
    auto* context = requireCurrentContext("glTexSubImage3D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_3D
        && target != GL_TEXTURE_2D_ARRAY
        && target != GL_TEXTURE_CUBE_MAP_ARRAY) {
        recordValidationError(context, "glTexSubImage3D", GL_INVALID_ENUM, "target must be GL_TEXTURE_3D");
        return;
    }
    if (!isValidTextureUploadFormat(format) || !isValidTextureUploadType(type)) {
        recordValidationError(context, "glTexSubImage3D", GL_INVALID_ENUM, "format/type combination is outside the Phase A RGBA8 upload path");
        warnUploadRejectionOnce("glTexSubImage3D", format, type, 0);
        return;
    }
    if (!isFormatTypeCompatible(format, type)) {
        recordValidationError(context, "glTexSubImage3D", formatTypeCompatibilityError(format, type), "format/type combination is invalid (Table 8.7)");
        return;
    }
    if (context->texSubImage(target, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels)) {
        markTextureFunction(FunctionId::glTexSubImage3D, "3D texture subimage uploads update shadow and Metal storage.");
        Runtime::shared().recordBootstrapTrace("glTexSubImage3D(" + std::to_string(width) + "x" + std::to_string(height) + "x" + std::to_string(depth) + ")");
    }
}

void APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param) {
    // GL 4.6 §8.10: the scalar glTexParameteri/f entry points reject
    // 4-component pnames (BORDER_COLOR, SWIZZLE_RGBA) with
    // INVALID_ENUM — they require the vector form. CTS
    // `texture_border_clamp.border_color_errors` asserts this.
    if (pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_SWIZZLE_RGBA) {
        auto* context = requireCurrentContext("glTexParameteri");
        if (context) recordValidationError(context, "glTexParameteri", GL_INVALID_ENUM,
            "pname takes a 4-component vector; use glTexParameteriv");
        return;
    }
    glTexParameteriv(target, pname, &param);
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glTexParameteri, kPhaseATextureTestId, "Texture scalar integer parameters route through the canonical parameter store.");
}

void APIENTRY glTexParameteriv(GLenum target, GLenum pname, const GLint* params) {
    auto* context = requireCurrentContext("glTexParameteriv");
    if (context == nullptr) {
        return;
    }
    // TEXTURE_BORDER_COLOR and TEXTURE_SWIZZLE_RGBA hold four values, the
    // other names one; the scalar form reaches this one.
    if (params != nullptr && context->displayListCompiling()) {
        const bool four = pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_SWIZZLE_RGBA;
        const GLint values[4] = {params[0], four ? params[1] : params[0],
                                 four ? params[2] : params[0], four ? params[3] : params[0]};
        if (placeCommandInList(context, [target, pname, values] { glTexParameteriv(target, pname, values); })) {
            return;
        }
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glTexParameteriv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (!validateTextureParameterValues(pname, params)) {
        recordValidationError(context, "glTexParameteriv", params == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->texParameterInteger(target, pname, params, /*normalizedBorderColor=*/true)) {
        markTextureFunction(FunctionId::glTexParameteriv, "Texture integer-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glTexParameteriv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glTexParameterf(GLenum target, GLenum pname, GLfloat param) {
    if (pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_SWIZZLE_RGBA) {
        auto* context = requireCurrentContext("glTexParameterf");
        if (context) recordValidationError(context, "glTexParameterf", GL_INVALID_ENUM,
            "pname takes a 4-component vector; use glTexParameterfv");
        return;
    }
    glTexParameterfv(target, pname, &param);
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glTexParameterf, kPhaseATextureTestId, "Texture scalar float parameters route through the canonical parameter store.");
}

void APIENTRY glTexParameterfv(GLenum target, GLenum pname, const GLfloat* params) {
    auto* context = requireCurrentContext("glTexParameterfv");
    if (context == nullptr) {
        return;
    }
    // TEXTURE_BORDER_COLOR and TEXTURE_SWIZZLE_RGBA hold four values, the
    // other names one; the scalar form reaches this one.
    if (params != nullptr && context->displayListCompiling()) {
        const bool four = pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_SWIZZLE_RGBA;
        const GLfloat values[4] = {params[0], four ? params[1] : params[0],
                                 four ? params[2] : params[0], four ? params[3] : params[0]};
        if (placeCommandInList(context, [target, pname, values] { glTexParameterfv(target, pname, values); })) {
            return;
        }
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glTexParameterfv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (!validateTextureParameterValues(pname, params)) {
        recordValidationError(context, "glTexParameterfv", params == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->texParameterFloat(target, pname, params)) {
        markTextureFunction(FunctionId::glTexParameterfv, "Texture float-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glTexParameterfv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glTexParameterIiv(GLenum target, GLenum pname, const GLint* params) {
    auto* context = requireCurrentContext("glTexParameterIiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glTexParameterIiv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (!validateTextureParameterValues(pname, params)) {
        recordValidationError(context, "glTexParameterIiv", params == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->texParameterInteger(target, pname, params)) {
        markTextureFunction(FunctionId::glTexParameterIiv, "Texture integer-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glTexParameterIiv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glTexParameterIuiv(GLenum target, GLenum pname, const GLuint* params) {
    auto* context = requireCurrentContext("glTexParameterIuiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname) || params == nullptr) {
        recordValidationError(context, "glTexParameterIuiv", params == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "target, pname, or params are invalid");
        return;
    }
    GLint converted[4] = {static_cast<GLint>(params[0]), 0, 0, 0};
    if (pname == GL_TEXTURE_BORDER_COLOR || pname == GL_TEXTURE_SWIZZLE_RGBA) {
        converted[1] = static_cast<GLint>(params[1]);
        converted[2] = static_cast<GLint>(params[2]);
        converted[3] = static_cast<GLint>(params[3]);
    }
    if (!validateTextureParameterValues(pname, converted)) {
        recordValidationError(context, "glTexParameterIuiv", GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->texParameterUnsignedInteger(target, pname, params)) {
        markTextureFunction(FunctionId::glTexParameterIuiv, "Texture unsigned integer-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glTexParameterIuiv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetTexParameteriv(GLenum target, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetTexParameteriv");
    if (context == nullptr) {
        return;
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glGetTexParameteriv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (context->getTexParameterInteger(target, pname, params, /*normalizedBorderColor=*/true)) {
        markTextureFunction(FunctionId::glGetTexParameteriv, "Texture integer parameter queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetTexParameteriv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetTexParameterfv(GLenum target, GLenum pname, GLfloat* params) {
    auto* context = requireCurrentContext("glGetTexParameterfv");
    if (context == nullptr) {
        return;
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glGetTexParameterfv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (context->getTexParameterFloat(target, pname, params)) {
        markTextureFunction(FunctionId::glGetTexParameterfv, "Texture float parameter queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetTexParameterfv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetTexParameterIiv(GLenum target, GLenum pname, GLint* params) {
    // Not glGetTexParameteriv: the Iiv query reads GL_TEXTURE_BORDER_COLOR
    // unmodified where the iv query scales it (GL 4.6 §8.11).
    auto* context = requireCurrentContext("glGetTexParameterIiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glGetTexParameterIiv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (context->getTexParameterInteger(target, pname, params, /*normalizedBorderColor=*/false)) {
        markTextureFunction(FunctionId::glGetTexParameterIiv, "Texture integer parameter queries are live.");
    }
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glGetTexParameterIiv, kPhaseATextureTestId, "Texture integer parameter queries route through the canonical parameter store.");
}

void APIENTRY glGetTexParameterIuiv(GLenum target, GLenum pname, GLuint* params) {
    auto* context = requireCurrentContext("glGetTexParameterIuiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidTargetForGetTexParameter(target) || !isValidTextureParameterPname(pname)) {
        recordValidationError(context, "glGetTexParameterIuiv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (context->getTexParameterUnsignedInteger(target, pname, params)) {
        markTextureFunction(FunctionId::glGetTexParameterIuiv, "Texture unsigned parameter queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetTexParameterIuiv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glGenerateMipmap(GLenum target) {
    auto* context = requireCurrentContext("glGenerateMipmap");
    if (context == nullptr) {
        return;
    }
    if (!isValidTextureTarget(target)) {
        recordValidationError(context, "glGenerateMipmap", GL_INVALID_ENUM, "target is not a Phase A texture target");
        return;
    }
    if (context->generateMipmap(target)) {
        markTextureFunction(FunctionId::glGenerateMipmap, "Mipmap chains are generated into texture shadow storage and Metal storage.");
        Runtime::shared().recordBootstrapTrace("glGenerateMipmap(" + std::to_string(target) + ")");
    }
}

void APIENTRY glTexStorage1D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width) {
    auto* context = requireCurrentContext("glTexStorage1D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_1D && !isCompatProxyTexImage1DTarget(target)) {
        recordValidationError(context, "glTexStorage1D", GL_INVALID_ENUM, "target must be GL_TEXTURE_1D or GL_PROXY_TEXTURE_1D");
        return;
    }
    if (!isValidStorageInternalFormat(context, internalformat)) {
        recordValidationError(context, "glTexStorage1D", GL_INVALID_ENUM, "internalformat is not a supported texture format");
        return;
    }
    if (context->texStorage(target, levels, internalformat, width, 1, 1)) {
        markTextureFunction(FunctionId::glTexStorage1D, "1D immutable texture storage is live.");
        Runtime::shared().recordBootstrapTrace("glTexStorage1D(" + std::to_string(width) + ", " + std::to_string(levels) + " levels)");
    }
}

void APIENTRY glTexStorage2D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height) {
    auto* context = requireCurrentContext("glTexStorage2D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_2D && target != GL_TEXTURE_CUBE_MAP &&
        target != GL_TEXTURE_1D_ARRAY && target != GL_TEXTURE_RECTANGLE &&
        !isCompatProxyTexImage2DTarget(target)) {
        recordValidationError(context, "glTexStorage2D", GL_INVALID_ENUM,
                              "target must be GL_TEXTURE_2D, GL_TEXTURE_CUBE_MAP, GL_TEXTURE_1D_ARRAY, GL_TEXTURE_RECTANGLE, or one of their proxy targets");
        return;
    }
    if (!isValidStorageInternalFormat(context, internalformat)) {
        recordValidationError(context, "glTexStorage2D", GL_INVALID_ENUM, "internalformat is not a supported texture format");
        return;
    }
    if (context->texStorage(target, levels, internalformat, width, height, 1)) {
        markTextureFunction(FunctionId::glTexStorage2D, "2D immutable texture storage is live.");
        Runtime::shared().recordBootstrapTrace("glTexStorage2D(" + std::to_string(width) + "x" + std::to_string(height) + ", " + std::to_string(levels) + " levels)");
    }
}

void APIENTRY glTexStorage3D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth) {
    auto* context = requireCurrentContext("glTexStorage3D");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_3D && target != GL_TEXTURE_2D_ARRAY &&
        target != GL_TEXTURE_CUBE_MAP_ARRAY &&
        !isCompatProxyTexImage3DTarget(target)) {
        recordValidationError(context, "glTexStorage3D", GL_INVALID_ENUM,
                              "target must be GL_TEXTURE_3D, GL_TEXTURE_2D_ARRAY, GL_TEXTURE_CUBE_MAP_ARRAY, or one of their proxy targets");
        return;
    }
    if (!isValidStorageInternalFormat(context, internalformat)) {
        recordValidationError(context, "glTexStorage3D", GL_INVALID_ENUM, "internalformat is not a supported texture format");
        return;
    }
    if (context->texStorage(target, levels, internalformat, width, height, depth)) {
        markTextureFunction(FunctionId::glTexStorage3D, "3D immutable texture storage is live.");
        Runtime::shared().recordBootstrapTrace("glTexStorage3D(" + std::to_string(width) + "x" + std::to_string(height) + "x" + std::to_string(depth) + ", " + std::to_string(levels) + " levels)");
    }
}

void APIENTRY glTexStorage2DMultisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLboolean fixedsamplelocations) {
    auto* context = requireCurrentContext("glTexStorage2DMultisample");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_2D_MULTISAMPLE && target != GL_PROXY_TEXTURE_2D_MULTISAMPLE) {
        recordValidationError(context, "glTexStorage2DMultisample", GL_INVALID_ENUM, "target must be GL_TEXTURE_2D_MULTISAMPLE or GL_PROXY_TEXTURE_2D_MULTISAMPLE");
        return;
    }
    if (!isValidStorageInternalFormat(context, internalformat)) {
        recordValidationError(context, "glTexStorage2DMultisample", GL_INVALID_ENUM, "internalformat is not a supported texture format");
        return;
    }
    if (context->texStorageMultisample(target, samples, internalformat, width, height, 1, fixedsamplelocations)) {
        markTextureFunction(FunctionId::glTexStorage2DMultisample, "2D multisample immutable texture storage is live.");
        Runtime::shared().recordBootstrapTrace("glTexStorage2DMultisample(" + std::to_string(width) + "x" + std::to_string(height) + ", " + std::to_string(samples) + " samples)");
    }
}

void APIENTRY glTexStorage3DMultisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedsamplelocations) {
    auto* context = requireCurrentContext("glTexStorage3DMultisample");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_2D_MULTISAMPLE_ARRAY && target != GL_PROXY_TEXTURE_2D_MULTISAMPLE_ARRAY) {
        recordValidationError(context, "glTexStorage3DMultisample", GL_INVALID_ENUM, "target must be GL_TEXTURE_2D_MULTISAMPLE_ARRAY or GL_PROXY_TEXTURE_2D_MULTISAMPLE_ARRAY");
        return;
    }
    if (!isValidStorageInternalFormat(context, internalformat)) {
        recordValidationError(context, "glTexStorage3DMultisample", GL_INVALID_ENUM, "internalformat is not a supported texture format");
        return;
    }
    if (context->texStorageMultisample(target, samples, internalformat, width, height, depth, fixedsamplelocations)) {
        markTextureFunction(FunctionId::glTexStorage3DMultisample, "3D multisample immutable texture storage is live.");
        Runtime::shared().recordBootstrapTrace("glTexStorage3DMultisample(" + std::to_string(width) + "x" + std::to_string(height) + "x" + std::to_string(depth) + ", " + std::to_string(samples) + " samples)");
    }
}

void APIENTRY glTexPageCommitmentARB(GLenum target,
                                     GLint level,
                                     GLint xoffset,
                                     GLint yoffset,
                                     GLint zoffset,
                                     GLsizei width,
                                     GLsizei height,
                                     GLsizei depth,
                                     GLboolean commit) {
    auto* context = requireCurrentContext("glTexPageCommitmentARB");
    if (context == nullptr) {
        return;
    }
    if (context->texPageCommitment(target, level, xoffset, yoffset, zoffset, width, height, depth, commit)) {
        markTextureFunction(FunctionId::glTexPageCommitmentARB,
                            "ARB_sparse_texture commitment reached Metal sparse mapping.");
    }
}

void APIENTRY glTexBufferRange(GLenum target, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size) {
    auto* context = requireCurrentContext("glTexBufferRange");
    if (context == nullptr) {
        return;
    }
    if (target != GL_TEXTURE_BUFFER) {
        recordValidationError(context, "glTexBufferRange", GL_INVALID_ENUM, "target must be GL_TEXTURE_BUFFER");
        return;
    }
    if (!GLContext::acceptsBufferTextureFormat(internalformat)) {
        recordValidationError(context, "glTexBufferRange", GL_INVALID_ENUM, "internalformat is not a buffer texture format");
        return;
    }
    if (context->texBufferRange(target, internalformat, buffer, offset, size)) {
        markTextureFunction(FunctionId::glTexBufferRange, "Buffer-texture range binding is live.");
        Runtime::shared().recordBootstrapTrace("glTexBufferRange(buffer=" + std::to_string(buffer) + ", offset=" + std::to_string(offset) + ", size=" + std::to_string(size) + ")");
    }
}

void APIENTRY glPixelStorei(GLenum pname, GLint param) {
    auto* context = requireCurrentContext("glPixelStorei");
    if (context == nullptr) {
        return;
    }
    if (!isValidPixelStorePname(pname) || context->isRemovedByForwardCompatibility(pname)) {
        recordValidationError(context, "glPixelStorei", GL_INVALID_ENUM, "pname is not a supported pixel-store field");
        return;
    }
    if (!isValidPixelStoreValue(pname, param)) {
        recordValidationError(context, "glPixelStorei", GL_INVALID_VALUE, "pixel-store value is invalid");
        return;
    }
    if (context->pixelStore(pname, param)) {
        markTextureFunction(FunctionId::glPixelStorei, "Integer pixel-store state is tracked and queryable.");
        Runtime::shared().recordBootstrapTrace("glPixelStorei(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glPixelStoref(GLenum pname, GLfloat param) {
    auto* context = requireCurrentContext("glPixelStoref");
    if (context == nullptr) {
        return;
    }
    if (!std::isfinite(param)) {
        recordValidationError(context, "glPixelStoref", GL_INVALID_VALUE, "pixel-store value must be finite");
        return;
    }
    if (!isValidPixelStorePname(pname) || context->isRemovedByForwardCompatibility(pname)) {
        recordValidationError(context, "glPixelStoref", GL_INVALID_ENUM, "pname is not a supported pixel-store field");
        return;
    }
    const GLdouble rounded = std::floor(static_cast<GLdouble>(param) + 0.5);
    if (rounded < static_cast<GLdouble>(std::numeric_limits<GLint>::min()) ||
        rounded > static_cast<GLdouble>(std::numeric_limits<GLint>::max())) {
        recordValidationError(context, "glPixelStoref", GL_INVALID_VALUE, "pixel-store value is outside GLint range");
        return;
    }
    const GLint value = static_cast<GLint>(rounded);
    if (!isValidPixelStoreValue(pname, value)) {
        recordValidationError(context, "glPixelStoref", GL_INVALID_VALUE, "pixel-store value is invalid");
        return;
    }
    if (context->pixelStore(pname, value)) {
        markTextureFunction(FunctionId::glPixelStoref, "Float pixel-store values are rounded and tracked.");
        Runtime::shared().recordBootstrapTrace("glPixelStoref(" + std::to_string(pname) + ")");
    }
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glPixelStoref, kPhaseATextureTestId, "Float pixel-store values route through the integer pixel-store state.");
}

void APIENTRY glDrawBuffer(GLenum buffer) {
    auto* context = requireCurrentContext("glDrawBuffer");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [buffer] { glDrawBuffer(buffer); })) {
        return;
    }
    if (context->drawBuffer(buffer)) {
        markFramebufferFunction(FunctionId::glDrawBuffer, "Single draw-buffer state is tracked for default and user framebuffers.");
        Runtime::shared().recordBootstrapTrace("glDrawBuffer(" + std::to_string(buffer) + ")");
    }
}

void APIENTRY glDrawBuffers(GLsizei n, const GLenum* buffers) {
    auto* context = requireCurrentContext("glDrawBuffers");
    if (context == nullptr) {
        return;
    }
    // The list keeps the n names the command reads (none when n is out of
    // range: the call then generates the command's error).
    if (context->displayListCompiling()) {
        std::vector<GLenum> names;
        if (buffers != nullptr && n > 0 && n <= static_cast<GLsizei>(kPhaseAMaxDrawBuffers)) {
            names.assign(buffers, buffers + n);
        }
        if (placeCommandInList(context, [n, names] {
                glDrawBuffers(n, names.empty() ? nullptr : names.data());
            })) {
            return;
        }
    }
    if (n > static_cast<GLsizei>(kPhaseAMaxDrawBuffers)) {
        recordValidationError(context, "glDrawBuffers", GL_INVALID_VALUE, "draw-buffer count exceeds Phase A limit");
        return;
    }
    if (context->drawBuffers(n, buffers)) {
        markFramebufferFunction(FunctionId::glDrawBuffers, "MRT draw-buffer state is tracked up to the Phase A limit.");
        Runtime::shared().recordBootstrapTrace("glDrawBuffers(" + std::to_string(n) + ")");
    }
}

void APIENTRY glReadBuffer(GLenum buffer) {
    auto* context = requireCurrentContext("glReadBuffer");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [buffer] { glReadBuffer(buffer); })) {
        return;
    }
    if (context->readBuffer(buffer)) {
        markFramebufferFunction(FunctionId::glReadBuffer, "Read-buffer state is tracked for default and user framebuffers.");
        Runtime::shared().recordBootstrapTrace("glReadBuffer(" + std::to_string(buffer) + ")");
    }
}

void APIENTRY glGenRenderbuffers(GLsizei n, GLuint* renderbuffers) {
    auto* context = requireCurrentContext("glGenRenderbuffers");
    if (context == nullptr) {
        return;
    }
    if (context->genRenderbuffers(n, renderbuffers)) {
        markFramebufferFunction(FunctionId::glGenRenderbuffers, "Renderbuffer names are generated in the object store.");
        Runtime::shared().recordBootstrapTrace("glGenRenderbuffers(" + std::to_string(n) + ")");
    }
}

void APIENTRY glDeleteRenderbuffers(GLsizei n, const GLuint* renderbuffers) {
    auto* context = requireCurrentContext("glDeleteRenderbuffers");
    if (context == nullptr) {
        return;
    }
    if (context->deleteRenderbuffers(n, renderbuffers)) {
        markFramebufferFunction(FunctionId::glDeleteRenderbuffers, "Renderbuffer deletion clears stale bindings and framebuffer attachments.");
        Runtime::shared().recordBootstrapTrace("glDeleteRenderbuffers(" + std::to_string(n) + ")");
    }
}

GLboolean APIENTRY glIsRenderbuffer(GLuint renderbuffer) {
    auto* context = requireCurrentContext("glIsRenderbuffer");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markFramebufferFunction(FunctionId::glIsRenderbuffer, "Renderbuffer object existence queries are live.");
    Runtime::shared().recordBootstrapTrace("glIsRenderbuffer(" + std::to_string(renderbuffer) + ")");
    return context->isRenderbuffer(renderbuffer) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindRenderbuffer(GLenum target, GLuint renderbuffer) {
    auto* context = requireCurrentContext("glBindRenderbuffer");
    if (context == nullptr) {
        return;
    }
    if (!isValidRenderbufferTarget(target)) {
        recordValidationError(context, "glBindRenderbuffer", GL_INVALID_ENUM, "target must be GL_RENDERBUFFER");
        return;
    }
    if (context->bindRenderbuffer(target, renderbuffer)) {
        markFramebufferFunction(FunctionId::glBindRenderbuffer, "Renderbuffer binding state is tracked.");
        Runtime::shared().recordBootstrapTrace("glBindRenderbuffer(" + std::to_string(renderbuffer) + ")");
    }
}

void APIENTRY glRenderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height) {
    auto* context = requireCurrentContext("glRenderbufferStorage");
    if (context == nullptr) {
        return;
    }
    if (!isValidRenderbufferTarget(target)) {
        recordValidationError(context, "glRenderbufferStorage", GL_INVALID_ENUM, "target must be GL_RENDERBUFFER");
        return;
    }
    if (!isValidRenderbufferFormat(internalformat)) {
        recordValidationError(context, "glRenderbufferStorage", GL_INVALID_ENUM, "internal format is not color-, depth- or stencil-renderable");
        return;
    }
    if (context->renderbufferStorage(target, internalformat, width, height, 0)) {
        markFramebufferFunction(FunctionId::glRenderbufferStorage, "Renderbuffer storage is backed by a Metal render-target texture.");
        Runtime::shared().recordBootstrapTrace("glRenderbufferStorage(" + std::to_string(width) + "x" + std::to_string(height) + ")");
    }
}

void APIENTRY glRenderbufferStorageMultisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height) {
    auto* context = requireCurrentContext("glRenderbufferStorageMultisample");
    if (context == nullptr) {
        return;
    }
    if (!isValidRenderbufferTarget(target)) {
        recordValidationError(context, "glRenderbufferStorageMultisample", GL_INVALID_ENUM, "target must be GL_RENDERBUFFER");
        return;
    }
    if (!isValidRenderbufferFormat(internalformat)) {
        recordValidationError(context, "glRenderbufferStorageMultisample", GL_INVALID_ENUM, "internal format is not color-, depth- or stencil-renderable");
        return;
    }
    if (context->renderbufferStorage(target, internalformat, width, height, samples)) {
        markFramebufferFunction(FunctionId::glRenderbufferStorageMultisample, "Multisample renderbuffer metadata and Metal storage are tracked.");
        Runtime::shared().recordBootstrapTrace("glRenderbufferStorageMultisample(" + std::to_string(samples) + ")");
    }
}

void APIENTRY glGetRenderbufferParameteriv(GLenum target, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetRenderbufferParameteriv");
    if (context == nullptr) {
        return;
    }
    if (!isValidRenderbufferTarget(target) || !isValidRenderbufferParameterPname(pname)) {
        recordValidationError(context, "glGetRenderbufferParameteriv", GL_INVALID_ENUM, "target or pname is invalid");
        return;
    }
    if (context->getRenderbufferParameterInteger(target, pname, params)) {
        markFramebufferFunction(FunctionId::glGetRenderbufferParameteriv, "Renderbuffer storage parameters are queryable.");
        Runtime::shared().recordBootstrapTrace("glGetRenderbufferParameteriv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glGenFramebuffers(GLsizei n, GLuint* framebuffers) {
    auto* context = requireCurrentContext("glGenFramebuffers");
    if (context == nullptr) {
        return;
    }
    if (context->genFramebuffers(n, framebuffers)) {
        markFramebufferFunction(FunctionId::glGenFramebuffers, "Framebuffer names are generated in the object store.");
        Runtime::shared().recordBootstrapTrace("glGenFramebuffers(" + std::to_string(n) + ")");
    }
}

void APIENTRY glDeleteFramebuffers(GLsizei n, const GLuint* framebuffers) {
    auto* context = requireCurrentContext("glDeleteFramebuffers");
    if (context == nullptr) {
        return;
    }
    if (context->deleteFramebuffers(n, framebuffers)) {
        markFramebufferFunction(FunctionId::glDeleteFramebuffers, "Framebuffer deletion clears stale read/draw bindings.");
        Runtime::shared().recordBootstrapTrace("glDeleteFramebuffers(" + std::to_string(n) + ")");
    }
}

GLboolean APIENTRY glIsFramebuffer(GLuint framebuffer) {
    auto* context = requireCurrentContext("glIsFramebuffer");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markFramebufferFunction(FunctionId::glIsFramebuffer, "Framebuffer object existence queries are live.");
    Runtime::shared().recordBootstrapTrace("glIsFramebuffer(" + std::to_string(framebuffer) + ")");
    return context->isFramebuffer(framebuffer) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindFramebuffer(GLenum target, GLuint framebuffer) {
    auto* context = requireCurrentContext("glBindFramebuffer");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferTarget(target)) {
        recordValidationError(context, "glBindFramebuffer", GL_INVALID_ENUM, "target must be GL_FRAMEBUFFER, GL_DRAW_FRAMEBUFFER, or GL_READ_FRAMEBUFFER");
        return;
    }
    if (context->bindFramebuffer(target, framebuffer)) {
        markFramebufferFunction(FunctionId::glBindFramebuffer, "Framebuffer read/draw bindings are tracked.");
        Runtime::shared().recordBootstrapTrace("glBindFramebuffer(" + std::to_string(target) + ", " + std::to_string(framebuffer) + ")");
    }
}

GLenum APIENTRY glCheckFramebufferStatus(GLenum target) {
    auto* context = requireCurrentContext("glCheckFramebufferStatus");
    if (context == nullptr) {
        return 0;
    }
    if (!isValidFramebufferTarget(target)) {
        recordValidationError(context, "glCheckFramebufferStatus", GL_INVALID_ENUM, "target must be a framebuffer binding point");
        return 0;
    }
    const GLenum status = context->checkFramebufferStatus(target);
    if (status != 0) {
        markFramebufferFunction(FunctionId::glCheckFramebufferStatus, "Framebuffer completeness checks are live.");
        Runtime::shared().recordBootstrapTrace("glCheckFramebufferStatus(" + std::to_string(status) + ")");
    }
    return status;
}

void APIENTRY glFramebufferTexture1D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    auto* context = requireCurrentContext("glFramebufferTexture1D");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment) || textarget != GL_TEXTURE_1D) {
        recordValidationError(context, "glFramebufferTexture1D", GL_INVALID_ENUM, "attachment or texture target is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            textarget,
            texture,
            level,
            0,
            false,
            GLContext::FramebufferTextureNameError::InvalidOperation)) {
        markFramebufferFunction(FunctionId::glFramebufferTexture1D, "1D texture framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferTexture1D(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    auto* context = requireCurrentContext("glFramebufferTexture2D");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment) ||
        (textarget != GL_TEXTURE_2D &&
         textarget != GL_TEXTURE_2D_MULTISAMPLE &&
         textarget != GL_TEXTURE_RECTANGLE &&
         textarget != GL_TEXTURE_CUBE_MAP_POSITIVE_X &&
         textarget != GL_TEXTURE_CUBE_MAP_NEGATIVE_X &&
         textarget != GL_TEXTURE_CUBE_MAP_POSITIVE_Y &&
         textarget != GL_TEXTURE_CUBE_MAP_NEGATIVE_Y &&
         textarget != GL_TEXTURE_CUBE_MAP_POSITIVE_Z &&
         textarget != GL_TEXTURE_CUBE_MAP_NEGATIVE_Z)) {
        recordValidationError(context, "glFramebufferTexture2D", GL_INVALID_ENUM, "attachment or texture target is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            textarget,
            texture,
            level,
            0,
            false,
            GLContext::FramebufferTextureNameError::InvalidOperation)) {
        markFramebufferFunction(FunctionId::glFramebufferTexture2D, "2D texture framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferTexture2D(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTexture3D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level, GLint zoffset) {
    auto* context = requireCurrentContext("glFramebufferTexture3D");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment) || textarget != GL_TEXTURE_3D) {
        recordValidationError(context, "glFramebufferTexture3D", GL_INVALID_ENUM, "attachment or texture target is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            textarget,
            texture,
            level,
            zoffset,
            false,
            GLContext::FramebufferTextureNameError::InvalidOperation)) {
        markFramebufferFunction(FunctionId::glFramebufferTexture3D, "3D texture framebuffer layer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferTexture3D(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTexture(GLenum target, GLenum attachment, GLuint texture, GLint level) {
    auto* context = requireCurrentContext("glFramebufferTexture");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment)) {
        recordValidationError(context, "glFramebufferTexture", GL_INVALID_ENUM, "attachment is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            0,
            texture,
            level,
            0,
            true,
            GLContext::FramebufferTextureNameError::InvalidValue)) {
        markFramebufferFunction(FunctionId::glFramebufferTexture, "Whole-texture framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferTexture(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTextureLayer(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer) {
    auto* context = requireCurrentContext("glFramebufferTextureLayer");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment)) {
        recordValidationError(context, "glFramebufferTextureLayer", GL_INVALID_ENUM, "attachment is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            0,
            texture,
            level,
            layer,
            false,
            GLContext::FramebufferTextureNameError::InvalidOperation)) {
        markFramebufferFunction(FunctionId::glFramebufferTextureLayer, "Layered texture framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferTextureLayer(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTextureLayerARB(
    GLenum target,
    GLenum attachment,
    GLuint texture,
    GLint level,
    GLint layer) {
    auto* context = requireCurrentContext("glFramebufferTextureLayerARB");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment)) {
        recordValidationError(
            context,
            "glFramebufferTextureLayerARB",
            GL_INVALID_ENUM,
            "attachment is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            0,
            texture,
            level,
            layer,
            false,
            GLContext::FramebufferTextureNameError::InvalidValue)) {
        markFramebufferFunction(
            FunctionId::glFramebufferTextureLayerARB,
            "ARB single-layer texture framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace(
            "glFramebufferTextureLayerARB(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTextureFaceARB(
    GLenum target,
    GLenum attachment,
    GLuint texture,
    GLint level,
    GLenum face) {
    auto* context = requireCurrentContext("glFramebufferTextureFaceARB");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment) || !isCubeMapFace(face)) {
        recordValidationError(
            context,
            "glFramebufferTextureFaceARB",
            GL_INVALID_ENUM,
            "attachment or cube-map face is invalid");
        return;
    }
    if (context->framebufferTexture(
            target,
            attachment,
            face,
            texture,
            level,
            0,
            false,
            GLContext::FramebufferTextureNameError::InvalidValue)) {
        markFramebufferFunction(
            FunctionId::glFramebufferTextureFaceARB,
            "ARB cube-face texture framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace(
            "glFramebufferTextureFaceARB(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferTextureMultiviewOVR(GLenum target,
                                               GLenum attachment,
                                               GLuint texture,
                                               GLint level,
                                               GLint baseViewIndex,
                                               GLsizei numViews) {
    auto* context = requireCurrentContext("glFramebufferTextureMultiviewOVR");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment)) {
        recordValidationError(context, "glFramebufferTextureMultiviewOVR", GL_INVALID_ENUM, "attachment is invalid");
        return;
    }
    if (context->framebufferTextureMultiviewOVR(target, attachment, texture, level, baseViewIndex, numViews)) {
        markFramebufferFunction(FunctionId::glFramebufferTextureMultiviewOVR, "OVR multiview framebuffer texture attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferTextureMultiviewOVR(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer) {
    auto* context = requireCurrentContext("glFramebufferRenderbuffer");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment) || renderbuffertarget != GL_RENDERBUFFER) {
        recordValidationError(context, "glFramebufferRenderbuffer", GL_INVALID_ENUM, "attachment or renderbuffer target is invalid");
        return;
    }
    if (context->framebufferRenderbuffer(target, attachment, renderbuffertarget, renderbuffer)) {
        markFramebufferFunction(FunctionId::glFramebufferRenderbuffer, "Renderbuffer framebuffer attachments are tracked.");
        Runtime::shared().recordBootstrapTrace("glFramebufferRenderbuffer(" + std::to_string(attachment) + ")");
    }
}

void APIENTRY glBlitFramebuffer(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter) {
    auto* context = requireCurrentContext("glBlitFramebuffer");
    if (context == nullptr) {
        return;
    }
    if (context->blitFramebuffer(srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1, mask, filter)) {
        markFramebufferFunction(FunctionId::glBlitFramebuffer, "Framebuffer-to-framebuffer blits route through CPU shadow attachments.");
        Runtime::shared().recordBootstrapTrace("glBlitFramebuffer(" + std::to_string(mask) + ")");
    }
}

void APIENTRY glGetFramebufferAttachmentParameteriv(GLenum target, GLenum attachment, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetFramebufferAttachmentParameteriv");
    if (context == nullptr) {
        return;
    }
    if (!isValidFramebufferAttachment(attachment) || !isValidFramebufferAttachmentPname(pname)) {
        recordValidationError(context, "glGetFramebufferAttachmentParameteriv", GL_INVALID_ENUM, "attachment or pname is invalid");
        return;
    }
    if (context->getFramebufferAttachmentParameterInteger(target, attachment, pname, params)) {
        markFramebufferFunction(FunctionId::glGetFramebufferAttachmentParameteriv, "Framebuffer attachment parameters are queryable.");
        Runtime::shared().recordBootstrapTrace("glGetFramebufferAttachmentParameteriv(" + std::to_string(pname) + ")");
    }
}

void APIENTRY glGenSamplers(GLsizei count, GLuint* samplers) {
    auto* context = requireCurrentContext("glGenSamplers");
    if (context == nullptr) {
        return;
    }
    if (context->genSamplers(count, samplers)) {
        markTextureFunction(FunctionId::glGenSamplers, "Sampler names are generated in the object store.");
        Runtime::shared().recordBootstrapTrace("glGenSamplers(" + std::to_string(count) + ")");
    }
}

void APIENTRY glDeleteSamplers(GLsizei count, const GLuint* samplers) {
    auto* context = requireCurrentContext("glDeleteSamplers");
    if (context == nullptr) {
        return;
    }
    if (context->deleteSamplers(count, samplers)) {
        markTextureFunction(FunctionId::glDeleteSamplers, "Sampler names are deleted and stale bindings are cleared.");
        Runtime::shared().recordBootstrapTrace("glDeleteSamplers(" + std::to_string(count) + ")");
    }
}

GLboolean APIENTRY glIsSampler(GLuint sampler) {
    auto* context = requireCurrentContext("glIsSampler");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markTextureFunction(FunctionId::glIsSampler, "Sampler object existence queries are live.");
    Runtime::shared().recordBootstrapTrace("glIsSampler(" + std::to_string(sampler) + ")");
    return context->isSampler(sampler) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBindSampler(GLuint unit, GLuint sampler) {
    auto* context = requireCurrentContext("glBindSampler");
    if (context == nullptr) {
        return;
    }
    if (unit >= kPhaseAMaxTextureUnits) {
        recordValidationError(context, "glBindSampler", GL_INVALID_VALUE, "sampler unit exceeds Phase A limit");
        return;
    }
    if (context->bindSampler(unit, sampler)) {
        markTextureFunction(FunctionId::glBindSampler, "Sampler bindings are tracked per texture unit.");
        Runtime::shared().recordBootstrapTrace("glBindSampler(" + std::to_string(unit) + ", " + std::to_string(sampler) + ")");
    }
}

void APIENTRY glSamplerParameteri(GLuint sampler, GLenum pname, GLint param) {
    // GL 4.6 §8.10.3 — scalar glSamplerParameteri/f rejects
    // 4-component pnames with INVALID_ENUM. CTS
    // `texture_border_clamp.border_color_errors` asserts this.
    if (pname == GL_TEXTURE_BORDER_COLOR) {
        auto* context = requireCurrentContext("glSamplerParameteri");
        if (context) recordValidationError(context, "glSamplerParameteri", GL_INVALID_ENUM,
            "pname takes a 4-component vector; use glSamplerParameteriv");
        return;
    }
    glSamplerParameteriv(sampler, pname, &param);
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glSamplerParameteri, kPhaseATextureTestId, "Sampler scalar integer parameters route through the canonical parameter store.");
}

void APIENTRY glSamplerParameteriv(GLuint sampler, GLenum pname, const GLint* param) {
    auto* context = requireCurrentContext("glSamplerParameteriv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glSamplerParameteriv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (!validateTextureParameterValues(pname, param)) {
        recordValidationError(context, "glSamplerParameteriv", param == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->samplerParameterInteger(sampler, pname, param, /*normalizedBorderColor=*/true)) {
        markTextureFunction(FunctionId::glSamplerParameteriv, "Sampler integer-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glSamplerParameteriv(" + std::to_string(sampler) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glSamplerParameterf(GLuint sampler, GLenum pname, GLfloat param) {
    if (pname == GL_TEXTURE_BORDER_COLOR) {
        auto* context = requireCurrentContext("glSamplerParameterf");
        if (context) recordValidationError(context, "glSamplerParameterf", GL_INVALID_ENUM,
            "pname takes a 4-component vector; use glSamplerParameterfv");
        return;
    }
    glSamplerParameterfv(sampler, pname, &param);
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glSamplerParameterf, kPhaseATextureTestId, "Sampler scalar float parameters route through the canonical parameter store.");
}

void APIENTRY glSamplerParameterfv(GLuint sampler, GLenum pname, const GLfloat* param) {
    auto* context = requireCurrentContext("glSamplerParameterfv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glSamplerParameterfv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (!validateTextureParameterValues(pname, param)) {
        recordValidationError(context, "glSamplerParameterfv", param == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->samplerParameterFloat(sampler, pname, param)) {
        markTextureFunction(FunctionId::glSamplerParameterfv, "Sampler float-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glSamplerParameterfv(" + std::to_string(sampler) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glSamplerParameterIiv(GLuint sampler, GLenum pname, const GLint* param) {
    // Not glSamplerParameteriv: the Iiv entry stores GL_TEXTURE_BORDER_COLOR
    // unmodified where the iv entry normalizes it (GL 4.6 §8.10). Forwarding
    // turned CTS texture_border_clamp's integer border of 255 into 255 / 2^31.
    auto* context = requireCurrentContext("glSamplerParameterIiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glSamplerParameterIiv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (!validateTextureParameterValues(pname, param)) {
        recordValidationError(context, "glSamplerParameterIiv", param == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->samplerParameterInteger(sampler, pname, param, /*normalizedBorderColor=*/false)) {
        markTextureFunction(FunctionId::glSamplerParameterIiv, "Sampler integer-vector parameters are tracked.");
    }
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glSamplerParameterIiv, kPhaseATextureTestId, "Sampler integer-vector parameters route through the canonical parameter store.");
}

void APIENTRY glSamplerParameterIuiv(GLuint sampler, GLenum pname, const GLuint* param) {
    auto* context = requireCurrentContext("glSamplerParameterIuiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname) || param == nullptr) {
        recordValidationError(context, "glSamplerParameterIuiv", param == nullptr ? GL_INVALID_VALUE : GL_INVALID_ENUM, "pname or param is invalid");
        return;
    }
    GLint converted[4] = {static_cast<GLint>(param[0]), 0, 0, 0};
    if (pname == GL_TEXTURE_BORDER_COLOR) {
        converted[1] = static_cast<GLint>(param[1]);
        converted[2] = static_cast<GLint>(param[2]);
        converted[3] = static_cast<GLint>(param[3]);
    }
    if (!validateTextureParameterValues(pname, converted)) {
        recordValidationError(context, "glSamplerParameterIuiv", GL_INVALID_ENUM, "parameter value is invalid");
        return;
    }
    if (context->samplerParameterUnsignedInteger(sampler, pname, param)) {
        markTextureFunction(FunctionId::glSamplerParameterIuiv, "Sampler unsigned integer-vector parameters are tracked.");
        Runtime::shared().recordBootstrapTrace("glSamplerParameterIuiv(" + std::to_string(sampler) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetSamplerParameteriv(GLuint sampler, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetSamplerParameteriv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glGetSamplerParameteriv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (context->getSamplerParameterInteger(sampler, pname, params, /*normalizedBorderColor=*/true)) {
        markTextureFunction(FunctionId::glGetSamplerParameteriv, "Sampler integer parameter queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetSamplerParameteriv(" + std::to_string(sampler) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetSamplerParameterfv(GLuint sampler, GLenum pname, GLfloat* params) {
    auto* context = requireCurrentContext("glGetSamplerParameterfv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glGetSamplerParameterfv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (context->getSamplerParameterFloat(sampler, pname, params)) {
        markTextureFunction(FunctionId::glGetSamplerParameterfv, "Sampler float parameter queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetSamplerParameterfv(" + std::to_string(sampler) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glGetSamplerParameterIiv(GLuint sampler, GLenum pname, GLint* params) {
    // Not glGetSamplerParameteriv: the Iiv query reads the border colour
    // unmodified where the iv query scales it (GL 4.6 §8.11).
    auto* context = requireCurrentContext("glGetSamplerParameterIiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glGetSamplerParameterIiv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (context->getSamplerParameterInteger(sampler, pname, params, /*normalizedBorderColor=*/false)) {
        markTextureFunction(FunctionId::glGetSamplerParameterIiv, "Sampler integer parameter queries are live.");
    }
    Runtime::shared().coverageStore().markSmokeTested(FunctionId::glGetSamplerParameterIiv, kPhaseATextureTestId, "Sampler integer parameter queries route through the canonical parameter store.");
}

void APIENTRY glGetSamplerParameterIuiv(GLuint sampler, GLenum pname, GLuint* params) {
    auto* context = requireCurrentContext("glGetSamplerParameterIuiv");
    if (context == nullptr) {
        return;
    }
    if (!isValidSamplerParameterPname(pname)) {
        recordValidationError(context, "glGetSamplerParameterIuiv", GL_INVALID_ENUM, "pname is invalid for sampler objects");
        return;
    }
    if (context->getSamplerParameterUnsignedInteger(sampler, pname, params)) {
        markTextureFunction(FunctionId::glGetSamplerParameterIuiv, "Sampler unsigned parameter queries are live.");
        Runtime::shared().recordBootstrapTrace("glGetSamplerParameterIuiv(" + std::to_string(sampler) + ", " + std::to_string(pname) + ")");
    }
}

void APIENTRY glEnable(GLenum cap) {
    auto* context = requireCurrentContext("glEnable");
    if (context == nullptr) {
        return;
    }
    if (isTextureGenCap(cap) && !activeTextureUnitSupportsTexGen(*context)) {
        recordValidationError(context, "glEnable", GL_INVALID_OPERATION,
                              "texture generation requires an active unit below GL_MAX_TEXTURE_COORDS");
        return;
    }
    if (admitsLegacyClientArrayCap(cap)) {
        (void)context->setLegacyClientArrayEnabled(cap, true);
        Runtime::shared().recordBootstrapTrace("glEnable(" + std::to_string(cap) + ") -> legacy client array");
        return;
    }
    if (isCompatNoOpEnableCap(cap)) {
        // Compat-profile no-op: trace the call so diagnostics can show
        // the legacy probe but don't push an error or update state.
        Runtime::shared().recordBootstrapTrace(
            "glEnable(0x" + [](GLenum c) {
                std::ostringstream out;
                out << std::hex << std::uppercase << c;
                return out.str();
            }(cap) + ") -> compat no-op");
        return;
    }
    if (!isValidEnableCap(cap)) {
        recordValidationError(context, "glEnable", GL_INVALID_ENUM, buildUnknownCapMessage(cap));
        return;
    }
    context->setEnabled(cap, true);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glEnable,
        kPhaseAStateTestId,
        "Enable-state mirror updates canonical GL state."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glEnable(" + std::to_string(cap) + ")");
}

void APIENTRY glDisable(GLenum cap) {
    auto* context = requireCurrentContext("glDisable");
    if (context == nullptr) {
        return;
    }
    if (isTextureGenCap(cap) && !activeTextureUnitSupportsTexGen(*context)) {
        recordValidationError(context, "glDisable", GL_INVALID_OPERATION,
                              "texture generation requires an active unit below GL_MAX_TEXTURE_COORDS");
        return;
    }
    if (admitsLegacyClientArrayCap(cap)) {
        (void)context->setLegacyClientArrayEnabled(cap, false);
        Runtime::shared().recordBootstrapTrace("glDisable(" + std::to_string(cap) + ") -> legacy client array");
        return;
    }
    if (isCompatNoOpEnableCap(cap)) {
        Runtime::shared().recordBootstrapTrace(
            "glDisable(0x" + [](GLenum c) {
                std::ostringstream out;
                out << std::hex << std::uppercase << c;
                return out.str();
            }(cap) + ") -> compat no-op");
        return;
    }
    if (!isValidEnableCap(cap)) {
        recordValidationError(context, "glDisable", GL_INVALID_ENUM, buildUnknownCapMessage(cap));
        return;
    }
    context->setEnabled(cap, false);
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glDisable,
        kPhaseAStateTestId,
        "Enable-state mirror updates canonical GL state."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glDisable(" + std::to_string(cap) + ")");
}

GLboolean APIENTRY glIsEnabled(GLenum cap) {
    auto* context = requireCurrentContext("glIsEnabled");
    if (context == nullptr) {
        return GL_FALSE;
    }
    if (admitsLegacyClientArrayQueryCap(cap)) {
        Runtime::shared().recordBootstrapTrace("glIsEnabled(" + std::to_string(cap) + ") -> legacy client array");
        return context->isLegacyClientArrayEnabled(cap) ? GL_TRUE : GL_FALSE;
    }
    // GL_NV_primitive_restart: PRIMITIVE_RESTART_NV, the primitive restart
    // enable (the extension's New State), while the extension is
    // available.
    if (cap == GL_PRIMITIVE_RESTART_NV && extensions::nvPrimitiveRestartAvailable()) {
        return context->isEnabled(GL_PRIMITIVE_RESTART) ? GL_TRUE : GL_FALSE;
    }
    if (isCompatNoOpEnableCap(cap)) {
        // Compat no-op caps always read as disabled — they have no
        // backing state because the underlying pipeline stage was
        // removed in core 3.2. No error pushed.
        Runtime::shared().recordBootstrapTrace(
            "glIsEnabled(0x" + [](GLenum c) {
                std::ostringstream out;
                out << std::hex << std::uppercase << c;
                return out.str();
            }(cap) + ") -> compat no-op (false)");
        return GL_FALSE;
    }
    if (!isValidEnableCap(cap)) {
        recordValidationError(context, "glIsEnabled", GL_INVALID_ENUM, buildUnknownCapMessage(cap));
        return GL_FALSE;
    }
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glIsEnabled,
        kPhaseAStateTestId,
        "Enable-state mirror answers canonical GL state queries."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    Runtime::shared().recordBootstrapTrace("glIsEnabled(" + std::to_string(cap) + ")");
    return context->isEnabled(cap) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glBlendFunc(GLenum srcFactor, GLenum dstFactor) {
    auto* context = requireCurrentContext("glBlendFunc");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [srcFactor, dstFactor] { glBlendFunc(srcFactor, dstFactor); })) {
        return;
    }
    if (!isValidBlendFactor(srcFactor) || !isValidBlendFactor(dstFactor)) {
        recordValidationError(context, "glBlendFunc", GL_INVALID_ENUM, "blend factor is invalid");
        return;
    }
    context->setBlendFuncSeparate(srcFactor, dstFactor, srcFactor, dstFactor);
    markStateFunction(FunctionId::glBlendFunc, "Blend factor state is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glBlendFunc(" + std::to_string(srcFactor) + ", " + std::to_string(dstFactor) + ")");
}

void APIENTRY glBlendFuncSeparate(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha) {
    auto* context = requireCurrentContext("glBlendFuncSeparate");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [srcRGB, dstRGB, srcAlpha, dstAlpha] { glBlendFuncSeparate(srcRGB, dstRGB, srcAlpha, dstAlpha); })) {
        return;
    }
    if (!isValidBlendFactor(srcRGB) || !isValidBlendFactor(dstRGB)
        || !isValidBlendFactor(srcAlpha) || !isValidBlendFactor(dstAlpha)) {
        recordValidationError(context, "glBlendFuncSeparate", GL_INVALID_ENUM, "blend factor is invalid");
        return;
    }
    context->setBlendFuncSeparate(srcRGB, dstRGB, srcAlpha, dstAlpha);
    markStateFunction(FunctionId::glBlendFuncSeparate, "Separate RGB/alpha blend factors are tracked.");
    Runtime::shared().recordBootstrapTrace("glBlendFuncSeparate()");
}

void APIENTRY glBlendEquation(GLenum mode) {
    auto* context = requireCurrentContext("glBlendEquation");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [mode] { glBlendEquation(mode); })) {
        return;
    }
    if (!isValidBlendEquation(mode) && !isAdvancedBlendEquation(mode)) {
        recordValidationError(context, "glBlendEquation", GL_INVALID_ENUM, "blend equation is invalid");
        return;
    }
    context->setBlendEquationSeparate(mode, mode);
    markStateFunction(FunctionId::glBlendEquation, "Blend equation state is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glBlendEquation(" + std::to_string(mode) + ")");
}

void APIENTRY glBlendEquationSeparate(GLenum modeRGB, GLenum modeAlpha) {
    auto* context = requireCurrentContext("glBlendEquationSeparate");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [modeRGB, modeAlpha] { glBlendEquationSeparate(modeRGB, modeAlpha); })) {
        return;
    }
    if (!isValidBlendEquation(modeRGB) || !isValidBlendEquation(modeAlpha)) {
        recordValidationError(context, "glBlendEquationSeparate", GL_INVALID_ENUM, "blend equation is invalid");
        return;
    }
    context->setBlendEquationSeparate(modeRGB, modeAlpha);
    markStateFunction(FunctionId::glBlendEquationSeparate, "Separate RGB/alpha blend equations are tracked.");
    Runtime::shared().recordBootstrapTrace("glBlendEquationSeparate()");
}

void APIENTRY glBlendFunci(GLuint buf, GLenum src, GLenum dst) {
    auto* context = requireCurrentContext("glBlendFunci");
    if (context == nullptr) {
        return;
    }
    if (!isValidBlendFactor(src) || !isValidBlendFactor(dst)) {
        recordValidationError(context, "glBlendFunci", GL_INVALID_ENUM, "blend factor is invalid");
        return;
    }
    if (buf >= 8) {
        recordValidationError(context, "glBlendFunci", GL_INVALID_VALUE, "draw buffer index out of range");
        return;
    }
    context->setBlendFuncSeparatei(buf, src, dst, src, dst);
    markStateFunction(FunctionId::glBlendFunci, "Indexed blend func state is tracked per draw buffer.");
}

void APIENTRY glBlendFuncSeparatei(GLuint buf, GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha) {
    auto* context = requireCurrentContext("glBlendFuncSeparatei");
    if (context == nullptr) {
        return;
    }
    if (!isValidBlendFactor(srcRGB) || !isValidBlendFactor(dstRGB)
        || !isValidBlendFactor(srcAlpha) || !isValidBlendFactor(dstAlpha)) {
        recordValidationError(context, "glBlendFuncSeparatei", GL_INVALID_ENUM, "blend factor is invalid");
        return;
    }
    if (buf >= 8) {
        recordValidationError(context, "glBlendFuncSeparatei", GL_INVALID_VALUE, "draw buffer index out of range");
        return;
    }
    context->setBlendFuncSeparatei(buf, srcRGB, dstRGB, srcAlpha, dstAlpha);
    markStateFunction(FunctionId::glBlendFuncSeparatei, "Indexed separate blend func state is tracked per draw buffer.");
}

void APIENTRY glBlendEquationi(GLuint buf, GLenum mode) {
    auto* context = requireCurrentContext("glBlendEquationi");
    if (context == nullptr) {
        return;
    }
    if (!isValidBlendEquation(mode)) {
        recordValidationError(context, "glBlendEquationi", GL_INVALID_ENUM, "blend equation is invalid");
        return;
    }
    if (buf >= 8) {
        recordValidationError(context, "glBlendEquationi", GL_INVALID_VALUE, "draw buffer index out of range");
        return;
    }
    context->setBlendEquationSeparatei(buf, mode, mode);
    markStateFunction(FunctionId::glBlendEquationi, "Indexed blend equation state is tracked per draw buffer.");
}

void APIENTRY glBlendEquationSeparatei(GLuint buf, GLenum modeRGB, GLenum modeAlpha) {
    auto* context = requireCurrentContext("glBlendEquationSeparatei");
    if (context == nullptr) {
        return;
    }
    if (!isValidBlendEquation(modeRGB) || !isValidBlendEquation(modeAlpha)) {
        recordValidationError(context, "glBlendEquationSeparatei", GL_INVALID_ENUM, "blend equation is invalid");
        return;
    }
    if (buf >= 8) {
        recordValidationError(context, "glBlendEquationSeparatei", GL_INVALID_VALUE, "draw buffer index out of range");
        return;
    }
    context->setBlendEquationSeparatei(buf, modeRGB, modeAlpha);
    markStateFunction(FunctionId::glBlendEquationSeparatei, "Indexed separate blend equation state is tracked per draw buffer.");
}

void APIENTRY glBlendBarrier(void) {
    auto* context = requireCurrentContext("glBlendBarrier");
    if (context == nullptr) {
        return;
    }
    markStateFunction(FunctionId::glBlendBarrier, "Advanced blend barrier is accepted.");
    Runtime::shared().recordBootstrapTrace("glBlendBarrier()");
}

void APIENTRY glBlendBarrierKHR(void) {
    auto* context = requireCurrentContext("glBlendBarrierKHR");
    if (context == nullptr) {
        return;
    }
    markStateFunction(FunctionId::glBlendBarrierKHR, "KHR advanced blend barrier alias is accepted.");
    Runtime::shared().recordBootstrapTrace("glBlendBarrierKHR()");
}

void APIENTRY glMinSampleShading(GLfloat value) {
    auto* context = requireCurrentContext("glMinSampleShading");
    if (context == nullptr) {
        return;
    }
    context->setMinSampleShading(value);
    markStateFunction(FunctionId::glMinSampleShading, "Minimum sample shading value is tracked.");
}

// GL_NV_alpha_to_coverage_dither_control: the kind of conversion alpha to
// coverage makes (GLContextState.inc.mm). appglGetProcAddress resolves the
// command only while extensions::nvAlphaToCoverageDitherControlRequested() is
// true; while it is false a call through the exported symbol returns at once.
void APIENTRY glAlphaToCoverageDitherControlNV(GLenum mode) {
    if (!extensions::nvAlphaToCoverageDitherControlRequested()) {
        return;
    }
    auto* context = requireCurrentContext("glAlphaToCoverageDitherControlNV");
    if (context == nullptr) {
        return;
    }
    if (context->setAlphaToCoverageDitherControl(mode)) {
        markStateFunction(FunctionId::glAlphaToCoverageDitherControlNV,
                          "AlphaToCoverageDitherControlNV sets the dither mode of alpha to coverage.");
    }
}

void APIENTRY glBlendColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    auto* context = requireCurrentContext("glBlendColor");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [red, green, blue, alpha] { glBlendColor(red, green, blue, alpha); })) {
        return;
    }
    context->setBlendColor(red, green, blue, alpha);
    markStateFunction(FunctionId::glBlendColor, "Constant blend color is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace(
        "glBlendColor(" + formatFloat(red) + ", " + formatFloat(green) + ", "
        + formatFloat(blue) + ", " + formatFloat(alpha) + ")"
    );
}

void APIENTRY glColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) {
    auto* context = requireCurrentContext("glColorMask");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [red, green, blue, alpha] { glColorMask(red, green, blue, alpha); })) {
        return;
    }
    context->setColorMask(red, green, blue, alpha);
    markStateFunction(FunctionId::glColorMask, "Global color write mask is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glColorMask()");
}

void APIENTRY glColorMaski(GLuint index, GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha) {
    auto* context = requireCurrentContext("glColorMaski");
    if (context == nullptr) {
        return;
    }
    if (index >= kPhaseAMaxDrawBuffers) {
        recordValidationError(context, "glColorMaski", GL_INVALID_VALUE, "draw-buffer index exceeds Phase A limit");
        return;
    }
    context->setColorMaski(index, red, green, blue, alpha);
    markStateFunction(FunctionId::glColorMaski, "Indexed color write mask state is tracked.");
    Runtime::shared().recordBootstrapTrace("glColorMaski(" + std::to_string(index) + ")");
}

void APIENTRY glDepthFunc(GLenum func) {
    auto* context = requireCurrentContext("glDepthFunc");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [func] { glDepthFunc(func); })) {
        return;
    }
    if (!isValidCompareFunc(func)) {
        recordValidationError(context, "glDepthFunc", GL_INVALID_ENUM, "depth function is invalid");
        return;
    }
    context->setDepthFunc(func);
    markStateFunction(FunctionId::glDepthFunc, "Depth compare function is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glDepthFunc(" + std::to_string(func) + ")");
}

void APIENTRY glDepthMask(GLboolean flag) {
    auto* context = requireCurrentContext("glDepthMask");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [flag] { glDepthMask(flag); })) {
        return;
    }
    context->setDepthMask(flag);
    markStateFunction(FunctionId::glDepthMask, "Depth write mask is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glDepthMask()");
}

void APIENTRY glStencilFunc(GLenum func, GLint ref, GLuint mask) {
    auto* context = requireCurrentContext("glStencilFunc");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [func, ref, mask] { glStencilFunc(func, ref, mask); })) {
        return;
    }
    if (!isValidCompareFunc(func)) {
        recordValidationError(context, "glStencilFunc", GL_INVALID_ENUM, "compare function is invalid");
        return;
    }
    context->setStencilFuncSeparate(GL_FRONT_AND_BACK, func, ref, mask);
    markStateFunction(FunctionId::glStencilFunc, "Front/back stencil compare state is tracked.");
    Runtime::shared().recordBootstrapTrace("glStencilFunc()");
}

void APIENTRY glStencilFuncSeparate(GLenum face, GLenum func, GLint ref, GLuint mask) {
    auto* context = requireCurrentContext("glStencilFuncSeparate");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [face, func, ref, mask] { glStencilFuncSeparate(face, func, ref, mask); })) {
        return;
    }
    if (!isValidStencilFace(face) || !isValidCompareFunc(func)) {
        recordValidationError(context, "glStencilFuncSeparate", GL_INVALID_ENUM, "face or compare function is invalid");
        return;
    }
    context->setStencilFuncSeparate(face, func, ref, mask);
    markStateFunction(FunctionId::glStencilFuncSeparate, "Separate stencil compare state is tracked.");
    Runtime::shared().recordBootstrapTrace("glStencilFuncSeparate()");
}

void APIENTRY glStencilOp(GLenum fail, GLenum depthFail, GLenum depthPass) {
    auto* context = requireCurrentContext("glStencilOp");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [fail, depthFail, depthPass] { glStencilOp(fail, depthFail, depthPass); })) {
        return;
    }
    if (!isValidStencilOp(fail) || !isValidStencilOp(depthFail) || !isValidStencilOp(depthPass)) {
        recordValidationError(context, "glStencilOp", GL_INVALID_ENUM, "stencil operation is invalid");
        return;
    }
    context->setStencilOpSeparate(GL_FRONT_AND_BACK, fail, depthFail, depthPass);
    markStateFunction(FunctionId::glStencilOp, "Front/back stencil operation state is tracked.");
    Runtime::shared().recordBootstrapTrace("glStencilOp()");
}

void APIENTRY glStencilOpSeparate(GLenum face, GLenum fail, GLenum depthFail, GLenum depthPass) {
    auto* context = requireCurrentContext("glStencilOpSeparate");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [face, fail, depthFail, depthPass] { glStencilOpSeparate(face, fail, depthFail, depthPass); })) {
        return;
    }
    if (!isValidStencilFace(face) || !isValidStencilOp(fail)
        || !isValidStencilOp(depthFail) || !isValidStencilOp(depthPass)) {
        recordValidationError(context, "glStencilOpSeparate", GL_INVALID_ENUM, "face or stencil operation is invalid");
        return;
    }
    context->setStencilOpSeparate(face, fail, depthFail, depthPass);
    markStateFunction(FunctionId::glStencilOpSeparate, "Separate stencil operation state is tracked.");
    Runtime::shared().recordBootstrapTrace("glStencilOpSeparate()");
}

void APIENTRY glStencilMask(GLuint mask) {
    auto* context = requireCurrentContext("glStencilMask");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [mask] { glStencilMask(mask); })) {
        return;
    }
    context->setStencilMaskSeparate(GL_FRONT_AND_BACK, mask);
    markStateFunction(FunctionId::glStencilMask, "Front/back stencil write mask is tracked.");
    Runtime::shared().recordBootstrapTrace("glStencilMask(" + std::to_string(mask) + ")");
}

void APIENTRY glStencilMaskSeparate(GLenum face, GLuint mask) {
    auto* context = requireCurrentContext("glStencilMaskSeparate");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [face, mask] { glStencilMaskSeparate(face, mask); })) {
        return;
    }
    if (!isValidStencilFace(face)) {
        recordValidationError(context, "glStencilMaskSeparate", GL_INVALID_ENUM, "face is invalid");
        return;
    }
    context->setStencilMaskSeparate(face, mask);
    markStateFunction(FunctionId::glStencilMaskSeparate, "Separate stencil write masks are tracked.");
    Runtime::shared().recordBootstrapTrace("glStencilMaskSeparate()");
}

void APIENTRY glCullFace(GLenum mode) {
    auto* context = requireCurrentContext("glCullFace");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [mode] { glCullFace(mode); })) {
        return;
    }
    if (!isValidCullFaceMode(mode)) {
        recordValidationError(context, "glCullFace", GL_INVALID_ENUM, "cull-face mode is invalid");
        return;
    }
    context->setCullFace(mode);
    markStateFunction(FunctionId::glCullFace, "Cull-face mode is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glCullFace(" + std::to_string(mode) + ")");
}

void APIENTRY glFrontFace(GLenum mode) {
    auto* context = requireCurrentContext("glFrontFace");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [mode] { glFrontFace(mode); })) {
        return;
    }
    if (!isValidFrontFace(mode)) {
        recordValidationError(context, "glFrontFace", GL_INVALID_ENUM, "front-face winding is invalid");
        return;
    }
    context->setFrontFace(mode);
    markStateFunction(FunctionId::glFrontFace, "Front-face winding is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glFrontFace(" + std::to_string(mode) + ")");
}

void APIENTRY glPolygonOffset(GLfloat factor, GLfloat units) {
    auto* context = requireCurrentContext("glPolygonOffset");
    if (context == nullptr) {
        return;
    }
    context->setPolygonOffset(factor, units);
    markStateFunction(FunctionId::glPolygonOffset, "Polygon offset factor/units are tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glPolygonOffset(" + formatFloat(factor) + ", " + formatFloat(units) + ")");
}

void APIENTRY glLineWidth(GLfloat width) {
    auto* context = requireCurrentContext("glLineWidth");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [width] { glLineWidth(width); })) {
        return;
    }
    if (!std::isfinite(width) || width <= 0.0f) {
        recordValidationError(context, "glLineWidth", GL_INVALID_VALUE, "width must be positive");
        return;
    }
    // GL 4.6 appendix E.2.1: wide lines are deprecated. A forward-compatible
    // context removes them, and LineWidth above 1.0 is an INVALID_VALUE error.
    if (width > 1.0f && (context->contextFlags() & GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT) != 0) {
        recordValidationError(context, "glLineWidth", GL_INVALID_VALUE,
                              "wide lines are removed from a forward-compatible context");
        return;
    }
    context->setLineWidth(width);
    markStateFunction(FunctionId::glLineWidth, "Line width is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glLineWidth(" + formatFloat(width) + ")");
}

void APIENTRY glPointSize(GLfloat size) {
    auto* context = requireCurrentContext("glPointSize");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [size] { glPointSize(size); })) {
        return;
    }
    if (!std::isfinite(size) || size <= 0.0f) {
        recordValidationError(context, "glPointSize", GL_INVALID_VALUE, "size must be positive");
        return;
    }
    context->setPointSize(size);
    markStateFunction(FunctionId::glPointSize, "Point size is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glPointSize(" + formatFloat(size) + ")");
}

void APIENTRY glHint(GLenum target, GLenum mode) {
    auto* context = requireCurrentContext("glHint");
    if (context == nullptr) {
        return;
    }
    if (placeCommandInList(context, [target, mode] { glHint(target, mode); })) {
        return;
    }
    if (!isValidHintTarget(target) || !isValidHintMode(mode)) {
        recordValidationError(context, "glHint", GL_INVALID_ENUM, "hint target or mode is invalid");
        return;
    }
    context->setHint(target, mode);
    markStateFunction(FunctionId::glHint, "Hint state is tracked and queryable.");
    Runtime::shared().recordBootstrapTrace("glHint(" + std::to_string(target) + ", " + std::to_string(mode) + ")");
}

const GLubyte* APIENTRY glGetString(GLenum name) {
    auto* context = requireCurrentContext("glGetString");
    if (context == nullptr) {
        return nullptr;
    }
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glGetString,
        kBootstrapTestId,
        "AppGL reports conservative bootstrap identity strings."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    return context->getString(name);
}

GLenum APIENTRY glGetError(void) {
    auto* context = Runtime::shared().currentContext();
    Runtime::shared().coverageStore().markSmokeTested(
        FunctionId::glGetError,
        kBootstrapTestId,
        "Bootstrap runtime maintains a per-context error FIFO."
    );
    Runtime::shared().refreshCurrentContextClaimedVersion();
    if (context == nullptr) {
        return GL_NO_ERROR;
    }
    return context->popErrorForGetError();
}

void APIENTRY glDebugMessageControl(
    GLenum source,
    GLenum type,
    GLenum severity,
    GLsizei count,
    const GLuint* ids,
    GLboolean enabled
) {
    auto* context = requireCurrentContext("glDebugMessageControl");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugSource(source, true) || !isValidDebugType(type, true) || !isValidDebugSeverity(severity, true)) {
        recordValidationError(context, "glDebugMessageControl", GL_INVALID_ENUM, "source, type, or severity is invalid");
        return;
    }
    if (count < 0 || (count > 0 && ids == nullptr)) {
        recordValidationError(context, "glDebugMessageControl", GL_INVALID_VALUE, "count/ids are invalid");
        return;
    }
    context->setDebugMessageControl(source, type, severity, count, ids, enabled);
    markDebugFunction(FunctionId::glDebugMessageControl, "Debug message filtering rules are tracked.");
    Runtime::shared().recordBootstrapTrace("glDebugMessageControl()");
}

void APIENTRY glDebugMessageInsert(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar* buf) {
    auto* context = requireCurrentContext("glDebugMessageInsert");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugInsertSource(source) || !isValidDebugType(type, false) || !isValidDebugSeverity(severity, false)) {
        recordValidationError(context, "glDebugMessageInsert", GL_INVALID_ENUM, "source, type, or severity is invalid");
        return;
    }
    if (length < 0 && buf == nullptr) {
        recordValidationError(context, "glDebugMessageInsert", GL_INVALID_VALUE, "message must be non-null");
        return;
    }
    if (length > 0 && buf == nullptr) {
        recordValidationError(context, "glDebugMessageInsert", GL_INVALID_VALUE, "message must be non-null");
        return;
    }
    context->insertDebugMessage(source, type, id, severity, stringFromGLText(length, buf));
    markDebugFunction(FunctionId::glDebugMessageInsert, "Application debug messages enter the per-context log.");
    Runtime::shared().recordBootstrapTrace("glDebugMessageInsert(" + std::to_string(id) + ")");
}

void APIENTRY glDebugMessageCallback(GLDEBUGPROC callback, const void* userParam) {
    auto* context = requireCurrentContext("glDebugMessageCallback");
    if (context == nullptr) {
        return;
    }
    context->setDebugCallback(callback, userParam);
    markDebugFunction(FunctionId::glDebugMessageCallback, "Debug callback and user pointer are tracked.");
    Runtime::shared().recordBootstrapTrace("glDebugMessageCallback(callback)");
}

GLuint APIENTRY glGetDebugMessageLog(
    GLuint count,
    GLsizei bufSize,
    GLenum* sources,
    GLenum* types,
    GLuint* ids,
    GLenum* severities,
    GLsizei* lengths,
    GLchar* messageLog
) {
    auto* context = requireCurrentContext("glGetDebugMessageLog");
    if (context == nullptr) {
        return 0;
    }
    const GLuint delivered = context->getDebugMessageLog(count, bufSize, sources, types, ids, severities, lengths, messageLog);
    markDebugFunction(FunctionId::glGetDebugMessageLog, "Per-context debug messages can be drained through glGetDebugMessageLog.");
    Runtime::shared().recordBootstrapTrace("glGetDebugMessageLog(" + std::to_string(delivered) + ")");
    return delivered;
}

void APIENTRY glPushDebugGroup(GLenum source, GLuint id, GLsizei length, const GLchar* message) {
    auto* context = requireCurrentContext("glPushDebugGroup");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugSource(source, false)) {
        recordValidationError(context, "glPushDebugGroup", GL_INVALID_ENUM, "source is invalid");
        return;
    }
    if ((length < 0 || length > 0) && message == nullptr) {
        recordValidationError(context, "glPushDebugGroup", GL_INVALID_VALUE, "message must be non-null");
        return;
    }
    context->pushDebugGroup(source, id, stringFromGLText(length, message));
    markDebugFunction(FunctionId::glPushDebugGroup, "Debug group stack push is tracked and logged.");
    Runtime::shared().recordBootstrapTrace("glPushDebugGroup(" + std::to_string(id) + ")");
}

void APIENTRY glPopDebugGroup(void) {
    auto* context = requireCurrentContext("glPopDebugGroup");
    if (context == nullptr) {
        return;
    }
    (void)context->popDebugGroup();
    markDebugFunction(FunctionId::glPopDebugGroup, "Debug group stack pop is tracked and logged.");
    Runtime::shared().recordBootstrapTrace("glPopDebugGroup()");
}

void APIENTRY glObjectLabel(GLenum identifier, GLuint name, GLsizei length, const GLchar* label) {
    auto* context = requireCurrentContext("glObjectLabel");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugObjectIdentifier(identifier)) {
        recordValidationError(context, "glObjectLabel", GL_INVALID_ENUM, "object identifier is invalid");
        return;
    }
    if (label != nullptr && length >= static_cast<GLsizei>(1024)) {
        recordValidationError(context, "glObjectLabel", GL_INVALID_VALUE, "label length exceeds GL_MAX_LABEL_LENGTH");
        return;
    }
    if (label == nullptr) {
        context->setObjectLabel(identifier, name, {});
        markDebugFunction(FunctionId::glObjectLabel, "Named GL object labels are tracked.");
        Runtime::shared().recordBootstrapTrace("glObjectLabel(" + std::to_string(identifier) + ", " + std::to_string(name) + ")");
        return;
    }
    context->setObjectLabel(identifier, name, stringFromGLText(length, label));
    markDebugFunction(FunctionId::glObjectLabel, "Named GL object labels are tracked.");
    Runtime::shared().recordBootstrapTrace("glObjectLabel(" + std::to_string(identifier) + ", " + std::to_string(name) + ")");
}

void APIENTRY glGetObjectLabel(GLenum identifier, GLuint name, GLsizei bufSize, GLsizei* length, GLchar* label) {
    auto* context = requireCurrentContext("glGetObjectLabel");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugObjectIdentifier(identifier)) {
        recordValidationError(context, "glGetObjectLabel", GL_INVALID_ENUM, "object identifier is invalid");
        return;
    }
    context->getObjectLabel(identifier, name, bufSize, length, label);
    markDebugFunction(FunctionId::glGetObjectLabel, "Named GL object labels are queryable.");
    Runtime::shared().recordBootstrapTrace("glGetObjectLabel(" + std::to_string(identifier) + ", " + std::to_string(name) + ")");
}

void APIENTRY glObjectPtrLabel(const void* ptr, GLsizei length, const GLchar* label) {
    auto* context = requireCurrentContext("glObjectPtrLabel");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugSyncPointer(ptr)) {
        recordValidationError(context, "glObjectPtrLabel", GL_INVALID_VALUE, "ptr must be a sync object");
        return;
    }
    if (label != nullptr && length >= static_cast<GLsizei>(1024)) {
        recordValidationError(context, "glObjectPtrLabel", GL_INVALID_VALUE, "label length exceeds GL_MAX_LABEL_LENGTH");
        return;
    }
    if (label == nullptr) {
        context->setObjectPtrLabel(ptr, {});
        markDebugFunction(FunctionId::glObjectPtrLabel, "Pointer labels are tracked.");
        Runtime::shared().recordBootstrapTrace("glObjectPtrLabel()");
        return;
    }
    context->setObjectPtrLabel(ptr, stringFromGLText(length, label));
    markDebugFunction(FunctionId::glObjectPtrLabel, "Pointer labels are tracked.");
    Runtime::shared().recordBootstrapTrace("glObjectPtrLabel()");
}

void APIENTRY glGetObjectPtrLabel(const void* ptr, GLsizei bufSize, GLsizei* length, GLchar* label) {
    auto* context = requireCurrentContext("glGetObjectPtrLabel");
    if (context == nullptr) {
        return;
    }
    if (!isValidDebugSyncPointer(ptr)) {
        recordValidationError(context, "glGetObjectPtrLabel", GL_INVALID_VALUE, "ptr must be a sync object");
        return;
    }
    context->getObjectPtrLabel(ptr, bufSize, length, label);
    markDebugFunction(FunctionId::glGetObjectPtrLabel, "Pointer labels are queryable.");
    Runtime::shared().recordBootstrapTrace("glGetObjectPtrLabel()");
}

void APIENTRY glGetPointerv(GLenum pname, void** params) {
    auto* context = requireCurrentContext("glGetPointerv");
    if (context == nullptr) {
        return;
    }
    (void)context->getPointer(pname, params);
    markDebugFunction(FunctionId::glGetPointerv, "Debug callback pointers are queryable.");
    Runtime::shared().recordBootstrapTrace("glGetPointerv(" + std::to_string(pname) + ")");
}

// ============================================================================
// Group 6 — Shaders and Programs
// ============================================================================

GLuint APIENTRY glCreateShader(GLenum type) {
    auto* context = requireCurrentContext("glCreateShader");
    if (context == nullptr) {
        return 0;
    }
    const GLuint id = context->createShader(type);
    if (id != 0) {
        markShaderFunction(FunctionId::glCreateShader, "Shader objects are created with a stage tag.");
        Runtime::shared().recordBootstrapTrace("glCreateShader(" + std::to_string(type) + ") -> " + std::to_string(id));
    }
    return id;
}

void APIENTRY glDeleteShader(GLuint shader) {
    auto* context = requireCurrentContext("glDeleteShader");
    if (context == nullptr) {
        return;
    }
    if (context->deleteShader(shader)) {
        markShaderFunction(FunctionId::glDeleteShader, "Shader objects are removed from the object store.");
        Runtime::shared().recordBootstrapTrace("glDeleteShader(" + std::to_string(shader) + ")");
    }
}

GLboolean APIENTRY glIsShader(GLuint shader) {
    auto* context = requireCurrentContext("glIsShader");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markShaderFunction(FunctionId::glIsShader, "Shader existence queries are live.");
    return context->isShader(shader) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glShaderSource(GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* length) {
    auto* context = requireCurrentContext("glShaderSource");
    if (context == nullptr) {
        return;
    }
    if (context->shaderSource(shader, count, strings, length)) {
        markShaderFunction(FunctionId::glShaderSource, "Shader source strings are concatenated and stored.");
        Runtime::shared().recordBootstrapTrace("glShaderSource(" + std::to_string(shader) + ", " + std::to_string(count) + ")");
    }
}

void APIENTRY glCompileShader(GLuint shader) {
    auto* context = requireCurrentContext("glCompileShader");
    if (context == nullptr) {
        return;
    }
    const bool ok = context->compileShader(shader);
    markShaderFunction(FunctionId::glCompileShader, "Shader source is reflected for declarations.");
    Runtime::shared().recordBootstrapTrace(
        "glCompileShader(" + std::to_string(shader) + ") -> " + (ok ? "ok" : "failed")
    );
}

void APIENTRY glGetShaderiv(GLuint shader, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetShaderiv");
    if (context == nullptr) {
        return;
    }
    if (context->getShaderiv(shader, pname, params)) {
        markShaderFunction(FunctionId::glGetShaderiv, "Shader integer queries expose stage, status, and lengths.");
    }
}

void APIENTRY glGetShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    auto* context = requireCurrentContext("glGetShaderInfoLog");
    if (context == nullptr) {
        return;
    }
    if (context->getShaderInfoLog(shader, bufSize, length, infoLog)) {
        markShaderFunction(FunctionId::glGetShaderInfoLog, "Shader compile logs are queryable.");
    }
}

void APIENTRY glGetShaderSource(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* source) {
    auto* context = requireCurrentContext("glGetShaderSource");
    if (context == nullptr) {
        return;
    }
    if (context->getShaderSource(shader, bufSize, length, source)) {
        markShaderFunction(FunctionId::glGetShaderSource, "Stored shader source is queryable.");
    }
}

GLuint APIENTRY glCreateProgram(void) {
    auto* context = requireCurrentContext("glCreateProgram");
    if (context == nullptr) {
        return 0;
    }
    const GLuint id = context->createProgram();
    markProgramFunction(FunctionId::glCreateProgram, "Program objects are created in the object store.");
    Runtime::shared().recordBootstrapTrace("glCreateProgram() -> " + std::to_string(id));
    return id;
}

void APIENTRY glDeleteProgram(GLuint program) {
    auto* context = requireCurrentContext("glDeleteProgram");
    if (context == nullptr) {
        return;
    }
    if (context->deleteProgram(program)) {
        markProgramFunction(FunctionId::glDeleteProgram, "Program objects are removed and unbound on delete.");
        Runtime::shared().recordBootstrapTrace("glDeleteProgram(" + std::to_string(program) + ")");
    }
}

GLboolean APIENTRY glIsProgram(GLuint program) {
    auto* context = requireCurrentContext("glIsProgram");
    if (context == nullptr) {
        return GL_FALSE;
    }
    markProgramFunction(FunctionId::glIsProgram, "Program existence queries are live.");
    return context->isProgram(program) ? GL_TRUE : GL_FALSE;
}

void APIENTRY glAttachShader(GLuint program, GLuint shader) {
    auto* context = requireCurrentContext("glAttachShader");
    if (context == nullptr) {
        return;
    }
    if (context->attachShader(program, shader)) {
        markProgramFunction(FunctionId::glAttachShader, "Shader attachments are tracked per program.");
        Runtime::shared().recordBootstrapTrace("glAttachShader(" + std::to_string(program) + ", " + std::to_string(shader) + ")");
    }
}

void APIENTRY glDetachShader(GLuint program, GLuint shader) {
    auto* context = requireCurrentContext("glDetachShader");
    if (context == nullptr) {
        return;
    }
    if (context->detachShader(program, shader)) {
        markProgramFunction(FunctionId::glDetachShader, "Shader attachments are removable.");
        Runtime::shared().recordBootstrapTrace("glDetachShader(" + std::to_string(program) + ", " + std::to_string(shader) + ")");
    }
}

void APIENTRY glLinkProgram(GLuint program) {
    auto* context = requireCurrentContext("glLinkProgram");
    if (context == nullptr) {
        return;
    }
    // GL 4.6 §7.3: INVALID_OPERATION if program is in use by any active XFB
    // (includes paused — the spec says "not active" meaning not ended).
    if (context->isTransformFeedbackActive() &&
        program == context->state().currentProgram()) {
        recordValidationError(context, "glLinkProgram", GL_INVALID_OPERATION,
                              "cannot link the active program while transform feedback is active");
        return;
    }
    const bool ok = context->linkProgram(program);
    markProgramFunction(FunctionId::glLinkProgram, "Program link merges shader reflections and assigns locations.");
    Runtime::shared().recordBootstrapTrace(
        "glLinkProgram(" + std::to_string(program) + ") -> " + (ok ? "ok" : "failed")
    );
}

void APIENTRY glUseProgram(GLuint program) {
    auto* context = requireCurrentContext("glUseProgram");
    if (context == nullptr) {
        return;
    }
    // GL 4.6 §13.2.2: INVALID_OPERATION generated by UseProgram (any
    // program, including 0) when transform feedback is active and not
    // paused. The strict spec behavior is enforced inside
    // GLContext::useProgram (CKPT101); the duplicate dispatch-side check
    // is removed.
    //
    // Historical note (CKPT101): an older dispatch-side workaround
    // auto-ended TF on useProgram(0) to unblock CTS's gluStateReset
    // sequence (which calls useProgram(0) before endTransformFeedback)
    // when our TF was a stub. Now that TF is fully implemented (Sprint
    // 7+8 work + per-TF-object tracking via CKPT85), the workaround
    // both violates the spec (CTS api_errors_test asserts
    // INVALID_OPERATION on this exact call) AND is no longer needed
    // (gluStateReset doesn't depend on the auto-end behavior because
    // its later endTransformFeedback call works correctly).
    //
    // The context-side check at GLContext::useProgram raises
    // INVALID_OPERATION cleanly without state-mutation side effects.
    if (context->useProgram(program)) {
        markProgramFunction(FunctionId::glUseProgram, "Current program is tracked in the state mirror.");
        Runtime::shared().recordBootstrapTrace("glUseProgram(" + std::to_string(program) + ")");
    }
}

void APIENTRY glValidateProgram(GLuint program) {
    auto* context = requireCurrentContext("glValidateProgram");
    if (context == nullptr) {
        return;
    }
    context->validateProgram(program);
    markProgramFunction(FunctionId::glValidateProgram, "Program validation status is tracked.");
}

void APIENTRY glGetProgramiv(GLuint program, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetProgramiv");
    if (context == nullptr) {
        return;
    }
    if (context->getProgramiv(program, pname, params)) {
        markProgramFunction(FunctionId::glGetProgramiv, "Program integer queries expose link/validate state and counts.");
    }
}

void APIENTRY glGetProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    auto* context = requireCurrentContext("glGetProgramInfoLog");
    if (context == nullptr) {
        return;
    }
    if (context->getProgramInfoLog(program, bufSize, length, infoLog)) {
        markProgramFunction(FunctionId::glGetProgramInfoLog, "Program info logs are queryable.");
    }
}

void APIENTRY glGetAttachedShaders(GLuint program, GLsizei maxCount, GLsizei* count, GLuint* shaders) {
    auto* context = requireCurrentContext("glGetAttachedShaders");
    if (context == nullptr) {
        return;
    }
    if (context->getAttachedShaders(program, maxCount, count, shaders)) {
        markProgramFunction(FunctionId::glGetAttachedShaders, "Attached shader names are enumerable.");
    }
}

void APIENTRY glBindAttribLocation(GLuint program, GLuint index, const GLchar* name) {
    auto* context = requireCurrentContext("glBindAttribLocation");
    if (context == nullptr) {
        return;
    }
    if (context->bindAttribLocation(program, index, name)) {
        markProgramFunction(FunctionId::glBindAttribLocation, "Pre-link attribute location requests are honored.");
    }
}

GLint APIENTRY glGetAttribLocation(GLuint program, const GLchar* name) {
    auto* context = requireCurrentContext("glGetAttribLocation");
    if (context == nullptr) {
        return -1;
    }
    markProgramFunction(FunctionId::glGetAttribLocation, "Vertex attribute locations are queryable post-link.");
    return context->getAttribLocation(program, name);
}

void APIENTRY glGetActiveAttrib(GLuint program, GLuint index, GLsizei bufSize, GLsizei* length, GLint* size, GLenum* type, GLchar* name) {
    auto* context = requireCurrentContext("glGetActiveAttrib");
    if (context == nullptr) {
        return;
    }
    if (context->getActiveAttrib(program, index, bufSize, length, size, type, name)) {
        markProgramFunction(FunctionId::glGetActiveAttrib, "Active vertex attribute reflection is live.");
    }
}

GLint APIENTRY glGetUniformLocation(GLuint program, const GLchar* name) {
    auto* context = requireCurrentContext("glGetUniformLocation");
    if (context == nullptr) {
        return -1;
    }
    markProgramFunction(FunctionId::glGetUniformLocation, "Uniform locations are queryable post-link.");
    return context->getUniformLocation(program, name);
}

void APIENTRY glGetActiveUniform(GLuint program, GLuint index, GLsizei bufSize, GLsizei* length, GLint* size, GLenum* type, GLchar* name) {
    auto* context = requireCurrentContext("glGetActiveUniform");
    if (context == nullptr) {
        return;
    }
    if (context->getActiveUniform(program, index, bufSize, length, size, type, name)) {
        markProgramFunction(FunctionId::glGetActiveUniform, "Active uniform reflection is live.");
    }
}

void APIENTRY glGetUniformfv(GLuint program, GLint location, GLfloat* params) {
    auto* context = requireCurrentContext("glGetUniformfv");
    if (context == nullptr) {
        return;
    }
    if (context->getUniformfv(program, location, params)) {
        markProgramFunction(FunctionId::glGetUniformfv, "Uniform float readback is live.");
    }
}

void APIENTRY glGetUniformiv(GLuint program, GLint location, GLint* params) {
    auto* context = requireCurrentContext("glGetUniformiv");
    if (context == nullptr) {
        return;
    }
    if (context->getUniformiv(program, location, params)) {
        markProgramFunction(FunctionId::glGetUniformiv, "Uniform integer readback is live.");
    }
}

void APIENTRY glGetUniformuiv(GLuint program, GLint location, GLuint* params) {
    auto* context = requireCurrentContext("glGetUniformuiv");
    if (context == nullptr) {
        return;
    }
    if (context->getUniformuiv(program, location, params)) {
        markProgramFunction(FunctionId::glGetUniformuiv, "Uniform unsigned integer readback is live.");
    }
}

namespace {
constexpr GLContext::UniformElementType kFloatElement = GLContext::UniformElementType::Float;
constexpr GLContext::UniformElementType kIntElement = GLContext::UniformElementType::Int;
constexpr GLContext::UniformElementType kUIntElement = GLContext::UniformElementType::UnsignedInt;

inline void traceUniform(const char* name, GLint location) {
    Runtime::shared().recordBootstrapTrace(std::string(name) + "(" + std::to_string(location) + ")");
}
}  // namespace

void APIENTRY glUniform1f(GLint location, GLfloat v0) {
    auto* context = requireCurrentContext("glUniform1f");
    if (context == nullptr) return;
    GLfloat v[1] = {v0};
    if (context->setUniformScalarVector(location, kFloatElement, 1, 1, v)) {
        markProgramFunction(FunctionId::glUniform1f, "Float scalar uniforms are live.");
        traceUniform("glUniform1f", location);
    }
}
void APIENTRY glUniform2f(GLint location, GLfloat v0, GLfloat v1) {
    auto* context = requireCurrentContext("glUniform2f");
    if (context == nullptr) return;
    GLfloat v[2] = {v0, v1};
    if (context->setUniformScalarVector(location, kFloatElement, 2, 1, v)) {
        markProgramFunction(FunctionId::glUniform2f, "Float vec2 uniforms are live.");
        traceUniform("glUniform2f", location);
    }
}
void APIENTRY glUniform3f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2) {
    auto* context = requireCurrentContext("glUniform3f");
    if (context == nullptr) return;
    GLfloat v[3] = {v0, v1, v2};
    if (context->setUniformScalarVector(location, kFloatElement, 3, 1, v)) {
        markProgramFunction(FunctionId::glUniform3f, "Float vec3 uniforms are live.");
        traceUniform("glUniform3f", location);
    }
}
void APIENTRY glUniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) {
    auto* context = requireCurrentContext("glUniform4f");
    if (context == nullptr) return;
    GLfloat v[4] = {v0, v1, v2, v3};
    if (context->setUniformScalarVector(location, kFloatElement, 4, 1, v)) {
        markProgramFunction(FunctionId::glUniform4f, "Float vec4 uniforms are live.");
        traceUniform("glUniform4f", location);
    }
}

void APIENTRY glUniform1i(GLint location, GLint v0) {
    auto* context = requireCurrentContext("glUniform1i");
    if (context == nullptr) return;
    GLint v[1] = {v0};
    if (context->setUniformScalarVector(location, kIntElement, 1, 1, v)) {
        markProgramFunction(FunctionId::glUniform1i, "Int scalar uniforms are live.");
        traceUniform("glUniform1i", location);
    }
}
void APIENTRY glUniform2i(GLint location, GLint v0, GLint v1) {
    auto* context = requireCurrentContext("glUniform2i");
    if (context == nullptr) return;
    GLint v[2] = {v0, v1};
    if (context->setUniformScalarVector(location, kIntElement, 2, 1, v)) {
        markProgramFunction(FunctionId::glUniform2i, "Int vec2 uniforms are live.");
        traceUniform("glUniform2i", location);
    }
}
void APIENTRY glUniform3i(GLint location, GLint v0, GLint v1, GLint v2) {
    auto* context = requireCurrentContext("glUniform3i");
    if (context == nullptr) return;
    GLint v[3] = {v0, v1, v2};
    if (context->setUniformScalarVector(location, kIntElement, 3, 1, v)) {
        markProgramFunction(FunctionId::glUniform3i, "Int vec3 uniforms are live.");
        traceUniform("glUniform3i", location);
    }
}
void APIENTRY glUniform4i(GLint location, GLint v0, GLint v1, GLint v2, GLint v3) {
    auto* context = requireCurrentContext("glUniform4i");
    if (context == nullptr) return;
    GLint v[4] = {v0, v1, v2, v3};
    if (context->setUniformScalarVector(location, kIntElement, 4, 1, v)) {
        markProgramFunction(FunctionId::glUniform4i, "Int vec4 uniforms are live.");
        traceUniform("glUniform4i", location);
    }
}

void APIENTRY glUniform1ui(GLint location, GLuint v0) {
    auto* context = requireCurrentContext("glUniform1ui");
    if (context == nullptr) return;
    GLuint v[1] = {v0};
    if (context->setUniformScalarVector(location, kUIntElement, 1, 1, v)) {
        markProgramFunction(FunctionId::glUniform1ui, "Unsigned scalar uniforms are live.");
        traceUniform("glUniform1ui", location);
    }
}
void APIENTRY glUniform2ui(GLint location, GLuint v0, GLuint v1) {
    auto* context = requireCurrentContext("glUniform2ui");
    if (context == nullptr) return;
    GLuint v[2] = {v0, v1};
    if (context->setUniformScalarVector(location, kUIntElement, 2, 1, v)) {
        markProgramFunction(FunctionId::glUniform2ui, "Unsigned uvec2 uniforms are live.");
        traceUniform("glUniform2ui", location);
    }
}
void APIENTRY glUniform3ui(GLint location, GLuint v0, GLuint v1, GLuint v2) {
    auto* context = requireCurrentContext("glUniform3ui");
    if (context == nullptr) return;
    GLuint v[3] = {v0, v1, v2};
    if (context->setUniformScalarVector(location, kUIntElement, 3, 1, v)) {
        markProgramFunction(FunctionId::glUniform3ui, "Unsigned uvec3 uniforms are live.");
        traceUniform("glUniform3ui", location);
    }
}
void APIENTRY glUniform4ui(GLint location, GLuint v0, GLuint v1, GLuint v2, GLuint v3) {
    auto* context = requireCurrentContext("glUniform4ui");
    if (context == nullptr) return;
    GLuint v[4] = {v0, v1, v2, v3};
    if (context->setUniformScalarVector(location, kUIntElement, 4, 1, v)) {
        markProgramFunction(FunctionId::glUniform4ui, "Unsigned uvec4 uniforms are live.");
        traceUniform("glUniform4ui", location);
    }
}

void APIENTRY glUniform1fv(GLint location, GLsizei count, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniform1fv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kFloatElement, 1, count, value)) {
        markProgramFunction(FunctionId::glUniform1fv, "Float scalar uniform arrays are live.");
        traceUniform("glUniform1fv", location);
    }
}
void APIENTRY glUniform2fv(GLint location, GLsizei count, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniform2fv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kFloatElement, 2, count, value)) {
        markProgramFunction(FunctionId::glUniform2fv, "vec2 uniform arrays are live.");
        traceUniform("glUniform2fv", location);
    }
}
void APIENTRY glUniform3fv(GLint location, GLsizei count, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniform3fv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kFloatElement, 3, count, value)) {
        markProgramFunction(FunctionId::glUniform3fv, "vec3 uniform arrays are live.");
        traceUniform("glUniform3fv", location);
    }
}
void APIENTRY glUniform4fv(GLint location, GLsizei count, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniform4fv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kFloatElement, 4, count, value)) {
        markProgramFunction(FunctionId::glUniform4fv, "vec4 uniform arrays are live.");
        traceUniform("glUniform4fv", location);
    }
}
void APIENTRY glUniform1iv(GLint location, GLsizei count, const GLint* value) {
    auto* context = requireCurrentContext("glUniform1iv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kIntElement, 1, count, value)) {
        markProgramFunction(FunctionId::glUniform1iv, "Int scalar uniform arrays are live.");
        traceUniform("glUniform1iv", location);
    }
}
void APIENTRY glUniform2iv(GLint location, GLsizei count, const GLint* value) {
    auto* context = requireCurrentContext("glUniform2iv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kIntElement, 2, count, value)) {
        markProgramFunction(FunctionId::glUniform2iv, "ivec2 uniform arrays are live.");
        traceUniform("glUniform2iv", location);
    }
}
void APIENTRY glUniform3iv(GLint location, GLsizei count, const GLint* value) {
    auto* context = requireCurrentContext("glUniform3iv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kIntElement, 3, count, value)) {
        markProgramFunction(FunctionId::glUniform3iv, "ivec3 uniform arrays are live.");
        traceUniform("glUniform3iv", location);
    }
}
void APIENTRY glUniform4iv(GLint location, GLsizei count, const GLint* value) {
    auto* context = requireCurrentContext("glUniform4iv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kIntElement, 4, count, value)) {
        markProgramFunction(FunctionId::glUniform4iv, "ivec4 uniform arrays are live.");
        traceUniform("glUniform4iv", location);
    }
}
void APIENTRY glUniform1uiv(GLint location, GLsizei count, const GLuint* value) {
    auto* context = requireCurrentContext("glUniform1uiv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kUIntElement, 1, count, value)) {
        markProgramFunction(FunctionId::glUniform1uiv, "uint scalar uniform arrays are live.");
        traceUniform("glUniform1uiv", location);
    }
}
void APIENTRY glUniform2uiv(GLint location, GLsizei count, const GLuint* value) {
    auto* context = requireCurrentContext("glUniform2uiv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kUIntElement, 2, count, value)) {
        markProgramFunction(FunctionId::glUniform2uiv, "uvec2 uniform arrays are live.");
        traceUniform("glUniform2uiv", location);
    }
}
void APIENTRY glUniform3uiv(GLint location, GLsizei count, const GLuint* value) {
    auto* context = requireCurrentContext("glUniform3uiv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kUIntElement, 3, count, value)) {
        markProgramFunction(FunctionId::glUniform3uiv, "uvec3 uniform arrays are live.");
        traceUniform("glUniform3uiv", location);
    }
}
void APIENTRY glUniform4uiv(GLint location, GLsizei count, const GLuint* value) {
    auto* context = requireCurrentContext("glUniform4uiv");
    if (context == nullptr) return;
    if (context->setUniformScalarVector(location, kUIntElement, 4, count, value)) {
        markProgramFunction(FunctionId::glUniform4uiv, "uvec4 uniform arrays are live.");
        traceUniform("glUniform4uiv", location);
    }
}

void APIENTRY glUniformMatrix2fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniformMatrix2fv");
    if (context == nullptr) return;
    if (context->setUniformMatrix(location, 2, 2, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix2fv, "mat2 uniforms are live.");
        traceUniform("glUniformMatrix2fv", location);
    }
}
void APIENTRY glUniformMatrix3fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniformMatrix3fv");
    if (context == nullptr) return;
    if (context->setUniformMatrix(location, 3, 3, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix3fv, "mat3 uniforms are live.");
        traceUniform("glUniformMatrix3fv", location);
    }
}
void APIENTRY glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* context = requireCurrentContext("glUniformMatrix4fv");
    if (context == nullptr) return;
    if (context->setUniformMatrix(location, 4, 4, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix4fv, "mat4 uniforms are live.");
        traceUniform("glUniformMatrix4fv", location);
    }
}

// GL 4.0 double-precision uniform setters. The Metal pipeline receives f32;
// original f64 values are shadowed for lossless glGetUniformdv readback.
void APIENTRY glGetUniformdv(GLuint program, GLint location, GLdouble* params) {
    auto* context = requireCurrentContext("glGetUniformdv");
    if (context == nullptr) return;
    if (context->getUniformdv(program, location, params)) {
        markProgramFunction(FunctionId::glGetUniformdv, "Double uniform readback is live via CPU shadow.");
    }
}

// GL_ARB_gpu_shader_int64: 64-bit integer uniforms, stored as set and read back exactly.
void APIENTRY glUniform1i64ARB(GLint location, GLint64 x) {
    auto* context = requireCurrentContext("glUniform1i64ARB");
    if (context == nullptr) return;
    GLint64 v[1] = {x};
    if (context->setUniformInt64(location, true, 1, 1, v)) {
        markProgramFunction(FunctionId::glUniform1i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform1i64ARB", location);
    }
}
void APIENTRY glUniform1i64vARB(GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glUniform1i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, true, 1, count, value)) {
        markProgramFunction(FunctionId::glUniform1i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform1i64vARB", location);
    }
}
void APIENTRY glUniform2i64ARB(GLint location, GLint64 x, GLint64 y) {
    auto* context = requireCurrentContext("glUniform2i64ARB");
    if (context == nullptr) return;
    GLint64 v[2] = {x, y};
    if (context->setUniformInt64(location, true, 2, 1, v)) {
        markProgramFunction(FunctionId::glUniform2i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform2i64ARB", location);
    }
}
void APIENTRY glUniform2i64vARB(GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glUniform2i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, true, 2, count, value)) {
        markProgramFunction(FunctionId::glUniform2i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform2i64vARB", location);
    }
}
void APIENTRY glUniform3i64ARB(GLint location, GLint64 x, GLint64 y, GLint64 z) {
    auto* context = requireCurrentContext("glUniform3i64ARB");
    if (context == nullptr) return;
    GLint64 v[3] = {x, y, z};
    if (context->setUniformInt64(location, true, 3, 1, v)) {
        markProgramFunction(FunctionId::glUniform3i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform3i64ARB", location);
    }
}
void APIENTRY glUniform3i64vARB(GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glUniform3i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, true, 3, count, value)) {
        markProgramFunction(FunctionId::glUniform3i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform3i64vARB", location);
    }
}
void APIENTRY glUniform4i64ARB(GLint location, GLint64 x, GLint64 y, GLint64 z, GLint64 w) {
    auto* context = requireCurrentContext("glUniform4i64ARB");
    if (context == nullptr) return;
    GLint64 v[4] = {x, y, z, w};
    if (context->setUniformInt64(location, true, 4, 1, v)) {
        markProgramFunction(FunctionId::glUniform4i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform4i64ARB", location);
    }
}
void APIENTRY glUniform4i64vARB(GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glUniform4i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, true, 4, count, value)) {
        markProgramFunction(FunctionId::glUniform4i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform4i64vARB", location);
    }
}
void APIENTRY glUniform1ui64ARB(GLint location, GLuint64 x) {
    auto* context = requireCurrentContext("glUniform1ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[1] = {x};
    if (context->setUniformInt64(location, false, 1, 1, v)) {
        markProgramFunction(FunctionId::glUniform1ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform1ui64ARB", location);
    }
}
void APIENTRY glUniform1ui64vARB(GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glUniform1ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, false, 1, count, value)) {
        markProgramFunction(FunctionId::glUniform1ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform1ui64vARB", location);
    }
}
void APIENTRY glUniform2ui64ARB(GLint location, GLuint64 x, GLuint64 y) {
    auto* context = requireCurrentContext("glUniform2ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[2] = {x, y};
    if (context->setUniformInt64(location, false, 2, 1, v)) {
        markProgramFunction(FunctionId::glUniform2ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform2ui64ARB", location);
    }
}
void APIENTRY glUniform2ui64vARB(GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glUniform2ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, false, 2, count, value)) {
        markProgramFunction(FunctionId::glUniform2ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform2ui64vARB", location);
    }
}
void APIENTRY glUniform3ui64ARB(GLint location, GLuint64 x, GLuint64 y, GLuint64 z) {
    auto* context = requireCurrentContext("glUniform3ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[3] = {x, y, z};
    if (context->setUniformInt64(location, false, 3, 1, v)) {
        markProgramFunction(FunctionId::glUniform3ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform3ui64ARB", location);
    }
}
void APIENTRY glUniform3ui64vARB(GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glUniform3ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, false, 3, count, value)) {
        markProgramFunction(FunctionId::glUniform3ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform3ui64vARB", location);
    }
}
void APIENTRY glUniform4ui64ARB(GLint location, GLuint64 x, GLuint64 y, GLuint64 z, GLuint64 w) {
    auto* context = requireCurrentContext("glUniform4ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[4] = {x, y, z, w};
    if (context->setUniformInt64(location, false, 4, 1, v)) {
        markProgramFunction(FunctionId::glUniform4ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform4ui64ARB", location);
    }
}
void APIENTRY glUniform4ui64vARB(GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glUniform4ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64(location, false, 4, count, value)) {
        markProgramFunction(FunctionId::glUniform4ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glUniform4ui64vARB", location);
    }
}
void APIENTRY glProgramUniform1i64ARB(GLuint program, GLint location, GLint64 x) {
    auto* context = requireCurrentContext("glProgramUniform1i64ARB");
    if (context == nullptr) return;
    GLint64 v[1] = {x};
    if (context->setUniformInt64ForProgram(program, location, true, 1, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform1i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform1i64ARB", location);
    }
}
void APIENTRY glProgramUniform1i64vARB(GLuint program, GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform1i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, true, 1, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform1i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform1i64vARB", location);
    }
}
void APIENTRY glProgramUniform2i64ARB(GLuint program, GLint location, GLint64 x, GLint64 y) {
    auto* context = requireCurrentContext("glProgramUniform2i64ARB");
    if (context == nullptr) return;
    GLint64 v[2] = {x, y};
    if (context->setUniformInt64ForProgram(program, location, true, 2, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform2i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform2i64ARB", location);
    }
}
void APIENTRY glProgramUniform2i64vARB(GLuint program, GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform2i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, true, 2, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform2i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform2i64vARB", location);
    }
}
void APIENTRY glProgramUniform3i64ARB(GLuint program, GLint location, GLint64 x, GLint64 y, GLint64 z) {
    auto* context = requireCurrentContext("glProgramUniform3i64ARB");
    if (context == nullptr) return;
    GLint64 v[3] = {x, y, z};
    if (context->setUniformInt64ForProgram(program, location, true, 3, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform3i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform3i64ARB", location);
    }
}
void APIENTRY glProgramUniform3i64vARB(GLuint program, GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform3i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, true, 3, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform3i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform3i64vARB", location);
    }
}
void APIENTRY glProgramUniform4i64ARB(GLuint program, GLint location, GLint64 x, GLint64 y, GLint64 z, GLint64 w) {
    auto* context = requireCurrentContext("glProgramUniform4i64ARB");
    if (context == nullptr) return;
    GLint64 v[4] = {x, y, z, w};
    if (context->setUniformInt64ForProgram(program, location, true, 4, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform4i64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform4i64ARB", location);
    }
}
void APIENTRY glProgramUniform4i64vARB(GLuint program, GLint location, GLsizei count, const GLint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform4i64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, true, 4, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform4i64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform4i64vARB", location);
    }
}
void APIENTRY glProgramUniform1ui64ARB(GLuint program, GLint location, GLuint64 x) {
    auto* context = requireCurrentContext("glProgramUniform1ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[1] = {x};
    if (context->setUniformInt64ForProgram(program, location, false, 1, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform1ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform1ui64ARB", location);
    }
}
void APIENTRY glProgramUniform1ui64vARB(GLuint program, GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform1ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, false, 1, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform1ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform1ui64vARB", location);
    }
}
void APIENTRY glProgramUniform2ui64ARB(GLuint program, GLint location, GLuint64 x, GLuint64 y) {
    auto* context = requireCurrentContext("glProgramUniform2ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[2] = {x, y};
    if (context->setUniformInt64ForProgram(program, location, false, 2, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform2ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform2ui64ARB", location);
    }
}
void APIENTRY glProgramUniform2ui64vARB(GLuint program, GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform2ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, false, 2, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform2ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform2ui64vARB", location);
    }
}
void APIENTRY glProgramUniform3ui64ARB(GLuint program, GLint location, GLuint64 x, GLuint64 y, GLuint64 z) {
    auto* context = requireCurrentContext("glProgramUniform3ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[3] = {x, y, z};
    if (context->setUniformInt64ForProgram(program, location, false, 3, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform3ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform3ui64ARB", location);
    }
}
void APIENTRY glProgramUniform3ui64vARB(GLuint program, GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform3ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, false, 3, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform3ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform3ui64vARB", location);
    }
}
void APIENTRY glProgramUniform4ui64ARB(GLuint program, GLint location, GLuint64 x, GLuint64 y, GLuint64 z, GLuint64 w) {
    auto* context = requireCurrentContext("glProgramUniform4ui64ARB");
    if (context == nullptr) return;
    GLuint64 v[4] = {x, y, z, w};
    if (context->setUniformInt64ForProgram(program, location, false, 4, 1, v)) {
        markProgramFunction(FunctionId::glProgramUniform4ui64ARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform4ui64ARB", location);
    }
}
void APIENTRY glProgramUniform4ui64vARB(GLuint program, GLint location, GLsizei count, const GLuint64 *value) {
    auto* context = requireCurrentContext("glProgramUniform4ui64vARB");
    if (context == nullptr) return;
    if (context->setUniformInt64ForProgram(program, location, false, 4, count, value)) {
        markProgramFunction(FunctionId::glProgramUniform4ui64vARB, "64-bit integer uniforms are live.");
        traceUniform("glProgramUniform4ui64vARB", location);
    }
}
void APIENTRY glGetUniformi64vARB(GLuint program, GLint location, GLint64 *params) {
    auto* context = requireCurrentContext("glGetUniformi64vARB");
    if (context == nullptr) return;
    if (context->getUniformInt64(program, location, true, params)) {
        markProgramFunction(FunctionId::glGetUniformi64vARB, "64-bit integer uniform readback is live.");
    }
}
void APIENTRY glGetUniformui64vARB(GLuint program, GLint location, GLuint64 *params) {
    auto* context = requireCurrentContext("glGetUniformui64vARB");
    if (context == nullptr) return;
    if (context->getUniformInt64(program, location, false, params)) {
        markProgramFunction(FunctionId::glGetUniformui64vARB, "64-bit integer uniform readback is live.");
    }
}
void APIENTRY glGetnUniformi64vARB(GLuint program, GLint location, GLsizei bufSize, GLint64 *params) {
    auto* context = requireCurrentContext("glGetnUniformi64vARB");
    if (context == nullptr) return;
    if (context->getnUniformInt64(program, location, bufSize, true, params)) {
        markProgramFunction(FunctionId::glGetnUniformi64vARB, "64-bit integer uniform readback is live.");
    }
}
void APIENTRY glGetnUniformui64vARB(GLuint program, GLint location, GLsizei bufSize, GLuint64 *params) {
    auto* context = requireCurrentContext("glGetnUniformui64vARB");
    if (context == nullptr) return;
    if (context->getnUniformInt64(program, location, bufSize, false, params)) {
        markProgramFunction(FunctionId::glGetnUniformui64vARB, "64-bit integer uniform readback is live.");
    }
}

void APIENTRY glUniform1d(GLint location, GLdouble x) {
    auto* context = requireCurrentContext("glUniform1d");
    if (context == nullptr) return;
    GLdouble v[1] = {x};
    if (context->setUniformDouble(location, 1, 1, v)) {
        markProgramFunction(FunctionId::glUniform1d, "Double scalar uniforms narrowed to float.");
        traceUniform("glUniform1d", location);
    }
}
void APIENTRY glUniform2d(GLint location, GLdouble x, GLdouble y) {
    auto* context = requireCurrentContext("glUniform2d");
    if (context == nullptr) return;
    GLdouble v[2] = {x, y};
    if (context->setUniformDouble(location, 2, 1, v)) {
        markProgramFunction(FunctionId::glUniform2d, "Double dvec2 uniforms narrowed to float.");
        traceUniform("glUniform2d", location);
    }
}
void APIENTRY glUniform3d(GLint location, GLdouble x, GLdouble y, GLdouble z) {
    auto* context = requireCurrentContext("glUniform3d");
    if (context == nullptr) return;
    GLdouble v[3] = {x, y, z};
    if (context->setUniformDouble(location, 3, 1, v)) {
        markProgramFunction(FunctionId::glUniform3d, "Double dvec3 uniforms narrowed to float.");
        traceUniform("glUniform3d", location);
    }
}
void APIENTRY glUniform4d(GLint location, GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* context = requireCurrentContext("glUniform4d");
    if (context == nullptr) return;
    GLdouble v[4] = {x, y, z, w};
    if (context->setUniformDouble(location, 4, 1, v)) {
        markProgramFunction(FunctionId::glUniform4d, "Double dvec4 uniforms narrowed to float.");
        traceUniform("glUniform4d", location);
    }
}
void APIENTRY glUniform1dv(GLint location, GLsizei count, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniform1dv");
    if (context == nullptr) return;
    if (context->setUniformDouble(location, 1, count, value)) {
        markProgramFunction(FunctionId::glUniform1dv, "Double scalar uniform arrays narrowed to float.");
        traceUniform("glUniform1dv", location);
    }
}
void APIENTRY glUniform2dv(GLint location, GLsizei count, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniform2dv");
    if (context == nullptr) return;
    if (context->setUniformDouble(location, 2, count, value)) {
        markProgramFunction(FunctionId::glUniform2dv, "Double dvec2 uniform arrays narrowed to float.");
        traceUniform("glUniform2dv", location);
    }
}
void APIENTRY glUniform3dv(GLint location, GLsizei count, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniform3dv");
    if (context == nullptr) return;
    if (context->setUniformDouble(location, 3, count, value)) {
        markProgramFunction(FunctionId::glUniform3dv, "Double dvec3 uniform arrays narrowed to float.");
        traceUniform("glUniform3dv", location);
    }
}
void APIENTRY glUniform4dv(GLint location, GLsizei count, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniform4dv");
    if (context == nullptr) return;
    if (context->setUniformDouble(location, 4, count, value)) {
        markProgramFunction(FunctionId::glUniform4dv, "Double dvec4 uniform arrays narrowed to float.");
        traceUniform("glUniform4dv", location);
    }
}
void APIENTRY glUniformMatrix2dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix2dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 2, 2, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix2dv, "Double dmat2 uniforms narrowed to float.");
        traceUniform("glUniformMatrix2dv", location);
    }
}
void APIENTRY glUniformMatrix3dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix3dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 3, 3, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix3dv, "Double dmat3 uniforms narrowed to float.");
        traceUniform("glUniformMatrix3dv", location);
    }
}
void APIENTRY glUniformMatrix4dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix4dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 4, 4, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix4dv, "Double dmat4 uniforms narrowed to float.");
        traceUniform("glUniformMatrix4dv", location);
    }
}
void APIENTRY glUniformMatrix2x3dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix2x3dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 2, 3, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix2x3dv, "Double dmat2x3 uniforms narrowed to float.");
        traceUniform("glUniformMatrix2x3dv", location);
    }
}
void APIENTRY glUniformMatrix2x4dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix2x4dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 2, 4, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix2x4dv, "Double dmat2x4 uniforms narrowed to float.");
        traceUniform("glUniformMatrix2x4dv", location);
    }
}
void APIENTRY glUniformMatrix3x2dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix3x2dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 3, 2, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix3x2dv, "Double dmat3x2 uniforms narrowed to float.");
        traceUniform("glUniformMatrix3x2dv", location);
    }
}
void APIENTRY glUniformMatrix3x4dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix3x4dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 3, 4, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix3x4dv, "Double dmat3x4 uniforms narrowed to float.");
        traceUniform("glUniformMatrix3x4dv", location);
    }
}
void APIENTRY glUniformMatrix4x2dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix4x2dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 4, 2, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix4x2dv, "Double dmat4x2 uniforms narrowed to float.");
        traceUniform("glUniformMatrix4x2dv", location);
    }
}
void APIENTRY glUniformMatrix4x3dv(GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* context = requireCurrentContext("glUniformMatrix4x3dv");
    if (context == nullptr) return;
    if (context->setUniformDoubleMatrix(location, 4, 3, count, transpose, value)) {
        markProgramFunction(FunctionId::glUniformMatrix4x3dv, "Double dmat4x3 uniforms narrowed to float.");
        traceUniform("glUniformMatrix4x3dv", location);
    }
}

namespace {

bool isValidDrawMode(GLenum mode) {
    switch (mode) {
        case GL_POINTS:
        case GL_LINES:
        case GL_LINE_LOOP:
        case GL_LINE_STRIP:
        case GL_TRIANGLES:
        case GL_TRIANGLE_STRIP:
        case GL_TRIANGLE_FAN:
        case GL_LINES_ADJACENCY:
        case GL_LINE_STRIP_ADJACENCY:
        case GL_TRIANGLES_ADJACENCY:
        case GL_TRIANGLE_STRIP_ADJACENCY:
        case GL_PATCHES:
            return true;
        case GL_QUADS:
        case GL_QUAD_STRIP:
        case GL_POLYGON:
            return appglCompatProfileEnabled();
        default:
            return false;
    }
}

bool isValidDrawElementsType(GLenum type) {
    return type == GL_UNSIGNED_BYTE || type == GL_UNSIGNED_SHORT || type == GL_UNSIGNED_INT;
}

// GL 4.6 §13.3: During transform feedback the draw mode must match the
// primitive type specified in BeginTransformFeedback.
// GL_PATCHES is always compatible because tessellation determines the output type.
bool isDrawModeCompatibleWithXfb(GLenum drawMode, GLenum xfbMode) {
    if (drawMode == GL_PATCHES) return true;
    switch (xfbMode) {
        case GL_POINTS:
            return drawMode == GL_POINTS;
        case GL_LINES:
            return drawMode == GL_LINES || drawMode == GL_LINE_STRIP ||
                   drawMode == GL_LINE_LOOP || drawMode == GL_LINES_ADJACENCY ||
                   drawMode == GL_LINE_STRIP_ADJACENCY;
        case GL_TRIANGLES:
            return drawMode == GL_TRIANGLES || drawMode == GL_TRIANGLE_STRIP ||
                   drawMode == GL_TRIANGLE_FAN || drawMode == GL_TRIANGLES_ADJACENCY ||
                   drawMode == GL_TRIANGLE_STRIP_ADJACENCY ||
                   (appglCompatProfileEnabled() &&
                    (drawMode == GL_QUADS || drawMode == GL_QUAD_STRIP ||
                     drawMode == GL_POLYGON));
        default:
            return true;
    }
}

// GL 4.6 §13.3: When a GS is active, the XFB primitive mode must match
// the GS's output primitive type, not the draw mode. Returns true when
// the XFB mode is compatible with the GS output, false otherwise.
// GS output topologies are GL_POINTS / GL_LINE_STRIP / GL_TRIANGLE_STRIP;
// the XFB enum for line/triangle strips is GL_LINES / GL_TRIANGLES.
bool isXfbModeCompatibleWithGsOutput(GLenum xfbMode, GLenum gsOutputTopology) {
    switch (gsOutputTopology) {
        case GL_POINTS:         return xfbMode == GL_POINTS;
        case GL_LINE_STRIP:     return xfbMode == GL_LINES;
        case GL_TRIANGLE_STRIP: return xfbMode == GL_TRIANGLES;
        default:                return true;
    }
}

}  // namespace

void APIENTRY glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    auto* context = requireCurrentContext("glDrawArrays");
    if (context == nullptr) {
        return;
    }
    if (!isValidDrawMode(mode)) {
        recordValidationError(context, "glDrawArrays", GL_INVALID_ENUM, "mode is not a recognized primitive type");
        return;
    }
    if (first < 0 || count < 0) {
        recordValidationError(context, "glDrawArrays", GL_INVALID_VALUE, "first and count must be non-negative");
        return;
    }
    // GL 4.6 §13.3: draw mode must match XFB primitive mode when
    // active and not paused — EXCEPT when a geometry shader is in
    // the pipeline, in which case the XFB mode is matched against
    // the GS's OUTPUT primitive type (the draw mode is whatever
    // feeds the GS's input, which can differ). CTS primitive_counter
    // tests rely on this exception (points_to_line_strip draws with
    // GL_POINTS and captures with GL_LINES).
    if (context->isTransformFeedbackActive() && !context->isTransformFeedbackPaused()) {
        const GLuint progName = context->state().currentProgram();
        const GLProgramObject* prog = (progName != 0)
            ? context->objects().programs().get(progName) : nullptr;
        const bool compatible = (prog && prog->gsPresent)
            ? isXfbModeCompatibleWithGsOutput(
                  context->transformFeedbackPrimitiveMode(), prog->gsOutputTopology)
            : isDrawModeCompatibleWithXfb(
                  mode, context->transformFeedbackPrimitiveMode());
        if (!compatible) {
            recordValidationError(context, "glDrawArrays", GL_INVALID_OPERATION,
                                  "draw mode incompatible with transform feedback primitive mode");
            return;
        }
    }
    context->drawArrays(mode, first, count);
    markDrawFunction(
        FunctionId::glDrawArrays,
        "Metal-backed solid-color draw path encodes glDrawArrays triangles."
    );
    Runtime::shared().recordBootstrapTrace(
        "glDrawArrays(mode=" + std::to_string(mode) + ", first=" + std::to_string(first)
        + ", count=" + std::to_string(count) + ")"
    );
}

void APIENTRY glDrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) {
    auto* context = requireCurrentContext("glDrawElements");
    if (context == nullptr) {
        return;
    }
    if (!isValidDrawMode(mode)) {
        recordValidationError(context, "glDrawElements", GL_INVALID_ENUM, "mode is not a recognized primitive type");
        return;
    }
    if (!isValidDrawElementsType(type)) {
        recordValidationError(context, "glDrawElements", GL_INVALID_ENUM, "type must be UNSIGNED_BYTE/SHORT/INT");
        return;
    }
    if (count < 0) {
        recordValidationError(context, "glDrawElements", GL_INVALID_VALUE, "count must be non-negative");
        return;
    }
    context->drawElements(mode, count, type, indices);
    markDrawFunction(
        FunctionId::glDrawElements,
        "Metal-backed solid-color draw path encodes glDrawElements triangles."
    );
    Runtime::shared().recordBootstrapTrace(
        "glDrawElements(mode=" + std::to_string(mode) + ", count=" + std::to_string(count)
        + ", type=" + std::to_string(type) + ")"
    );
}

// --- GL 4.0: Tessellation patch parameters (Group 7) ---

void APIENTRY glPatchParameteri(GLenum pname, GLint value) {
    auto* context = requireCurrentContext("glPatchParameteri");
    if (context == nullptr) return;
    if (pname != GL_PATCH_VERTICES) {
        recordValidationError(context, "glPatchParameteri", GL_INVALID_ENUM, "pname must be GL_PATCH_VERTICES");
        return;
    }
    if (value <= 0) {
        recordValidationError(context, "glPatchParameteri", GL_INVALID_VALUE, "value must be positive");
        return;
    }
    // GL 4.6 §10.1.15: INVALID_VALUE when value exceeds MAX_PATCH_VERTICES.
    // The lower bound alone let 33 through silently; the link-time layout
    // check (GLContextShaderLink) already enforces the same limit with the
    // same hardcoded constant, matching GLCapabilities.
    const GLint maxPatchVertices = 32;  // matches GLCapabilities
    if (value > maxPatchVertices) {
        recordValidationError(context, "glPatchParameteri", GL_INVALID_VALUE,
                              "value exceeds GL_MAX_PATCH_VERTICES");
        return;
    }
    context->setPatchParameteri(pname, value);
    markStateFunction(FunctionId::glPatchParameteri, "Tessellation patch vertex count tracked.");
    Runtime::shared().recordBootstrapTrace("glPatchParameteri(pname=" + std::to_string(pname) + ", value=" + std::to_string(value) + ")");
}

void APIENTRY glPatchParameterfv(GLenum pname, const GLfloat* values) {
    auto* context = requireCurrentContext("glPatchParameterfv");
    if (context == nullptr) return;
    if (pname != GL_PATCH_DEFAULT_OUTER_LEVEL && pname != GL_PATCH_DEFAULT_INNER_LEVEL) {
        recordValidationError(context, "glPatchParameterfv", GL_INVALID_ENUM, "pname must be GL_PATCH_DEFAULT_OUTER_LEVEL or GL_PATCH_DEFAULT_INNER_LEVEL");
        return;
    }
    if (values == nullptr) {
        recordValidationError(context, "glPatchParameterfv", GL_INVALID_VALUE, "values must not be null");
        return;
    }
    context->setPatchParameterfv(pname, values);
    markStateFunction(FunctionId::glPatchParameterfv, "Tessellation default level state tracked.");
    Runtime::shared().recordBootstrapTrace("glPatchParameterfv(pname=" + std::to_string(pname) + ")");
}

// --- GL 4.0: Indexed queries (Group 5) — stub-with-state ---

// GL 4.6 §4.2 — max allowed index depends on the query target.
// Per-stream queries support up to MAX_VERTEX_STREAMS (= 4) for
// PRIMITIVES_GENERATED and TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN;
// all other targets are singletons (index must be 0).
static bool queryTargetMaxIndex(GLenum target, GLuint& outMax) {
    switch (target) {
        case GL_PRIMITIVES_GENERATED:
        case GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN:
        case GL_TRANSFORM_FEEDBACK_STREAM_OVERFLOW:
            outMax = 4;  // MAX_VERTEX_STREAMS
            return true;
        case GL_SAMPLES_PASSED:
        case GL_ANY_SAMPLES_PASSED:
        case GL_ANY_SAMPLES_PASSED_CONSERVATIVE:
        case GL_TIME_ELAPSED:
        case GL_TIMESTAMP:
        case GL_TRANSFORM_FEEDBACK_OVERFLOW:
        // EXT_mesh_shader 4.2.1 with GL 4.6 section 4.2.2: index zero only.
        case GL_TASK_SHADER_INVOCATIONS_EXT:
        case GL_MESH_SHADER_INVOCATIONS_EXT:
        case GL_MESH_PRIMITIVES_GENERATED_EXT:
            outMax = 1;
            return true;
    }
    return false;
}

void APIENTRY glBeginQueryIndexed(GLenum target, GLuint index, GLuint id) {
    auto* context = requireCurrentContext("glBeginQueryIndexed");
    if (context == nullptr) return;
    // Placed in a display list under construction (the compatibility
    // profile's section 21.4.1 does not name it among the commands a list
    // executes at once). The replay runs this entry point again.
    if (context->recordDisplayListCallback([target, index, id](GLContext&) {
            glBeginQueryIndexed(target, index, id);
        })) {
        return;
    }
    // EXT_mesh_shader 4.2.1: the three mesh query targets exist only while the
    // task and mesh stages are available (GL 4.6 section 4.2.2: INVALID_ENUM
    // for a target that is not a query object target).
    if ((target == GL_TASK_SHADER_INVOCATIONS_EXT ||
         target == GL_MESH_SHADER_INVOCATIONS_EXT ||
         target == GL_MESH_PRIMITIVES_GENERATED_EXT) &&
        !context->capabilities().meshShaderStagesAvailable()) {
        recordValidationError(context, "glBeginQueryIndexed", GL_INVALID_ENUM,
                              "target is not a supported query target");
        return;
    }
    GLuint maxIdx = 1;
    if (queryTargetMaxIndex(target, maxIdx) && index >= maxIdx) {
        recordValidationError(context, "glBeginQueryIndexed", GL_INVALID_VALUE,
                              "index out of range for query target");
        return;
    }
    auto* query = context->objects().queries().get(id);
    if (query == nullptr && id != 0 && appglCompatProfileEnabled()) {
        // Compatibility profile: an unused or deleted name creates the object
        // (see glBeginQuery).
        query = context->objects().queries().insertAt(id);
        context->objects().queries().bumpNextIdBeyond(id);
    }
    if (query == nullptr) {
        recordValidationError(context, "glBeginQueryIndexed", GL_INVALID_OPERATION,
                              "query id is not a valid query object");
        return;
    }
    // GL 4.6 §4.2.1: INVALID_OPERATION if the query object is
    // already active anywhere.
    if (query->active) {
        recordValidationError(context, "glBeginQueryIndexed", GL_INVALID_OPERATION,
                              "this query object is already active");
        return;
    }
    // GL 4.6 §4.2.1: INVALID_OPERATION if the query was previously
    // used with a different target.
    if (query->boundTarget != 0 && query->boundTarget != target) {
        recordValidationError(context, "glBeginQueryIndexed", GL_INVALID_OPERATION,
                              "query object was previously used with a different target");
        return;
    }
    // GL 4.6 §4.2.1: INVALID_OPERATION if another query is active
    // on (target, index).
    bool collision = false;
    context->objects().queries().forEach(
        [target, index, id, &collision](GLuint otherId, GLQueryObject& q) {
            if (q.active && q.index == index && otherId != id &&
                (q.target == target ||
                 ((q.target == GL_SAMPLES_PASSED || q.target == GL_ANY_SAMPLES_PASSED ||
                   q.target == GL_ANY_SAMPLES_PASSED_CONSERVATIVE) &&
                  (target == GL_SAMPLES_PASSED || target == GL_ANY_SAMPLES_PASSED ||
                   target == GL_ANY_SAMPLES_PASSED_CONSERVATIVE)))) {
                collision = true;
            }
        });
    if (collision) {
        recordValidationError(context, "glBeginQueryIndexed", GL_INVALID_OPERATION,
                              "another query of this target/index is already active");
        return;
    }
    context->discardOcclusionQuery(*query);
    query->instantiated = true;
    query->boundTarget = target;
    query->target = target;
    query->index = index;
    query->active = true;
    query->result = 0;
    query->samplesPassedResolved = false;
    query->sawDrawInScope = false;
    // GL 4.6 section 4.3 (see glBeginQuery).
    if (target == GL_TIME_ELAPSED) {
        context->markTimerQueryBegin(*query);
    }
    context->noteMeshDrawCountsBegan(*query);
    context->noteQueryBegan(target);
    markStateFunction(FunctionId::glBeginQueryIndexed, "Indexed query begin tracks per-(target,index).");
    Runtime::shared().recordBootstrapTrace("glBeginQueryIndexed(target=" + std::to_string(target) + ", index=" + std::to_string(index) + ", id=" + std::to_string(id) + ")");
}

void APIENTRY glEndQueryIndexed(GLenum target, GLuint index) {
    auto* context = requireCurrentContext("glEndQueryIndexed");
    if (context == nullptr) return;
    // Placed in a display list under construction, as BeginQueryIndexed is.
    if (context->recordDisplayListCallback([target, index](GLContext&) {
            glEndQueryIndexed(target, index);
        })) {
        return;
    }
    GLuint maxIdx = 1;
    if (queryTargetMaxIndex(target, maxIdx) && index >= maxIdx) {
        recordValidationError(context, "glEndQueryIndexed", GL_INVALID_VALUE,
                              "index out of range for query target");
        return;
    }
    // GL 4.6 §4.2.1: INVALID_OPERATION if no query active on
    // (target, index).
    bool anyActive = false;
    context->objects().queries().forEach(
        [target, index, &anyActive](GLuint /*id*/, GLQueryObject& q) {
            if (q.active && q.target == target && q.index == index) anyActive = true;
        });
    if (!anyActive) {
        recordValidationError(context, "glEndQueryIndexed", GL_INVALID_OPERATION,
                              "no active query on this target/index");
        return;
    }
    context->objects().queries().forEach(
        [target, index, context](GLuint /*id*/, GLQueryObject& q) {
            if (q.active && q.target == target && q.index == index) {
                q.active = false;
                context->noteQueryEnded(q.target);
                context->noteOcclusionQueryEnded(q);
                context->noteMeshDrawCountsEnded(q);
                switch (q.target) {
                    case GL_PRIMITIVES_GENERATED:
                    case GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN:
                    case GL_TRANSFORM_FEEDBACK_OVERFLOW:
                    case GL_TRANSFORM_FEEDBACK_STREAM_OVERFLOW:
                    // EXT_mesh_shader: counted by the mesh-tasks draws.
                    case GL_TASK_SHADER_INVOCATIONS_EXT:
                    case GL_MESH_SHADER_INVOCATIONS_EXT:
                    case GL_MESH_PRIMITIVES_GENERATED_EXT:
                        break;
                    case GL_SAMPLES_PASSED:
                    case GL_ANY_SAMPLES_PASSED:
                    case GL_ANY_SAMPLES_PASSED_CONSERVATIVE:
                        if (!q.samplesPassedResolved && q.sawDrawInScope) {
                            q.result = 1;
                        }
                        break;
                    case GL_TIME_ELAPSED:
                        // GL 4.6 section 4.3 (see glEndQuery).
                        context->markTimerQueryEnd(q);
                        break;
                    // GL 4.6 section 4.2.2: EndQuery(target) is
                    // EndQueryIndexed(target, 0); the pipeline statistics keep
                    // the count their draws accumulated, as in glEndQuery.
                    case GL_VERTICES_SUBMITTED:
                    case GL_PRIMITIVES_SUBMITTED:
                    case GL_VERTEX_SHADER_INVOCATIONS:
                    case GL_TESS_CONTROL_SHADER_PATCHES:
                    case GL_TESS_EVALUATION_SHADER_INVOCATIONS:
                    case GL_GEOMETRY_SHADER_INVOCATIONS:
                    case GL_GEOMETRY_SHADER_PRIMITIVES_EMITTED:
                    case GL_FRAGMENT_SHADER_INVOCATIONS:
                    case GL_COMPUTE_SHADER_INVOCATIONS:
                    case GL_CLIPPING_INPUT_PRIMITIVES:
                    case GL_CLIPPING_OUTPUT_PRIMITIVES:
                        break;
                    default:
                        q.result = 1;
                        break;
                }
            }
        });
    markStateFunction(FunctionId::glEndQueryIndexed, "Indexed query end finalizes per-(target,index).");
}

void APIENTRY glGetQueryIndexediv(GLenum target, GLuint index, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetQueryIndexediv");
    if (context == nullptr) return;
    GLuint maxIdx = 1;
    if (queryTargetMaxIndex(target, maxIdx) && index >= maxIdx) {
        recordValidationError(context, "glGetQueryIndexediv", GL_INVALID_VALUE,
                              "index out of range for query target");
        return;
    }
    if (params == nullptr) return;
    if (pname == GL_CURRENT_QUERY) {
        // Look up the active query for (target, index). Multiple
        // queries on the same target but different index each
        // have their own active slot.
        GLint activeId = 0;
        context->objects().queries().forEach(
            [target, index, &activeId](GLuint id, GLQueryObject& q) {
                if (q.active && q.target == target && q.index == index && activeId == 0) {
                    activeId = static_cast<GLint>(id);
                }
            });
        *params = activeId;
    } else if (pname == GL_QUERY_COUNTER_BITS) {
        *params = 64;
    } else {
        *params = 0;
    }
    markStateFunction(FunctionId::glGetQueryIndexediv, "Indexed query get returns per-(target,index) state.");
}

// --- GL 4.1: Viewport/Scissor/Depth arrays (Group 8) ---

void APIENTRY glViewportArrayv(GLuint first, GLsizei count, const GLfloat* v) {
    auto* context = requireCurrentContext("glViewportArrayv");
    if (context == nullptr) return;
    if (count < 0) {
        if (context->recordDisplayListCallback([](GLContext& replayContext) {
                recordValidationError(&replayContext, "glViewportArrayv",
                                      GL_INVALID_VALUE,
                                      "count must be non-negative");
            })) {
            return;
        }
        recordValidationError(context, "glViewportArrayv", GL_INVALID_VALUE, "count must be non-negative");
        return;
    }
    context->setViewportArray(first, count, v);
    markStateFunction(FunctionId::glViewportArrayv, "Per-viewport-index array state tracked.");
    Runtime::shared().recordBootstrapTrace("glViewportArrayv(first=" + std::to_string(first) + ", count=" + std::to_string(count) + ")");
}

void APIENTRY glViewportIndexedf(GLuint index, GLfloat x, GLfloat y, GLfloat w, GLfloat h) {
    auto* context = requireCurrentContext("glViewportIndexedf");
    if (context == nullptr) return;
    context->setViewportIndexed(index, x, y, w, h);
    markStateFunction(FunctionId::glViewportIndexedf, "Per-viewport-index state tracked.");
    Runtime::shared().recordBootstrapTrace("glViewportIndexedf(index=" + std::to_string(index) + ")");
}

void APIENTRY glViewportIndexedfv(GLuint index, const GLfloat* v) {
    auto* context = requireCurrentContext("glViewportIndexedfv");
    if (context == nullptr) return;
    if (v == nullptr) {
        recordValidationError(context, "glViewportIndexedfv", GL_INVALID_VALUE, "v must not be null");
        return;
    }
    context->setViewportIndexed(index, v[0], v[1], v[2], v[3]);
    markStateFunction(FunctionId::glViewportIndexedfv, "Per-viewport-index state tracked.");
    Runtime::shared().recordBootstrapTrace("glViewportIndexedfv(index=" + std::to_string(index) + ")");
}

void APIENTRY glScissorArrayv(GLuint first, GLsizei count, const GLint* v) {
    auto* context = requireCurrentContext("glScissorArrayv");
    if (context == nullptr) return;
    if (count < 0) {
        if (context->recordDisplayListCallback([](GLContext& replayContext) {
                recordValidationError(&replayContext, "glScissorArrayv",
                                      GL_INVALID_VALUE,
                                      "count must be non-negative");
            })) {
            return;
        }
        recordValidationError(context, "glScissorArrayv", GL_INVALID_VALUE, "count must be non-negative");
        return;
    }
    context->setScissorArray(first, count, v);
    markStateFunction(FunctionId::glScissorArrayv, "Per-scissor-index array state tracked.");
    Runtime::shared().recordBootstrapTrace("glScissorArrayv(first=" + std::to_string(first) + ", count=" + std::to_string(count) + ")");
}

void APIENTRY glScissorIndexed(GLuint index, GLint left, GLint bottom, GLsizei width, GLsizei height) {
    auto* context = requireCurrentContext("glScissorIndexed");
    if (context == nullptr) return;
    if (width < 0 || height < 0) {
        if (context->recordDisplayListCallback([](GLContext& replayContext) {
                recordValidationError(&replayContext, "glScissorIndexed",
                                      GL_INVALID_VALUE,
                                      "width and height must be non-negative");
            })) {
            return;
        }
        recordValidationError(context, "glScissorIndexed", GL_INVALID_VALUE, "width and height must be non-negative");
        return;
    }
    context->setScissorIndexed(index, left, bottom, width, height);
    markStateFunction(FunctionId::glScissorIndexed, "Per-scissor-index state tracked.");
    Runtime::shared().recordBootstrapTrace("glScissorIndexed(index=" + std::to_string(index) + ")");
}

void APIENTRY glScissorIndexedv(GLuint index, const GLint* v) {
    auto* context = requireCurrentContext("glScissorIndexedv");
    if (context == nullptr) return;
    if (v == nullptr) {
        recordValidationError(context, "glScissorIndexedv", GL_INVALID_VALUE, "v must not be null");
        return;
    }
    context->setScissorIndexed(index, v[0], v[1], static_cast<GLsizei>(v[2]), static_cast<GLsizei>(v[3]));
    markStateFunction(FunctionId::glScissorIndexedv, "Per-scissor-index state tracked.");
    Runtime::shared().recordBootstrapTrace("glScissorIndexedv(index=" + std::to_string(index) + ")");
}

void APIENTRY glDepthRangeArrayv(GLuint first, GLsizei count, const GLdouble* v) {
    auto* context = requireCurrentContext("glDepthRangeArrayv");
    if (context == nullptr) return;
    if (count < 0) {
        if (context->recordDisplayListCallback([](GLContext& replayContext) {
                recordValidationError(&replayContext, "glDepthRangeArrayv",
                                      GL_INVALID_VALUE,
                                      "count must be non-negative");
            })) {
            return;
        }
        recordValidationError(context, "glDepthRangeArrayv", GL_INVALID_VALUE, "count must be non-negative");
        return;
    }
    context->setDepthRangeArray(first, count, v);
    markStateFunction(FunctionId::glDepthRangeArrayv, "Per-depth-range-index array state tracked.");
    Runtime::shared().recordBootstrapTrace("glDepthRangeArrayv(first=" + std::to_string(first) + ", count=" + std::to_string(count) + ")");
}

void APIENTRY glDepthRangeIndexed(GLuint index, GLdouble n, GLdouble f) {
    auto* context = requireCurrentContext("glDepthRangeIndexed");
    if (context == nullptr) return;
    context->setDepthRangeIndexed(index, n, f);
    markStateFunction(FunctionId::glDepthRangeIndexed, "Per-depth-range-index state tracked.");
    Runtime::shared().recordBootstrapTrace("glDepthRangeIndexed(index=" + std::to_string(index) + ")");
}

void APIENTRY glGetFloati_v(GLenum target, GLuint index, GLfloat* data) {
    auto* context = requireCurrentContext("glGetFloati_v");
    if (context == nullptr) return;
    if (data == nullptr) {
        recordValidationError(context, "glGetFloati_v", GL_INVALID_VALUE, "data must not be null");
        return;
    }
    if (!context->queryFloatIndexed(target, index, data)) {
        recordValidationError(context, "glGetFloati_v", GL_INVALID_ENUM, "target is not a recognized indexed state");
        return;
    }
    markStateFunction(FunctionId::glGetFloati_v, "Indexed float state query returns tracked values.");
    Runtime::shared().recordBootstrapTrace("glGetFloati_v(target=" + std::to_string(target) + ", index=" + std::to_string(index) + ")");
}

void APIENTRY glGetDoublei_v(GLenum target, GLuint index, GLdouble* data) {
    auto* context = requireCurrentContext("glGetDoublei_v");
    if (context == nullptr) return;
    if (data == nullptr) {
        recordValidationError(context, "glGetDoublei_v", GL_INVALID_VALUE, "data must not be null");
        return;
    }
    if (!context->queryDoubleIndexed(target, index, data)) {
        recordValidationError(context, "glGetDoublei_v", GL_INVALID_ENUM, "target is not a recognized indexed state");
        return;
    }
    markStateFunction(FunctionId::glGetDoublei_v, "Indexed double state query returns tracked values.");
    Runtime::shared().recordBootstrapTrace("glGetDoublei_v(target=" + std::to_string(target) + ", index=" + std::to_string(index) + ")");
}

void APIENTRY glClearDepthf(GLfloat d) {
    auto* context = requireCurrentContext("glClearDepthf");
    if (context == nullptr) return;
    context->setClearDepth(static_cast<GLdouble>(d));
    markStateFunction(FunctionId::glClearDepthf, "Float-precision depth clear state tracked.");
    Runtime::shared().recordBootstrapTrace("glClearDepthf(" + formatFloat(d) + ")");
}

// --- GL 4.1: Program uniforms (Group 10) — explicit program handle variants ---
// Macros for the 50 arity clones. Each delegates to the appropriate ForProgram method.

#define IMPL_PROGRAM_UNIFORM_SCALAR(N, TYPE, ELEM, FTYPE)                                     \
void APIENTRY glProgramUniform##N##FTYPE(GLuint program, GLint location, ARGLIST_##N##_##TYPE) { \
    auto* context = requireCurrentContext("glProgramUniform" #N #FTYPE);                       \
    if (context == nullptr) return;                                                             \
    TYPE v[] = { VALLIST_##N };                                                                 \
    if (context->setUniformScalarVectorForProgram(program, location, ELEM, N, 1, v)) {         \
        markProgramFunction(FunctionId::glProgramUniform##N##FTYPE,                            \
            "ProgramUniform" #N #FTYPE " (explicit program).");                                \
        traceUniform("glProgramUniform" #N #FTYPE, location);                                  \
    }                                                                                           \
}

// Expand argument lists via helper macros is too complex for the preprocessor.
// Instead, write all 50 functions directly for clarity and auditability.

void APIENTRY glProgramUniform1i(GLuint program, GLint location, GLint v0) {
    auto* ctx = requireCurrentContext("glProgramUniform1i"); if (!ctx) return;
    GLint v[] = {v0};
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 1, 1, v)) { markProgramFunction(FunctionId::glProgramUniform1i, "ProgramUniform1i."); traceUniform("glProgramUniform1i", location); }
}
void APIENTRY glProgramUniform1iv(GLuint program, GLint location, GLsizei count, const GLint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform1iv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 1, count, value)) { markProgramFunction(FunctionId::glProgramUniform1iv, "ProgramUniform1iv."); traceUniform("glProgramUniform1iv", location); }
}
void APIENTRY glProgramUniform1f(GLuint program, GLint location, GLfloat v0) {
    auto* ctx = requireCurrentContext("glProgramUniform1f"); if (!ctx) return;
    GLfloat v[] = {v0};
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 1, 1, v)) { markProgramFunction(FunctionId::glProgramUniform1f, "ProgramUniform1f."); traceUniform("glProgramUniform1f", location); }
}
void APIENTRY glProgramUniform1fv(GLuint program, GLint location, GLsizei count, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniform1fv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 1, count, value)) { markProgramFunction(FunctionId::glProgramUniform1fv, "ProgramUniform1fv."); traceUniform("glProgramUniform1fv", location); }
}
void APIENTRY glProgramUniform1d(GLuint program, GLint location, GLdouble x) {
    auto* ctx = requireCurrentContext("glProgramUniform1d"); if (!ctx) return;
    GLdouble v[] = {x};
    if (ctx->setUniformDoubleForProgram(program, location, 1, 1, v)) { markProgramFunction(FunctionId::glProgramUniform1d, "ProgramUniform1d."); traceUniform("glProgramUniform1d", location); }
}
void APIENTRY glProgramUniform1dv(GLuint program, GLint location, GLsizei count, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniform1dv"); if (!ctx) return;
    if (ctx->setUniformDoubleForProgram(program, location, 1, count, value)) { markProgramFunction(FunctionId::glProgramUniform1dv, "ProgramUniform1dv."); traceUniform("glProgramUniform1dv", location); }
}
void APIENTRY glProgramUniform1ui(GLuint program, GLint location, GLuint v0) {
    auto* ctx = requireCurrentContext("glProgramUniform1ui"); if (!ctx) return;
    GLuint v[] = {v0};
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 1, 1, v)) { markProgramFunction(FunctionId::glProgramUniform1ui, "ProgramUniform1ui."); traceUniform("glProgramUniform1ui", location); }
}
void APIENTRY glProgramUniform1uiv(GLuint program, GLint location, GLsizei count, const GLuint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform1uiv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 1, count, value)) { markProgramFunction(FunctionId::glProgramUniform1uiv, "ProgramUniform1uiv."); traceUniform("glProgramUniform1uiv", location); }
}
void APIENTRY glProgramUniform2i(GLuint program, GLint location, GLint v0, GLint v1) {
    auto* ctx = requireCurrentContext("glProgramUniform2i"); if (!ctx) return;
    GLint v[] = {v0, v1};
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 2, 1, v)) { markProgramFunction(FunctionId::glProgramUniform2i, "ProgramUniform2i."); traceUniform("glProgramUniform2i", location); }
}
void APIENTRY glProgramUniform2iv(GLuint program, GLint location, GLsizei count, const GLint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform2iv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 2, count, value)) { markProgramFunction(FunctionId::glProgramUniform2iv, "ProgramUniform2iv."); traceUniform("glProgramUniform2iv", location); }
}
void APIENTRY glProgramUniform2f(GLuint program, GLint location, GLfloat v0, GLfloat v1) {
    auto* ctx = requireCurrentContext("glProgramUniform2f"); if (!ctx) return;
    GLfloat v[] = {v0, v1};
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 2, 1, v)) { markProgramFunction(FunctionId::glProgramUniform2f, "ProgramUniform2f."); traceUniform("glProgramUniform2f", location); }
}
void APIENTRY glProgramUniform2fv(GLuint program, GLint location, GLsizei count, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniform2fv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 2, count, value)) { markProgramFunction(FunctionId::glProgramUniform2fv, "ProgramUniform2fv."); traceUniform("glProgramUniform2fv", location); }
}
void APIENTRY glProgramUniform2d(GLuint program, GLint location, GLdouble x, GLdouble y) {
    auto* ctx = requireCurrentContext("glProgramUniform2d"); if (!ctx) return;
    GLdouble v[] = {x, y};
    if (ctx->setUniformDoubleForProgram(program, location, 2, 1, v)) { markProgramFunction(FunctionId::glProgramUniform2d, "ProgramUniform2d."); traceUniform("glProgramUniform2d", location); }
}
void APIENTRY glProgramUniform2dv(GLuint program, GLint location, GLsizei count, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniform2dv"); if (!ctx) return;
    if (ctx->setUniformDoubleForProgram(program, location, 2, count, value)) { markProgramFunction(FunctionId::glProgramUniform2dv, "ProgramUniform2dv."); traceUniform("glProgramUniform2dv", location); }
}
void APIENTRY glProgramUniform2ui(GLuint program, GLint location, GLuint v0, GLuint v1) {
    auto* ctx = requireCurrentContext("glProgramUniform2ui"); if (!ctx) return;
    GLuint v[] = {v0, v1};
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 2, 1, v)) { markProgramFunction(FunctionId::glProgramUniform2ui, "ProgramUniform2ui."); traceUniform("glProgramUniform2ui", location); }
}
void APIENTRY glProgramUniform2uiv(GLuint program, GLint location, GLsizei count, const GLuint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform2uiv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 2, count, value)) { markProgramFunction(FunctionId::glProgramUniform2uiv, "ProgramUniform2uiv."); traceUniform("glProgramUniform2uiv", location); }
}
void APIENTRY glProgramUniform3i(GLuint program, GLint location, GLint v0, GLint v1, GLint v2) {
    auto* ctx = requireCurrentContext("glProgramUniform3i"); if (!ctx) return;
    GLint v[] = {v0, v1, v2};
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 3, 1, v)) { markProgramFunction(FunctionId::glProgramUniform3i, "ProgramUniform3i."); traceUniform("glProgramUniform3i", location); }
}
void APIENTRY glProgramUniform3iv(GLuint program, GLint location, GLsizei count, const GLint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform3iv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 3, count, value)) { markProgramFunction(FunctionId::glProgramUniform3iv, "ProgramUniform3iv."); traceUniform("glProgramUniform3iv", location); }
}
void APIENTRY glProgramUniform3f(GLuint program, GLint location, GLfloat v0, GLfloat v1, GLfloat v2) {
    auto* ctx = requireCurrentContext("glProgramUniform3f"); if (!ctx) return;
    GLfloat v[] = {v0, v1, v2};
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 3, 1, v)) { markProgramFunction(FunctionId::glProgramUniform3f, "ProgramUniform3f."); traceUniform("glProgramUniform3f", location); }
}
void APIENTRY glProgramUniform3fv(GLuint program, GLint location, GLsizei count, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniform3fv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 3, count, value)) { markProgramFunction(FunctionId::glProgramUniform3fv, "ProgramUniform3fv."); traceUniform("glProgramUniform3fv", location); }
}
void APIENTRY glProgramUniform3d(GLuint program, GLint location, GLdouble x, GLdouble y, GLdouble z) {
    auto* ctx = requireCurrentContext("glProgramUniform3d"); if (!ctx) return;
    GLdouble v[] = {x, y, z};
    if (ctx->setUniformDoubleForProgram(program, location, 3, 1, v)) { markProgramFunction(FunctionId::glProgramUniform3d, "ProgramUniform3d."); traceUniform("glProgramUniform3d", location); }
}
void APIENTRY glProgramUniform3dv(GLuint program, GLint location, GLsizei count, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniform3dv"); if (!ctx) return;
    if (ctx->setUniformDoubleForProgram(program, location, 3, count, value)) { markProgramFunction(FunctionId::glProgramUniform3dv, "ProgramUniform3dv."); traceUniform("glProgramUniform3dv", location); }
}
void APIENTRY glProgramUniform3ui(GLuint program, GLint location, GLuint v0, GLuint v1, GLuint v2) {
    auto* ctx = requireCurrentContext("glProgramUniform3ui"); if (!ctx) return;
    GLuint v[] = {v0, v1, v2};
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 3, 1, v)) { markProgramFunction(FunctionId::glProgramUniform3ui, "ProgramUniform3ui."); traceUniform("glProgramUniform3ui", location); }
}
void APIENTRY glProgramUniform3uiv(GLuint program, GLint location, GLsizei count, const GLuint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform3uiv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 3, count, value)) { markProgramFunction(FunctionId::glProgramUniform3uiv, "ProgramUniform3uiv."); traceUniform("glProgramUniform3uiv", location); }
}
void APIENTRY glProgramUniform4i(GLuint program, GLint location, GLint v0, GLint v1, GLint v2, GLint v3) {
    auto* ctx = requireCurrentContext("glProgramUniform4i"); if (!ctx) return;
    GLint v[] = {v0, v1, v2, v3};
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 4, 1, v)) { markProgramFunction(FunctionId::glProgramUniform4i, "ProgramUniform4i."); traceUniform("glProgramUniform4i", location); }
}
void APIENTRY glProgramUniform4iv(GLuint program, GLint location, GLsizei count, const GLint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform4iv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kIntElement, 4, count, value)) { markProgramFunction(FunctionId::glProgramUniform4iv, "ProgramUniform4iv."); traceUniform("glProgramUniform4iv", location); }
}
void APIENTRY glProgramUniform4f(GLuint program, GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) {
    auto* ctx = requireCurrentContext("glProgramUniform4f"); if (!ctx) return;
    GLfloat v[] = {v0, v1, v2, v3};
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 4, 1, v)) { markProgramFunction(FunctionId::glProgramUniform4f, "ProgramUniform4f."); traceUniform("glProgramUniform4f", location); }
}
void APIENTRY glProgramUniform4fv(GLuint program, GLint location, GLsizei count, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniform4fv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kFloatElement, 4, count, value)) { markProgramFunction(FunctionId::glProgramUniform4fv, "ProgramUniform4fv."); traceUniform("glProgramUniform4fv", location); }
}
void APIENTRY glProgramUniform4d(GLuint program, GLint location, GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* ctx = requireCurrentContext("glProgramUniform4d"); if (!ctx) return;
    GLdouble v[] = {x, y, z, w};
    if (ctx->setUniformDoubleForProgram(program, location, 4, 1, v)) { markProgramFunction(FunctionId::glProgramUniform4d, "ProgramUniform4d."); traceUniform("glProgramUniform4d", location); }
}
void APIENTRY glProgramUniform4dv(GLuint program, GLint location, GLsizei count, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniform4dv"); if (!ctx) return;
    if (ctx->setUniformDoubleForProgram(program, location, 4, count, value)) { markProgramFunction(FunctionId::glProgramUniform4dv, "ProgramUniform4dv."); traceUniform("glProgramUniform4dv", location); }
}
void APIENTRY glProgramUniform4ui(GLuint program, GLint location, GLuint v0, GLuint v1, GLuint v2, GLuint v3) {
    auto* ctx = requireCurrentContext("glProgramUniform4ui"); if (!ctx) return;
    GLuint v[] = {v0, v1, v2, v3};
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 4, 1, v)) { markProgramFunction(FunctionId::glProgramUniform4ui, "ProgramUniform4ui."); traceUniform("glProgramUniform4ui", location); }
}
void APIENTRY glProgramUniform4uiv(GLuint program, GLint location, GLsizei count, const GLuint* value) {
    auto* ctx = requireCurrentContext("glProgramUniform4uiv"); if (!ctx) return;
    if (ctx->setUniformScalarVectorForProgram(program, location, kUIntElement, 4, count, value)) { markProgramFunction(FunctionId::glProgramUniform4uiv, "ProgramUniform4uiv."); traceUniform("glProgramUniform4uiv", location); }
}

// Float matrices.
void APIENTRY glProgramUniformMatrix2fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix2fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 2, 2, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix2fv, "ProgramUniformMatrix2fv."); traceUniform("glProgramUniformMatrix2fv", location); }
}
void APIENTRY glProgramUniformMatrix3fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix3fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 3, 3, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix3fv, "ProgramUniformMatrix3fv."); traceUniform("glProgramUniformMatrix3fv", location); }
}
void APIENTRY glProgramUniformMatrix4fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix4fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 4, 4, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix4fv, "ProgramUniformMatrix4fv."); traceUniform("glProgramUniformMatrix4fv", location); }
}
void APIENTRY glProgramUniformMatrix2x3fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix2x3fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 2, 3, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix2x3fv, "ProgramUniformMatrix2x3fv."); traceUniform("glProgramUniformMatrix2x3fv", location); }
}
void APIENTRY glProgramUniformMatrix3x2fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix3x2fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 3, 2, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix3x2fv, "ProgramUniformMatrix3x2fv."); traceUniform("glProgramUniformMatrix3x2fv", location); }
}
void APIENTRY glProgramUniformMatrix2x4fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix2x4fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 2, 4, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix2x4fv, "ProgramUniformMatrix2x4fv."); traceUniform("glProgramUniformMatrix2x4fv", location); }
}
void APIENTRY glProgramUniformMatrix4x2fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix4x2fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 4, 2, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix4x2fv, "ProgramUniformMatrix4x2fv."); traceUniform("glProgramUniformMatrix4x2fv", location); }
}
void APIENTRY glProgramUniformMatrix3x4fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix3x4fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 3, 4, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix3x4fv, "ProgramUniformMatrix3x4fv."); traceUniform("glProgramUniformMatrix3x4fv", location); }
}
void APIENTRY glProgramUniformMatrix4x3fv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix4x3fv"); if (!ctx) return;
    if (ctx->setUniformMatrixForProgram(program, location, 4, 3, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix4x3fv, "ProgramUniformMatrix4x3fv."); traceUniform("glProgramUniformMatrix4x3fv", location); }
}

// Double matrices.
void APIENTRY glProgramUniformMatrix2dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix2dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 2, 2, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix2dv, "ProgramUniformMatrix2dv."); traceUniform("glProgramUniformMatrix2dv", location); }
}
void APIENTRY glProgramUniformMatrix3dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix3dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 3, 3, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix3dv, "ProgramUniformMatrix3dv."); traceUniform("glProgramUniformMatrix3dv", location); }
}
void APIENTRY glProgramUniformMatrix4dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix4dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 4, 4, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix4dv, "ProgramUniformMatrix4dv."); traceUniform("glProgramUniformMatrix4dv", location); }
}
void APIENTRY glProgramUniformMatrix2x3dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix2x3dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 2, 3, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix2x3dv, "ProgramUniformMatrix2x3dv."); traceUniform("glProgramUniformMatrix2x3dv", location); }
}
void APIENTRY glProgramUniformMatrix3x2dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix3x2dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 3, 2, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix3x2dv, "ProgramUniformMatrix3x2dv."); traceUniform("glProgramUniformMatrix3x2dv", location); }
}
void APIENTRY glProgramUniformMatrix2x4dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix2x4dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 2, 4, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix2x4dv, "ProgramUniformMatrix2x4dv."); traceUniform("glProgramUniformMatrix2x4dv", location); }
}
void APIENTRY glProgramUniformMatrix4x2dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix4x2dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 4, 2, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix4x2dv, "ProgramUniformMatrix4x2dv."); traceUniform("glProgramUniformMatrix4x2dv", location); }
}
void APIENTRY glProgramUniformMatrix3x4dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix3x4dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 3, 4, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix3x4dv, "ProgramUniformMatrix3x4dv."); traceUniform("glProgramUniformMatrix3x4dv", location); }
}
void APIENTRY glProgramUniformMatrix4x3dv(GLuint program, GLint location, GLsizei count, GLboolean transpose, const GLdouble* value) {
    auto* ctx = requireCurrentContext("glProgramUniformMatrix4x3dv"); if (!ctx) return;
    if (ctx->setUniformDoubleMatrixForProgram(program, location, 4, 3, count, transpose, value)) { markProgramFunction(FunctionId::glProgramUniformMatrix4x3dv, "ProgramUniformMatrix4x3dv."); traceUniform("glProgramUniformMatrix4x3dv", location); }
}

// --- GL 4.1: Program/Shader Binary and Release (Group 11) ---

void APIENTRY glGetProgramBinary(GLuint program, GLsizei bufSize, GLsizei* length, GLenum* binaryFormat, void* binary) {
    auto* ctx = requireCurrentContext("glGetProgramBinary"); if (!ctx) return;
    // GL 4.6 section 7.5: the binary holds the inputs of the link that made
    // the program's executable (GLContext::getProgramBinary).
    if (ctx->getProgramBinary(program, bufSize, length, binaryFormat, binary)) {
        markProgramFunction(FunctionId::glGetProgramBinary, "GetProgramBinary returns the program's binary.");
    }
    Runtime::shared().recordBootstrapTrace("glGetProgramBinary(program=" + std::to_string(program) + ")");
}

void APIENTRY glProgramBinary(GLuint program, GLenum binaryFormat, const void* binary, GLsizei length) {
    auto* ctx = requireCurrentContext("glProgramBinary"); if (!ctx) return;
    // GL 4.6 section 7.5: a binary of the runtime's format is linked again
    // through the ordinary link; any other binary fails the load with no
    // error (GLContext::programBinary).
    const bool loaded = ctx->programBinary(program, binaryFormat, binary, length);
    markProgramFunction(FunctionId::glProgramBinary, "ProgramBinary links a program from a binary of the runtime's format.");
    Runtime::shared().recordBootstrapTrace("glProgramBinary(program=" + std::to_string(program) + ") -> " + (loaded ? "loaded" : "not loaded"));
}

void APIENTRY glProgramParameteri(GLuint program, GLenum pname, GLint value) {
    auto* ctx = requireCurrentContext("glProgramParameteri"); if (!ctx) return;
    auto* obj = ctx->objects().programs().get(program);
    if (obj == nullptr) {
        recordValidationError(ctx, "glProgramParameteri", GL_INVALID_VALUE,
                              "program is not an existing program object");
        return;
    }

    switch (pname) {
        case GL_GEOMETRY_INPUT_TYPE_ARB:
            if (value != GL_POINTS &&
                value != GL_LINES &&
                value != GL_LINES_ADJACENCY_ARB &&
                value != GL_TRIANGLES &&
                value != GL_TRIANGLES_ADJACENCY_ARB) {
                recordValidationError(
                    ctx,
                    "glProgramParameteri",
                    GL_INVALID_VALUE,
                    "ARB geometry input type is invalid");
                return;
            }
            obj->arbGeometryShader4.inputType = static_cast<GLenum>(value);
            break;
        case GL_GEOMETRY_OUTPUT_TYPE_ARB:
            if (value != GL_POINTS &&
                value != GL_LINE_STRIP &&
                value != GL_TRIANGLE_STRIP) {
                recordValidationError(
                    ctx,
                    "glProgramParameteri",
                    GL_INVALID_VALUE,
                    "ARB geometry output type is invalid");
                return;
            }
            obj->arbGeometryShader4.outputType = static_cast<GLenum>(value);
            break;
        case GL_GEOMETRY_VERTICES_OUT_ARB: {
            GLint maxVertices = 0;
            ctx->capabilities().queryInteger(
                GL_MAX_GEOMETRY_OUTPUT_VERTICES_ARB,
                &maxVertices);
            if (value < 0 || value > maxVertices) {
                recordValidationError(
                    ctx,
                    "glProgramParameteri",
                    GL_INVALID_VALUE,
                    "ARB geometry vertices-out request exceeds the supported range");
                return;
            }
            // The active-varying product is link-dependent. Commit 2's link
            // plan validates it without mutating the current executable.
            obj->arbGeometryShader4.verticesOut = value;
            break;
        }
        case GL_PROGRAM_SEPARABLE:
        case GL_PROGRAM_BINARY_RETRIEVABLE_HINT:
            if (value != GL_TRUE && value != GL_FALSE) {
                recordValidationError(ctx, "glProgramParameteri", GL_INVALID_VALUE,
                                      "value must be GL_TRUE or GL_FALSE");
                return;
            }
            if (pname == GL_PROGRAM_SEPARABLE) {
                obj->separable = (value == GL_TRUE);
            } else {
                // GL 4.6 section 7.5: the hint takes effect at the next
                // successful LinkProgram or ProgramBinary.
                obj->binaryRetrievableHintRequested = (value == GL_TRUE);
            }
            break;
        default:
            recordValidationError(ctx, "glProgramParameteri", GL_INVALID_ENUM,
                                  "pname is not a valid program parameter");
            return;
    }

    markProgramFunction(
        FunctionId::glProgramParameteri,
        "ProgramParameteri request state recorded.");
    Runtime::shared().recordBootstrapTrace("glProgramParameteri(program=" + std::to_string(program) + ", pname=" + std::to_string(pname) + ")");
}

void APIENTRY glShaderBinary(GLsizei count, const GLuint* shaders, GLenum binaryformat, const void* binary, GLsizei length) {
    auto* ctx = requireCurrentContext("glShaderBinary"); if (!ctx) return;
    // GL_ARB_gl_spirv / GL 4.6 §7.2 — only GL_SHADER_BINARY_FORMAT_SPIR_V
    // (0x9551) is recognized. SPIR-V binary is a uint32 stream, so
    // `length` must be divisible by 4. Each listed shader receives the
    // same binary blob — callers typically pass count=1, but GL allows
    // N shader objects sharing the binary (a multi-stage single blob
    // isn't permitted; each call carries one SPIR-V module intended
    // for one stage).
    constexpr GLenum kShaderBinaryFormatSpirV = 0x9551;
    if (binaryformat != kShaderBinaryFormatSpirV) {
        recordValidationError(ctx, "glShaderBinary", GL_INVALID_ENUM,
            "binaryformat not recognized (only GL_SHADER_BINARY_FORMAT_SPIR_V supported)");
        markProgramFunction(FunctionId::glShaderBinary, "ShaderBinary rejected unknown format.");
        return;
    }
    if (count < 0 || length < 0) {
        recordValidationError(ctx, "glShaderBinary", GL_INVALID_VALUE,
            "count/length must be non-negative");
        return;
    }
    if ((length % 4) != 0) {
        recordValidationError(ctx, "glShaderBinary", GL_INVALID_VALUE,
            "SPIR-V binary length must be a multiple of 4 bytes");
        return;
    }
    if (count > 0 && (shaders == nullptr || binary == nullptr)) {
        recordValidationError(ctx, "glShaderBinary", GL_INVALID_VALUE,
            "shaders/binary pointer is null");
        return;
    }
    const std::uint32_t* words = static_cast<const std::uint32_t*>(binary);
    const std::size_t wordCount = static_cast<std::size_t>(length) / 4;
    for (GLsizei i = 0; i < count; ++i) {
        appgl::GLShaderObject* obj = ctx->objects().shaders().get(shaders[i]);
        if (obj == nullptr) {
            recordValidationError(ctx, "glShaderBinary", GL_INVALID_VALUE,
                "one or more shader names are not valid");
            return;
        }
        // Store the SPIR-V blob. `compiled` stays false until
        // `glSpecializeShader` validates the entry point and, if any,
        // applies specialization constants.
        obj->spirv.assign(words, words + wordCount);
        // ARB_gl_spirv: "any existing source string (specified by
        // ShaderSource) is removed", a pending one too.
        obj->source.clear();
        obj->pendingSource.clear();
        obj->hasPendingSource = false;
        obj->compiled = false;
        obj->compileLog.clear();
        obj->isSpirvBinary = true;
        obj->spirvEntryPoint.clear();
        obj->spirvSpecializationConstants.clear();
    }
    markProgramFunction(FunctionId::glShaderBinary, "ShaderBinary SPIR-V accepted.");
}

void APIENTRY glReleaseShaderCompiler(void) {
    auto* ctx = requireCurrentContext("glReleaseShaderCompiler"); if (!ctx) return;
    // Spec: this is a hint — the runtime may ignore it.
    markProgramFunction(FunctionId::glReleaseShaderCompiler, "ReleaseShaderCompiler hint accepted (no-op).");
    Runtime::shared().recordBootstrapTrace("glReleaseShaderCompiler()");
}

// --- GL 4.1: Double-precision vertex attributes (Group 12) ---

void APIENTRY glVertexAttribL1d(GLuint index, GLdouble x) {
    auto* context = requireCurrentContext("glVertexAttribL1d");
    if (context == nullptr) return;
    const GLdouble v[1] = {x};
    context->setVertexAttribLImmediate(index, 1, v);
    markStateFunction(FunctionId::glVertexAttribL1d, "Double vertex attrib immediate (L1d) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL1d(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL2d(GLuint index, GLdouble x, GLdouble y) {
    auto* context = requireCurrentContext("glVertexAttribL2d");
    if (context == nullptr) return;
    const GLdouble v[2] = {x, y};
    context->setVertexAttribLImmediate(index, 2, v);
    markStateFunction(FunctionId::glVertexAttribL2d, "Double vertex attrib immediate (L2d) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL2d(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL3d(GLuint index, GLdouble x, GLdouble y, GLdouble z) {
    auto* context = requireCurrentContext("glVertexAttribL3d");
    if (context == nullptr) return;
    const GLdouble v[3] = {x, y, z};
    context->setVertexAttribLImmediate(index, 3, v);
    markStateFunction(FunctionId::glVertexAttribL3d, "Double vertex attrib immediate (L3d) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL3d(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL4d(GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* context = requireCurrentContext("glVertexAttribL4d");
    if (context == nullptr) return;
    const GLdouble v[4] = {x, y, z, w};
    context->setVertexAttribLImmediate(index, 4, v);
    markStateFunction(FunctionId::glVertexAttribL4d, "Double vertex attrib immediate (L4d) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL4d(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL1dv(GLuint index, const GLdouble* v) {
    auto* context = requireCurrentContext("glVertexAttribL1dv");
    if (context == nullptr) return;
    if (v == nullptr) { recordValidationError(context, "glVertexAttribL1dv", GL_INVALID_VALUE, "v must not be null"); return; }
    context->setVertexAttribLImmediate(index, 1, v);
    markStateFunction(FunctionId::glVertexAttribL1dv, "Double vertex attrib immediate (L1dv) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL1dv(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL2dv(GLuint index, const GLdouble* v) {
    auto* context = requireCurrentContext("glVertexAttribL2dv");
    if (context == nullptr) return;
    if (v == nullptr) { recordValidationError(context, "glVertexAttribL2dv", GL_INVALID_VALUE, "v must not be null"); return; }
    context->setVertexAttribLImmediate(index, 2, v);
    markStateFunction(FunctionId::glVertexAttribL2dv, "Double vertex attrib immediate (L2dv) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL2dv(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL3dv(GLuint index, const GLdouble* v) {
    auto* context = requireCurrentContext("glVertexAttribL3dv");
    if (context == nullptr) return;
    if (v == nullptr) { recordValidationError(context, "glVertexAttribL3dv", GL_INVALID_VALUE, "v must not be null"); return; }
    context->setVertexAttribLImmediate(index, 3, v);
    markStateFunction(FunctionId::glVertexAttribL3dv, "Double vertex attrib immediate (L3dv) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL3dv(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribL4dv(GLuint index, const GLdouble* v) {
    auto* context = requireCurrentContext("glVertexAttribL4dv");
    if (context == nullptr) return;
    if (v == nullptr) { recordValidationError(context, "glVertexAttribL4dv", GL_INVALID_VALUE, "v must not be null"); return; }
    context->setVertexAttribLImmediate(index, 4, v);
    markStateFunction(FunctionId::glVertexAttribL4dv, "Double vertex attrib immediate (L4dv) stored.");
    Runtime::shared().recordBootstrapTrace("glVertexAttribL4dv(index=" + std::to_string(index) + ")");
}

void APIENTRY glVertexAttribLPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer) {
    auto* context = requireCurrentContext("glVertexAttribLPointer");
    if (context == nullptr) return;
    if (!context->vertexAttribLPointer(index, size, type, stride, pointer)) {
        // Error already pushed by context method.
        return;
    }
    markStateFunction(FunctionId::glVertexAttribLPointer, "Double-precision vertex attribute pointer stored (f64→f32 at draw time).");
    Runtime::shared().recordBootstrapTrace("glVertexAttribLPointer(index=" + std::to_string(index) + ", size=" + std::to_string(size) + ")");
}

void APIENTRY glGetVertexAttribLdv(GLuint index, GLenum pname, GLdouble* params) {
    auto* context = requireCurrentContext("glGetVertexAttribLdv");
    if (context == nullptr) return;
    if (!context->getVertexAttribLdv(index, pname, params)) {
        return;
    }
    markStateFunction(FunctionId::glGetVertexAttribLdv, "Double vertex attrib readback returns CPU-side shadow.");
    Runtime::shared().recordBootstrapTrace("glGetVertexAttribLdv(index=" + std::to_string(index) + ", pname=" + std::to_string(pname) + ")");
}

// --- GL 4.1: Shader precision (Group 13) ---

void APIENTRY glGetShaderPrecisionFormat(GLenum shadertype, GLenum precisiontype, GLint* range, GLint* precision) {
    auto* context = requireCurrentContext("glGetShaderPrecisionFormat");
    if (context == nullptr) return;
    context->getShaderPrecisionFormat(shadertype, precisiontype, range, precision);
    markStateFunction(FunctionId::glGetShaderPrecisionFormat, "Shader precision query returns Metal-appropriate ranges.");
    Runtime::shared().recordBootstrapTrace("glGetShaderPrecisionFormat(shadertype=" + std::to_string(shadertype) + ", precisiontype=" + std::to_string(precisiontype) + ")");
}

// --- GL 4.1: Program Pipeline Objects (Group 9) ---

static void appglResetProgramSubroutineSelections(GLProgramObject& programObject,
                                                  bool markDirty);
static void appglResetPipelineSubroutineSelections(GLContext* ctx,
                                                   const GLProgramPipelineObject& ppo);

namespace {

// The task and mesh bits (GL_EXT_mesh_shader) are held only by programs linked
// while those stages are available.
constexpr GLbitfield kAppGLPipelineStageMask =
    GL_VERTEX_SHADER_BIT |
    GL_TESS_CONTROL_SHADER_BIT |
    GL_TESS_EVALUATION_SHADER_BIT |
    GL_GEOMETRY_SHADER_BIT |
    GL_FRAGMENT_SHADER_BIT |
    GL_COMPUTE_SHADER_BIT |
    GL_TASK_SHADER_BIT_EXT |
    GL_MESH_SHADER_BIT_EXT;

bool appglUniformTypeIsSampler(GLenum type) {
    switch (type) {
        case GL_SAMPLER_1D: case GL_INT_SAMPLER_1D:
        case GL_UNSIGNED_INT_SAMPLER_1D: case GL_SAMPLER_1D_SHADOW:
        case GL_SAMPLER_2D: case GL_INT_SAMPLER_2D:
        case GL_UNSIGNED_INT_SAMPLER_2D: case GL_SAMPLER_2D_SHADOW:
        case GL_SAMPLER_3D: case GL_INT_SAMPLER_3D:
        case GL_UNSIGNED_INT_SAMPLER_3D:
        case GL_SAMPLER_CUBE: case GL_INT_SAMPLER_CUBE:
        case GL_UNSIGNED_INT_SAMPLER_CUBE: case GL_SAMPLER_CUBE_SHADOW:
        case GL_SAMPLER_1D_ARRAY: case GL_INT_SAMPLER_1D_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY: case GL_SAMPLER_1D_ARRAY_SHADOW:
        case GL_SAMPLER_2D_ARRAY: case GL_INT_SAMPLER_2D_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY: case GL_SAMPLER_2D_ARRAY_SHADOW:
        case GL_SAMPLER_CUBE_MAP_ARRAY: case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
        case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
        case GL_SAMPLER_2D_RECT: case GL_INT_SAMPLER_2D_RECT:
        case GL_UNSIGNED_INT_SAMPLER_2D_RECT: case GL_SAMPLER_2D_RECT_SHADOW:
        case GL_SAMPLER_BUFFER: case GL_INT_SAMPLER_BUFFER:
        case GL_UNSIGNED_INT_SAMPLER_BUFFER:
        case GL_SAMPLER_2D_MULTISAMPLE: case GL_INT_SAMPLER_2D_MULTISAMPLE:
        case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
        case GL_SAMPLER_2D_MULTISAMPLE_ARRAY:
        case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
        case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

bool appglPipelineHasMiddleStageWithoutVertex(
    const GLProgramPipelineObject& ppo) {
    return ppo.vertexProgram == 0 &&
        (ppo.tessControlProgram != 0 ||
         ppo.tessEvalProgram != 0 ||
         ppo.geometryProgram != 0);
}

bool appglPipelineHasSplitMultiStageProgram(
    const GLProgramPipelineObject& ppo) {
    const std::array<GLuint, 5> orderedGraphicsStages = {
        ppo.vertexProgram,
        ppo.tessControlProgram,
        ppo.tessEvalProgram,
        ppo.geometryProgram,
        ppo.fragmentProgram,
    };
    for (std::size_t first = 0; first < orderedGraphicsStages.size(); ++first) {
        const GLuint program = orderedGraphicsStages[first];
        if (program == 0) {
            continue;
        }
        for (std::size_t last = first + 1; last < orderedGraphicsStages.size(); ++last) {
            if (orderedGraphicsStages[last] != program) {
                continue;
            }
            for (std::size_t mid = first + 1; mid < last; ++mid) {
                const GLuint middleProgram = orderedGraphicsStages[mid];
                if (middleProgram != 0 && middleProgram != program) {
                    return true;
                }
            }
        }
    }
    // GL_EXT_mesh_shader: the task, mesh and fragment stages are in pipeline
    // order as well; with three stages the one split is a program active for
    // the task and fragment stages with another active for the mesh stage.
    return ppo.taskProgram != 0 && ppo.fragmentProgram == ppo.taskProgram &&
           ppo.meshProgram != 0 && ppo.meshProgram != ppo.taskProgram;
}

bool appglPipelineStageSelectionsMatchExecutables(
    GLContext* ctx,
    const GLProgramPipelineObject& ppo,
    bool requireLinkedSeparable) {
    if (ctx == nullptr) {
        return false;
    }
    std::array<std::pair<GLuint, GLbitfield>, 8> assigned{};
    std::size_t assignedCount = 0;
    auto addStage = [&](GLuint program, GLbitfield stageBit) {
        if (program == 0) {
            return;
        }
        for (std::size_t i = 0; i < assignedCount; ++i) {
            if (assigned[i].first == program) {
                assigned[i].second |= stageBit;
                return;
            }
        }
        if (assignedCount < assigned.size()) {
            assigned[assignedCount++] = {program, stageBit};
        }
    };

    addStage(ppo.vertexProgram, GL_VERTEX_SHADER_BIT);
    addStage(ppo.tessControlProgram, GL_TESS_CONTROL_SHADER_BIT);
    addStage(ppo.tessEvalProgram, GL_TESS_EVALUATION_SHADER_BIT);
    addStage(ppo.geometryProgram, GL_GEOMETRY_SHADER_BIT);
    addStage(ppo.fragmentProgram, GL_FRAGMENT_SHADER_BIT);
    addStage(ppo.computeProgram, GL_COMPUTE_SHADER_BIT);
    addStage(ppo.taskProgram, GL_TASK_SHADER_BIT_EXT);
    addStage(ppo.meshProgram, GL_MESH_SHADER_BIT_EXT);

    for (std::size_t i = 0; i < assignedCount; ++i) {
        const GLuint programName = assigned[i].first;
        const GLbitfield assignedStages = assigned[i].second;
        const GLProgramObject* program =
            ctx->objects().programs().get(programName);
        if (program == nullptr) {
            return false;
        }
        if (requireLinkedSeparable && (!program->linked || !program->separableLinked)) {
            return false;
        }
        const GLbitfield executableStages =
            program->linkedStageBits & kAppGLPipelineStageMask;
        if ((executableStages & ~assignedStages) != 0) {
            return false;
        }
    }
    return true;
}

bool appglPipelineHasSamplerTypeConflict(
    GLContext* ctx,
    const GLProgramPipelineObject& ppo) {
    if (ctx == nullptr) {
        return false;
    }
    const std::array<GLuint, 8> stagePrograms = {
        ppo.vertexProgram,
        ppo.tessControlProgram,
        ppo.tessEvalProgram,
        ppo.geometryProgram,
        ppo.fragmentProgram,
        ppo.computeProgram,
        ppo.taskProgram,
        ppo.meshProgram,
    };
    std::array<GLuint, 8> uniquePrograms{};
    std::size_t uniqueCount = 0;
    for (GLuint programName : stagePrograms) {
        if (programName == 0) {
            continue;
        }
        bool seen = false;
        for (std::size_t i = 0; i < uniqueCount; ++i) {
            if (uniquePrograms[i] == programName) {
                seen = true;
                break;
            }
        }
        if (!seen && uniqueCount < uniquePrograms.size()) {
            uniquePrograms[uniqueCount++] = programName;
        }
    }

    std::unordered_map<GLint, GLenum> typeByTextureUnit;
    for (std::size_t i = 0; i < uniqueCount; ++i) {
        const GLProgramObject* program =
            ctx->objects().programs().get(uniquePrograms[i]);
        if (program == nullptr || !program->linked) {
            continue;
        }
        for (const GLProgramUniformInfo& uniform : program->uniforms) {
            if (uniform.location < 0 ||
                !appglUniformTypeIsSampler(uniform.type)) {
                continue;
            }
            const auto valueIt = program->uniformValues.find(uniform.location);
            const GLProgramUniformValue* value =
                (valueIt != program->uniformValues.end()) ? &valueIt->second : nullptr;
            const GLint elementCount = std::max<GLint>(uniform.arraySize, 1);
            for (GLint element = 0; element < elementCount; ++element) {
                GLint unit = (uniform.explicitBinding >= 0)
                    ? (uniform.explicitBinding + element) : 0;
                bool hasElementValue = false;
                if (value != nullptr &&
                    static_cast<std::size_t>(element) < value->ints.size()) {
                    unit = value->ints[static_cast<std::size_t>(element)];
                    hasElementValue = true;
                }
                if (elementCount > 1 &&
                    uniform.explicitBinding < 0 &&
                    (!hasElementValue || unit == 0)) {
                    continue;
                }
                const auto [it, inserted] =
                    typeByTextureUnit.emplace(unit, uniform.type);
                if (!inserted && it->second != uniform.type) {
                    return true;
                }
            }
        }
    }
    return false;
}

GLProgramPipelineObject* appglAcquireProgramPipelineState(
    GLContext* ctx,
    GLuint pipeline) {
    if (ctx == nullptr || pipeline == 0) {
        return nullptr;
    }
    GLProgramPipelineObject* ppo = ctx->objects().programPipelines().get(pipeline);
    if (ppo != nullptr) {
        ppo->instantiated = true;
    }
    return ppo;
}

} // namespace

void APIENTRY glGenProgramPipelines(GLsizei n, GLuint* pipelines) {
    auto* ctx = requireCurrentContext("glGenProgramPipelines");
    if (!ctx) return;
    if (n < 0) {
        recordValidationError(ctx, "glGenProgramPipelines", GL_INVALID_VALUE, "n < 0");
        return;
    }
    for (GLsizei i = 0; i < n; ++i) {
        pipelines[i] = ctx->objects().programPipelines().reserveName();
    }
    markProgramFunction(FunctionId::glGenProgramPipelines, "Program pipeline name generation.");
    Runtime::shared().recordBootstrapTrace("glGenProgramPipelines(n=" + std::to_string(n) + ")");
}

void APIENTRY glDeleteProgramPipelines(GLsizei n, const GLuint* pipelines) {
    auto* ctx = requireCurrentContext("glDeleteProgramPipelines");
    if (!ctx) return;
    if (n < 0) {
        recordValidationError(ctx, "glDeleteProgramPipelines", GL_INVALID_VALUE, "n < 0");
        return;
    }
    if (!ctx->deleteProgramPipelines(n, pipelines)) return;
    markProgramFunction(FunctionId::glDeleteProgramPipelines, "Program pipeline deletion.");
    Runtime::shared().recordBootstrapTrace("glDeleteProgramPipelines(n=" + std::to_string(n) + ")");
}

GLboolean APIENTRY glIsProgramPipeline(GLuint pipeline) {
    auto* ctx = requireCurrentContext("glIsProgramPipeline");
    if (!ctx) return GL_FALSE;
    // GL 4.6 §7.4: glIsProgramPipeline returns TRUE only after a name
    // has been INSTANTIATED (via glBindProgramPipeline or the DSA
    // glCreateProgramPipelines path), not just reserved by
    // glGenProgramPipelines.
    auto* obj = ctx->objects().programPipelines().get(pipeline);
    GLboolean result = (obj != nullptr && obj->instantiated) ? GL_TRUE : GL_FALSE;
    markProgramFunction(FunctionId::glIsProgramPipeline, "Program pipeline existence query.");
    return result;
}

void APIENTRY glBindProgramPipeline(GLuint pipeline) {
    auto* ctx = requireCurrentContext("glBindProgramPipeline");
    if (!ctx) return;
    if (ctx->isTransformFeedbackActive() && !ctx->isTransformFeedbackPaused()) {
        recordValidationError(ctx, "glBindProgramPipeline", GL_INVALID_OPERATION,
                              "cannot bind a program pipeline while transform feedback is active");
        return;
    }
    if (pipeline != 0) {
        auto* obj = ctx->objects().programPipelines().get(pipeline);
        if (!obj) {
            recordValidationError(ctx, "glBindProgramPipeline", GL_INVALID_OPERATION, "pipeline does not exist");
            return;
        }
        // First bind instantiates the glGen-reserved name.
        obj->instantiated = true;
    }
    // State-tracked binding (no Metal effect yet — separable programs
    // still aren't wired to Metal pipeline-state), but the state-
    // tracker record lets drawArrays / drawElements see which pipeline
    // is current so they can look up pipeline stages and reject draws
    // with no VS (CTS geometry_shader.api.fs_gs_draw_call etc.).
    const GLuint previousPipeline = ctx->state().programPipelineBinding();
    ctx->state().setCurrentProgramPipeline(pipeline);
    if (pipeline != 0 && pipeline != previousPipeline &&
        ctx->state().currentProgram() == 0) {
        if (const auto* ppo = ctx->objects().programPipelines().get(pipeline)) {
            appglResetPipelineSubroutineSelections(ctx, *ppo);
        }
    }
    markProgramFunction(FunctionId::glBindProgramPipeline, "Program pipeline binding (state-tracked).");
    Runtime::shared().recordBootstrapTrace("glBindProgramPipeline(pipeline=" + std::to_string(pipeline) + ")");
}

void APIENTRY glUseProgramStages(GLuint pipeline, GLbitfield stages, GLuint program) {
    auto* ctx = requireCurrentContext("glUseProgramStages");
    if (!ctx) return;
    if (ctx->isTransformFeedbackActive() &&
        !ctx->isTransformFeedbackPaused() &&
        ctx->state().currentProgramPipeline() == pipeline) {
        recordValidationError(ctx, "glUseProgramStages", GL_INVALID_OPERATION,
                              "cannot use program stages while transform feedback is active");
        return;
    }
    // GL 4.6 §7.4.1 — `stages` must be either GL_ALL_SHADER_BITS
    // (the sentinel, 0xFFFFFFFF) or a subset of the six defined
    // shader-stage bits. Any other bit raises INVALID_VALUE.
    // CTS `sepshaderobjs.UseProgStagesApi` plants
    // `GL_ALL_SHADER_BITS ^ (VS|FS)` which has many reserved bits
    // set and asserts INVALID_VALUE.
    constexpr GLbitfield kAllowedStageMask =
        GL_VERTEX_SHADER_BIT |
        GL_TESS_CONTROL_SHADER_BIT |
        GL_TESS_EVALUATION_SHADER_BIT |
        GL_GEOMETRY_SHADER_BIT |
        GL_FRAGMENT_SHADER_BIT |
        GL_COMPUTE_SHADER_BIT;
    // GL_EXT_mesh_shader, section 7.4: TASK_SHADER_BIT_EXT and
    // MESH_SHADER_BIT_EXT name stages as well while those stages are
    // available; otherwise they stay invalid bits.
    const GLbitfield allowedStageMask = kAllowedStageMask |
        (ctx->capabilities().meshShaderStagesAvailable()
             ? static_cast<GLbitfield>(GL_TASK_SHADER_BIT_EXT | GL_MESH_SHADER_BIT_EXT)
             : static_cast<GLbitfield>(0));
    if (stages != GL_ALL_SHADER_BITS && (stages & ~allowedStageMask) != 0) {
        recordValidationError(ctx, "glUseProgramStages", GL_INVALID_VALUE,
                              "stages contains bits that are not valid shader stages");
        return;
    }
    auto* ppo = appglAcquireProgramPipelineState(ctx, pipeline);
    if (!ppo) {
        recordValidationError(ctx, "glUseProgramStages", GL_INVALID_OPERATION, "pipeline does not exist");
        return;
    }
    // GL 4.6 §7.4.1 — if `program` is non-zero, it must be the name
    // of an existing program that is linked and has GL_PROGRAM_SEPARABLE
    // set. Otherwise INVALID_OPERATION. CTS
    // `sepshaderobjs.UseProgStagesApi` re-links a program with
    // SEPARABLE=FALSE and asserts INVALID_OPERATION on the subsequent
    // useProgramStages.
    GLProgramObject* prog = nullptr;
    GLbitfield executableStages = 0;
    if (program != 0) {
        prog = ctx->objects().programs().get(program);
        if (prog == nullptr || !prog->linked) {
            recordValidationError(ctx, "glUseProgramStages", GL_INVALID_OPERATION,
                                  "program is not a valid, linked program");
            return;
        }
        if (!prog->separableLinked) {
            recordValidationError(ctx, "glUseProgramStages", GL_INVALID_OPERATION,
                                  "program was not linked with GL_PROGRAM_SEPARABLE=TRUE");
            return;
        }
        executableStages = prog->linkedStageBits & allowedStageMask;
    }
    if (ctx->recordDisplayListUseProgramStages(pipeline, stages, program)) {
        return;
    }
    // Track stage assignments on CPU.
    std::array<GLuint, 8> replacedPrograms{};
    std::size_t replacedProgramCount = 0;
    auto rememberReplacedProgram = [&](GLuint oldProgram) {
        if (oldProgram == 0 || oldProgram == program) {
            return;
        }
        for (std::size_t i = 0; i < replacedProgramCount; ++i) {
            if (replacedPrograms[i] == oldProgram) {
                return;
            }
        }
        if (replacedProgramCount < replacedPrograms.size()) {
            replacedPrograms[replacedProgramCount++] = oldProgram;
        }
    };
    auto replaceStage = [&](GLuint& stageProgram, GLbitfield stageBit) {
        rememberReplacedProgram(stageProgram);
        stageProgram = ((executableStages & stageBit) != 0) ? program : 0;
    };
    if (stages & GL_VERTEX_SHADER_BIT)          replaceStage(ppo->vertexProgram, GL_VERTEX_SHADER_BIT);
    if (stages & GL_FRAGMENT_SHADER_BIT)        replaceStage(ppo->fragmentProgram, GL_FRAGMENT_SHADER_BIT);
    if (stages & GL_GEOMETRY_SHADER_BIT)        replaceStage(ppo->geometryProgram, GL_GEOMETRY_SHADER_BIT);
    if (stages & GL_TESS_CONTROL_SHADER_BIT)    replaceStage(ppo->tessControlProgram, GL_TESS_CONTROL_SHADER_BIT);
    if (stages & GL_TESS_EVALUATION_SHADER_BIT) replaceStage(ppo->tessEvalProgram, GL_TESS_EVALUATION_SHADER_BIT);
    if (stages & GL_COMPUTE_SHADER_BIT)         replaceStage(ppo->computeProgram, GL_COMPUTE_SHADER_BIT);
    // ALL_SHADER_BITS has these two bits set as well.
    if (stages & allowedStageMask & GL_TASK_SHADER_BIT_EXT) replaceStage(ppo->taskProgram, GL_TASK_SHADER_BIT_EXT);
    if (stages & allowedStageMask & GL_MESH_SHADER_BIT_EXT) replaceStage(ppo->meshProgram, GL_MESH_SHADER_BIT_EXT);
    if (stages == GL_ALL_SHADER_BITS) {
        replaceStage(ppo->vertexProgram, GL_VERTEX_SHADER_BIT);
        replaceStage(ppo->fragmentProgram, GL_FRAGMENT_SHADER_BIT);
        replaceStage(ppo->geometryProgram, GL_GEOMETRY_SHADER_BIT);
        replaceStage(ppo->tessControlProgram, GL_TESS_CONTROL_SHADER_BIT);
        replaceStage(ppo->tessEvalProgram, GL_TESS_EVALUATION_SHADER_BIT);
        replaceStage(ppo->computeProgram, GL_COMPUTE_SHADER_BIT);
    }
    for (std::size_t i = 0; i < replacedProgramCount; ++i) {
        ctx->finalizeDeletedProgramIfUnused(replacedPrograms[i]);
    }
    if (program != 0 &&
        ctx->state().currentProgram() == 0 &&
        ctx->state().currentProgramPipeline() == pipeline) {
        if (auto* prog = ctx->objects().programs().get(program)) {
            appglResetProgramSubroutineSelections(*prog, true);
        }
    }
    markProgramFunction(FunctionId::glUseProgramStages, "UseProgramStages stage assignment (state-tracked).");
    Runtime::shared().recordBootstrapTrace("glUseProgramStages(pipeline=" + std::to_string(pipeline) + ", stages=" + std::to_string(stages) + ", program=" + std::to_string(program) + ")");
}

void APIENTRY glActiveShaderProgram(GLuint pipeline, GLuint program) {
    auto* ctx = requireCurrentContext("glActiveShaderProgram");
    if (!ctx) return;
    auto* ppo = appglAcquireProgramPipelineState(ctx, pipeline);
    if (!ppo) {
        recordValidationError(ctx, "glActiveShaderProgram", GL_INVALID_OPERATION, "pipeline does not exist");
        return;
    }
    // GL 4.6 §7.4 — if `program` is non-zero it must name an
    // existing program (not necessarily linked). Nonexistent names
    // raise INVALID_VALUE; unlinked-but-existing programs raise
    // INVALID_OPERATION. CTS `sepshaderobjs.PipelineApi` probes
    // both negative paths.
    if (program != 0) {
        if (ctx->objects().shaders().get(program) != nullptr) {
            recordValidationError(ctx, "glActiveShaderProgram", GL_INVALID_OPERATION,
                                  "program names a shader object");
            return;
        }
        auto* prog = ctx->objects().programs().get(program);
        if (prog == nullptr) {
            recordValidationError(ctx, "glActiveShaderProgram", GL_INVALID_VALUE,
                                  "program is not the name of an existing program");
            return;
        }
        if (!prog->linked) {
            recordValidationError(ctx, "glActiveShaderProgram", GL_INVALID_OPERATION,
                                  "program is not linked");
            return;
        }
    }
    const GLuint oldProgram = ppo->activeShaderProgram;
    ppo->activeShaderProgram = program;
    if (oldProgram != 0 && oldProgram != program) {
        ctx->finalizeDeletedProgramIfUnused(oldProgram);
    }
    markProgramFunction(FunctionId::glActiveShaderProgram, "ActiveShaderProgram sets default uniform target.");
    Runtime::shared().recordBootstrapTrace("glActiveShaderProgram(pipeline=" + std::to_string(pipeline) + ", program=" + std::to_string(program) + ")");
}

GLuint APIENTRY glCreateShaderProgramv(GLenum type, GLsizei count, const GLchar* const* strings) {
    auto* ctx = requireCurrentContext("glCreateShaderProgramv");
    if (!ctx) return 0;
    // GL 4.1 §7.3 / ARB_separate_shader_objects: glCreateShaderProgramv
    // validates count up-front. Negative count → INVALID_VALUE +
    // return 0. CTS `sepshaderobjs.CreateShadProgApi` asserts this.
    if (count < 0) {
        recordValidationError(ctx, "glCreateShaderProgramv", GL_INVALID_VALUE, "count must be non-negative");
        return 0;
    }
    // Convenience function: create shader, source, compile, create program, attach, link, delete shader.
    GLuint shader = ctx->createShader(type);
    if (shader == 0) {
        // `createShader(invalid)` already pushed INVALID_ENUM via
        // GLContext::pushError — don't double-push here. A second
        // push would pollute the error queue for the caller's next
        // glGetError (CTS `sepshaderobjs.CreateShadProgApi` sequences
        // invalid-type then negative-count, and the second check
        // previously saw the stale INVALID_ENUM instead of fresh
        // INVALID_VALUE from the negative-count path).
        return 0;
    }
    ctx->shaderSource(shader, count, strings, nullptr);
    ctx->compileShader(shader);
    GLint compiled = 0;
    ctx->getShaderiv(shader, GL_COMPILE_STATUS, &compiled);

    GLuint program = ctx->createProgram();
    if (compiled) {
        // GL 4.1 §7.3 / ARB_separate_shader_objects: the program
        // returned by glCreateShaderProgramv is always created
        // with PROGRAM_SEPARABLE = TRUE. Set the flag before
        // linking so the per-stage-only pipeline kind path
        // (e.g. VertexOnly) accepts it — otherwise the new
        // `incomplete_program_objects` stage-completeness check
        // rejects the link because there's no FS/GS attached.
        if (auto* obj = ctx->objects().programs().get(program)) {
            obj->separable = true;
        }
        ctx->attachShader(program, shader);
        ctx->linkProgram(program);
        ctx->detachShader(program, shader);
    }
    ctx->deleteShader(shader);

    markProgramFunction(FunctionId::glCreateShaderProgramv, "CreateShaderProgramv convenience (create+compile+link).");
    Runtime::shared().recordBootstrapTrace("glCreateShaderProgramv(type=" + std::to_string(type) + ", count=" + std::to_string(count) + ") -> " + std::to_string(program));
    return program;
}

void APIENTRY glValidateProgramPipeline(GLuint pipeline) {
    auto* ctx = requireCurrentContext("glValidateProgramPipeline");
    if (!ctx) return;
    auto* ppo = appglAcquireProgramPipelineState(ctx, pipeline);
    if (!ppo) {
        recordValidationError(ctx, "glValidateProgramPipeline", GL_INVALID_OPERATION, "pipeline does not exist");
        return;
    }
    // GL 4.6 §11.1.3.12: VALIDATE_STATUS = TRUE only if the
    // pipeline has at least one stage bound AND all stages are
    // consistent. Empty pipeline fails. CTS
    // `sepshaderobjs.PipelineApi` validates an empty pipeline
    // and expects VALIDATE_STATUS = FALSE.
    const GLuint stages[] = {
        ppo->vertexProgram, ppo->fragmentProgram, ppo->geometryProgram,
        ppo->tessControlProgram, ppo->tessEvalProgram, ppo->computeProgram,
        ppo->taskProgram, ppo->meshProgram,
    };
    bool hasAnyStage = false;
    bool allSeparable = true;
    for (GLuint p : stages) {
        if (p == 0) continue;
        hasAnyStage = true;
        auto* prog = ctx->objects().programs().get(p);
        // A stage-program must be linked AND have
        // GL_PROGRAM_SEPARABLE (as snapshotted at link time) set.
        // CTS `sepshaderobjs.PipelineApi` re-links a stage program
        // with SEPARABLE=FALSE and asserts validation fails.
        if (prog == nullptr || !prog->linked || !prog->separableLinked) {
            allSeparable = false;
        }
    }
    if (!hasAnyStage) {
        ppo->validated = false;
        ppo->infoLog = "Pipeline has no stages bound.";
    } else if (!allSeparable) {
        ppo->validated = false;
        ppo->infoLog = "One or more stage programs are not separable or not linked.";
    } else if (appglPipelineHasMiddleStageWithoutVertex(*ppo)) {
        ppo->validated = false;
        ppo->infoLog = "Pipeline has tessellation or geometry stages without an active vertex stage.";
    } else if (appglPipelineHasSplitMultiStageProgram(*ppo)) {
        ppo->validated = false;
        ppo->infoLog = "Pipeline has a multi-stage program split by another active program.";
    } else if (!appglPipelineStageSelectionsMatchExecutables(ctx, *ppo, true)) {
        ppo->validated = false;
        ppo->infoLog = "One or more stage programs contain executable stages not active in the pipeline.";
    } else if (appglPipelineHasSamplerTypeConflict(ctx, *ppo)) {
        ppo->validated = false;
        ppo->infoLog = "Pipeline has active samplers of different types on the same texture unit.";
    } else {
        ppo->validated = true;
        ppo->infoLog = "Validation successful (AppGL stub).";
    }
    markProgramFunction(FunctionId::glValidateProgramPipeline, "ValidateProgramPipeline state-tracked.");
    Runtime::shared().recordBootstrapTrace("glValidateProgramPipeline(pipeline=" + std::to_string(pipeline) + ")");
}

void APIENTRY glGetProgramPipelineiv(GLuint pipeline, GLenum pname, GLint* params) {
    auto* ctx = requireCurrentContext("glGetProgramPipelineiv");
    if (!ctx || !params) return;
    auto* ppo = appglAcquireProgramPipelineState(ctx, pipeline);
    if (!ppo) {
        recordValidationError(ctx, "glGetProgramPipelineiv", GL_INVALID_OPERATION, "pipeline does not exist");
        return;
    }
    switch (pname) {
        case GL_ACTIVE_PROGRAM:              *params = static_cast<GLint>(ppo->activeShaderProgram); break;
        case GL_VERTEX_SHADER:               *params = static_cast<GLint>(ppo->vertexProgram); break;
        case GL_FRAGMENT_SHADER:             *params = static_cast<GLint>(ppo->fragmentProgram); break;
        case GL_GEOMETRY_SHADER:             *params = static_cast<GLint>(ppo->geometryProgram); break;
        case GL_TESS_CONTROL_SHADER:         *params = static_cast<GLint>(ppo->tessControlProgram); break;
        case GL_TESS_EVALUATION_SHADER:      *params = static_cast<GLint>(ppo->tessEvalProgram); break;
        case GL_COMPUTE_SHADER:              *params = static_cast<GLint>(ppo->computeProgram); break;
        // GL_EXT_mesh_shader, table 23.31: the task and mesh stage programs;
        // names only while those stages are available.
        case GL_TASK_SHADER_EXT:
        case GL_MESH_SHADER_EXT:
            if (!ctx->capabilities().meshShaderStagesAvailable()) {
                recordValidationError(ctx, "glGetProgramPipelineiv", GL_INVALID_ENUM, "invalid pname");
                return;
            }
            *params = static_cast<GLint>(pname == GL_TASK_SHADER_EXT ? ppo->taskProgram
                                                                     : ppo->meshProgram);
            break;
        case GL_VALIDATE_STATUS:             *params = ppo->validated ? GL_TRUE : GL_FALSE; break;
        case GL_INFO_LOG_LENGTH:
            // GL 4.6 §7.13.1: 0 if no info log, else length + 1.
            *params = ppo->infoLog.empty()
                ? 0 : static_cast<GLint>(ppo->infoLog.size() + 1);
            break;
        default:
            recordValidationError(ctx, "glGetProgramPipelineiv", GL_INVALID_ENUM, "invalid pname");
            return;
    }
    markProgramFunction(FunctionId::glGetProgramPipelineiv, "GetProgramPipelineiv returns pipeline state.");
    Runtime::shared().recordBootstrapTrace("glGetProgramPipelineiv(pipeline=" + std::to_string(pipeline) + ", pname=" + std::to_string(pname) + ")");
}

void APIENTRY glGetProgramPipelineInfoLog(GLuint pipeline, GLsizei bufSize, GLsizei* length, GLchar* infoLog) {
    auto* ctx = requireCurrentContext("glGetProgramPipelineInfoLog");
    if (!ctx) return;
    if (bufSize < 0) {
        recordValidationError(ctx, "glGetProgramPipelineInfoLog", GL_INVALID_VALUE, "bufSize must be non-negative");
        return;
    }
    auto* ppo = ctx->objects().programPipelines().get(pipeline);
    if (!ppo) {
        // GL 4.6 §11.1.3.11: INVALID_VALUE (not INVALID_OPERATION)
        // when pipeline is not a program-pipeline object name.
        recordValidationError(ctx, "glGetProgramPipelineInfoLog", GL_INVALID_VALUE, "pipeline is not a program-pipeline object");
        return;
    }
    GLsizei logLen = static_cast<GLsizei>(ppo->infoLog.size());
    GLsizei copyLen = (bufSize > 0) ? std::min(logLen, bufSize - 1) : 0;
    if (infoLog && copyLen > 0) {
        std::memcpy(infoLog, ppo->infoLog.c_str(), static_cast<std::size_t>(copyLen));
        infoLog[copyLen] = '\0';
    } else if (infoLog && bufSize > 0) {
        infoLog[0] = '\0';
    }
    if (length) *length = copyLen;
    markProgramFunction(FunctionId::glGetProgramPipelineInfoLog, "GetProgramPipelineInfoLog returns validation log.");
    Runtime::shared().recordBootstrapTrace("glGetProgramPipelineInfoLog(pipeline=" + std::to_string(pipeline) + ")");
}

// --- GL 4.0: Subroutine Uniforms (Group 3, stub-with-state) ---
// Metal has no subroutine equivalent. These stubs report 0 subroutines/locations,
// making them spec-legal for programs without subroutine declarations.

static std::string appglStripBracketZeroSuffix(const std::string& n) {
    if (n.size() >= 3 && n.compare(n.size() - 3, 3, "[0]") == 0) {
        return n.substr(0, n.size() - 3);
    }
    return n;
}

static bool appglParseStrictArrayIndex(const std::string& s, GLint& out) {
    if (s.empty()) return false;
    if (s[0] == '0' && s.size() > 1) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    char* endp = nullptr;
    long v = std::strtol(s.c_str(), &endp, 10);
    if (v < 0 || v > std::numeric_limits<GLint>::max()) return false;
    out = static_cast<GLint>(v);
    return true;
}

static bool appglParseArrayElementLookup(
    const std::string& lookup,
    std::string& baseName,
    std::vector<GLint>& indices) {
    indices.clear();
    const std::size_t firstBracket = lookup.find('[');
    if (firstBracket == std::string::npos) {
        baseName = lookup;
        return !baseName.empty();
    }
    baseName = lookup.substr(0, firstBracket);
    if (baseName.empty()) return false;
    std::size_t p = firstBracket;
    while (p < lookup.size()) {
        if (lookup[p] != '[') return false;
        const std::size_t close = lookup.find(']', p + 1);
        if (close == std::string::npos) return false;
        GLint idx = 0;
        if (!appglParseStrictArrayIndex(lookup.substr(p + 1, close - p - 1), idx)) {
            return false;
        }
        indices.push_back(idx);
        p = close + 1;
    }
    return !indices.empty();
}

static bool appglFlattenArrayElementIndex(
    const appgl::GLProgramResourceEntry& entry,
    const std::vector<GLint>& indices,
    GLint& flatIndex) {
    if (indices.empty()) {
        flatIndex = 0;
        return true;
    }
    if (entry.arrayDimensions.empty()) {
        if (indices.size() != 1) return false;
        if (indices[0] < 0 || indices[0] >= entry.arraySize) return false;
        flatIndex = indices[0];
        return true;
    }
    if (indices.size() != entry.arrayDimensions.size()) return false;
    GLint flat = 0;
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const GLint dim = entry.arrayDimensions[i];
        if (dim <= 0 || indices[i] < 0 || indices[i] >= dim) return false;
        flat = flat * dim + indices[i];
    }
    if (flat < 0 || flat >= entry.arraySize) return false;
    flatIndex = flat;
    return true;
}

static GLint appglSubroutineUniformLocationCount(
    const std::vector<appgl::GLProgramResourceEntry>& uniforms) {
    GLint maxLocation = 0;
    for (const auto& entry : uniforms) {
        if (entry.location < 0) continue;
        const GLint count = std::max<GLint>(1, entry.arraySize);
        maxLocation = std::max(maxLocation, entry.location + count);
    }
    return maxLocation;
}

static int appglSubroutineStageIndex(GLenum shadertype) {
    switch (shadertype) {
        case GL_VERTEX_SHADER:          return 0;
        case GL_TESS_CONTROL_SHADER:    return 1;
        case GL_TESS_EVALUATION_SHADER: return 2;
        case GL_GEOMETRY_SHADER:        return 3;
        case GL_FRAGMENT_SHADER:        return 4;
        case GL_COMPUTE_SHADER:         return 5;
        // GL_EXT_mesh_shader adds the two shader types to table 7.1, which
        // the subroutine commands take; while the stages are not available
        // they stay unknown types (INVALID_ENUM, GL 4.6 section 7.10).
        case GL_TASK_SHADER_EXT:
        case GL_MESH_SHADER_EXT: {
            GLContext* context = Runtime::shared().currentContext();
            if (context == nullptr ||
                !context->capabilities().meshShaderStagesAvailable()) {
                return -1;
            }
            return shadertype == GL_TASK_SHADER_EXT ? 6 : 7;
        }
        default:                        return -1;
    }
}

static bool appglProgramHasShaderStage(GLContext* ctx,
                                       const appgl::GLProgramObject& prog,
                                       GLenum shadertype) {
    GLbitfield stageBit = 0;
    switch (shadertype) {
        case GL_VERTEX_SHADER:          stageBit = GL_VERTEX_SHADER_BIT; break;
        case GL_TESS_CONTROL_SHADER:    stageBit = GL_TESS_CONTROL_SHADER_BIT; break;
        case GL_TESS_EVALUATION_SHADER: stageBit = GL_TESS_EVALUATION_SHADER_BIT; break;
        case GL_GEOMETRY_SHADER:        stageBit = GL_GEOMETRY_SHADER_BIT; break;
        case GL_FRAGMENT_SHADER:        stageBit = GL_FRAGMENT_SHADER_BIT; break;
        case GL_COMPUTE_SHADER:         stageBit = GL_COMPUTE_SHADER_BIT; break;
        case GL_TASK_SHADER_EXT:        stageBit = GL_TASK_SHADER_BIT_EXT; break;
        case GL_MESH_SHADER_EXT:        stageBit = GL_MESH_SHADER_BIT_EXT; break;
        default:                        stageBit = 0; break;
    }
    if (stageBit != 0 && (prog.linkedStageBits & stageBit) != 0) {
        return true;
    }
    if (ctx == nullptr) return false;
    for (GLuint shaderId : prog.attachedShaders) {
        const auto* shader = ctx->objects().shaders().get(shaderId);
        if (shader != nullptr && shader->stage == shadertype) {
            return true;
        }
    }
    return false;
}

static bool appglIsActiveSubroutineIndex(
    const std::vector<appgl::GLProgramResourceEntry>& subs,
    GLuint index) {
    for (std::size_t i = 0; i < subs.size(); ++i) {
        const GLint publicIndex =
            subs[i].subroutineIndex >= 0 ? subs[i].subroutineIndex : static_cast<GLint>(i);
        if (publicIndex >= 0 && static_cast<GLuint>(publicIndex) == index) {
            return true;
        }
    }
    return false;
}

static void appglCopyGLName(const std::string& source,
                            GLsizei bufSize,
                            GLsizei* length,
                            GLchar* name) {
    if (length) *length = 0;
    if (name == nullptr || bufSize <= 0) {
        return;
    }
    const std::size_t copied =
        std::min<std::size_t>(source.size(), static_cast<std::size_t>(bufSize - 1));
    if (copied > 0) {
        std::memcpy(name, source.c_str(), copied);
    }
    name[copied] = '\0';
    if (length) *length = static_cast<GLsizei>(copied);
}

static std::string appglSubroutineDispatchKey(
    const std::string& baseName,
    GLint element,
    GLint elementCount) {
    if (elementCount <= 1) return baseName;
    return baseName + "_" + std::to_string(element);
}

static void appglResetProgramSubroutineSelections(GLProgramObject& programObject,
                                                  bool markDirty) {
    bool hasSubroutineUniformState = false;
    for (int stage = 0; stage < GLProgramObject::kSubroutineStageCount; ++stage) {
        const auto& uniforms = programObject.resourceSubroutineUniforms[stage];
        hasSubroutineUniformState =
            hasSubroutineUniformState || !uniforms.empty();
        const GLint activeLocations =
            appglSubroutineUniformLocationCount(uniforms);
        auto& selections = programObject.currentSubroutineSelections[stage];
        selections.assign(static_cast<std::size_t>(activeLocations), 0u);
        for (const auto& uniform : uniforms) {
            if (uniform.location < 0) continue;
            const GLuint defaultSelection = uniform.activeVariables.empty()
                ? 0u
                : static_cast<GLuint>(uniform.activeVariables.front());
            const GLint elemCount = std::max<GLint>(1, uniform.arraySize);
            const std::string baseName =
                appglStripBracketZeroSuffix(uniform.name);
            for (GLint elem = 0; elem < elemCount; ++elem) {
                const GLint loc = uniform.location + elem;
                if (loc >= 0 && loc < activeLocations) {
                    selections[static_cast<std::size_t>(loc)] = defaultSelection;
                }
                const std::string key =
                    appglSubroutineDispatchKey(baseName, elem, elemCount);
                const auto dispatchLoc =
                    programObject.subroutineDispatchUniformLocations.find(key);
                if (dispatchLoc == programObject.subroutineDispatchUniformLocations.end()) {
                    continue;
                }
                auto valueIt = programObject.uniformValues.find(dispatchLoc->second);
                if (valueIt == programObject.uniformValues.end()) continue;
                valueIt->second.type = GL_UNSIGNED_INT;
                valueIt->second.arraySize = 1;
                valueIt->second.uints.assign(1, 0u);
            }
        }
    }
    programObject.subroutineSelectionsDirty = markDirty;
    if (markDirty && hasSubroutineUniformState) {
        programObject.markUniformsDirty();
    }
}

static void appglResetPipelineSubroutineSelections(GLContext* ctx,
                                                   const GLProgramPipelineObject& ppo) {
    if (ctx == nullptr) return;
    const GLuint programs[] = {
        ppo.vertexProgram,
        ppo.tessControlProgram,
        ppo.tessEvalProgram,
        ppo.geometryProgram,
        ppo.fragmentProgram,
        ppo.computeProgram,
        ppo.taskProgram,
        ppo.meshProgram,
    };
    std::unordered_set<GLuint> seen;
    for (GLuint name : programs) {
        if (name == 0 || !seen.insert(name).second) continue;
        if (auto* prog = ctx->objects().programs().get(name)) {
            if (prog->linked) {
                appglResetProgramSubroutineSelections(*prog, true);
            }
        }
    }
}

static GLuint appglPipelineProgramForStage(
    const GLProgramPipelineObject& ppo,
    GLenum shadertype) {
    switch (shadertype) {
        case GL_VERTEX_SHADER:          return ppo.vertexProgram;
        case GL_TESS_CONTROL_SHADER:    return ppo.tessControlProgram;
        case GL_TESS_EVALUATION_SHADER: return ppo.tessEvalProgram;
        case GL_GEOMETRY_SHADER:        return ppo.geometryProgram;
        case GL_FRAGMENT_SHADER:        return ppo.fragmentProgram;
        case GL_COMPUTE_SHADER:         return ppo.computeProgram;
        case GL_TASK_SHADER_EXT:        return ppo.taskProgram;
        case GL_MESH_SHADER_EXT:        return ppo.meshProgram;
        default:                        return 0;
    }
}

static GLProgramObject* appglCurrentSubroutineProgram(
    GLContext* ctx,
    GLenum shadertype,
    const char* apiName) {
    if (ctx == nullptr) return nullptr;
    const GLuint currentProgram = ctx->state().currentProgram();
    if (currentProgram != 0) {
        auto* prog = ctx->objects().programs().get(currentProgram);
        if (prog == nullptr || !prog->linked) {
            recordValidationError(ctx, apiName, GL_INVALID_OPERATION,
                                  "no linked program currently bound");
            return nullptr;
        }
        if (!appglProgramHasShaderStage(ctx, *prog, shadertype)) {
            recordValidationError(ctx, apiName, GL_INVALID_OPERATION,
                                  "program has no active shader for stage");
            return nullptr;
        }
        return prog;
    }

    const GLuint pipelineName = ctx->state().currentProgramPipeline();
    if (pipelineName == 0) {
        recordValidationError(ctx, apiName, GL_INVALID_OPERATION,
                              "no linked program currently bound");
        return nullptr;
    }
    const auto* ppo = ctx->objects().programPipelines().get(pipelineName);
    const GLuint stageProgram =
        ppo != nullptr ? appglPipelineProgramForStage(*ppo, shadertype) : 0;
    auto* prog = stageProgram != 0
        ? ctx->objects().programs().get(stageProgram)
        : nullptr;
    if (prog == nullptr || !prog->linked) {
        recordValidationError(ctx, apiName, GL_INVALID_OPERATION,
                              "program pipeline has no linked program for stage");
        return nullptr;
    }
    if (!appglProgramHasShaderStage(ctx, *prog, shadertype)) {
        recordValidationError(ctx, apiName, GL_INVALID_OPERATION,
                              "program has no active shader for stage");
        return nullptr;
    }
    return prog;
}

GLint APIENTRY glGetSubroutineUniformLocation(GLuint program, GLenum shadertype, const GLchar* name) {
    auto* ctx = requireCurrentContext("glGetSubroutineUniformLocation");
    if (!ctx) return -1;
    if (name == nullptr) return -1;
    auto* prog = ctx->objects().programs().get(program);
    if (prog == nullptr) {
        recordValidationError(ctx, "glGetSubroutineUniformLocation",
            GL_INVALID_VALUE, "program is not a program object");
        return -1;
    }
    if (!prog->linked) {
        recordValidationError(ctx, "glGetSubroutineUniformLocation",
            GL_INVALID_OPERATION, "program is not linked");
        return -1;
    }
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetSubroutineUniformLocation",
            GL_INVALID_ENUM, "invalid shader type");
        return -1;
    }
    const std::string lookup = name;
    for (const auto& entry : prog->resourceSubroutineUniforms[si]) {
        if (entry.name == lookup) return entry.location;
    }
    std::string baseName;
    std::vector<GLint> indices;
    if (appglParseArrayElementLookup(lookup, baseName, indices) && !indices.empty()) {
        GLint flatIndex = 0;
        for (const auto& entry : prog->resourceSubroutineUniforms[si]) {
            if (appglStripBracketZeroSuffix(entry.name) == baseName &&
                entry.location >= 0 &&
                appglFlattenArrayElementIndex(entry, indices, flatIndex)) {
                return entry.location + flatIndex;
            }
        }
    }
    // Array subroutine uniforms are stored with a "[0]" suffix. Bare
    // name → suffixed lookup.
    for (const auto& entry : prog->resourceSubroutineUniforms[si]) {
        if (entry.name == lookup + "[0]") return entry.location;
    }
    markProgramFunction(FunctionId::glGetSubroutineUniformLocation, "Subroutine uniform location via GL 4.0 program-resource tables.");
    Runtime::shared().recordBootstrapTrace("glGetSubroutineUniformLocation(program=" + std::to_string(program) + ", name=" + std::string(name) + ") -> -1 (not found)");
    return -1;
}

GLuint APIENTRY glGetSubroutineIndex(GLuint program, GLenum shadertype, const GLchar* name) {
    auto* ctx = requireCurrentContext("glGetSubroutineIndex");
    if (!ctx) return GL_INVALID_INDEX;
    if (name == nullptr) return GL_INVALID_INDEX;
    auto* prog = ctx->objects().programs().get(program);
    if (prog == nullptr) {
        recordValidationError(ctx, "glGetSubroutineIndex",
            GL_INVALID_VALUE, "program is not a program object");
        return GL_INVALID_INDEX;
    }
    if (!prog->linked) {
        recordValidationError(ctx, "glGetSubroutineIndex",
            GL_INVALID_OPERATION, "program is not linked");
        return GL_INVALID_INDEX;
    }
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetSubroutineIndex",
            GL_INVALID_ENUM, "invalid shader type");
        return GL_INVALID_INDEX;
    }
    const std::string lookup = name;
    const auto& subs = prog->resourceSubroutines[si];
    for (std::size_t i = 0; i < subs.size(); ++i) {
        if (subs[i].name == lookup) {
            return static_cast<GLuint>(
                subs[i].subroutineIndex >= 0 ? subs[i].subroutineIndex : static_cast<GLint>(i));
        }
    }
    markProgramFunction(FunctionId::glGetSubroutineIndex, "Subroutine index via GL 4.0 program-resource tables.");
    Runtime::shared().recordBootstrapTrace("glGetSubroutineIndex(program=" + std::to_string(program) + ", name=" + std::string(name) + ") -> GL_INVALID_INDEX (not found)");
    return GL_INVALID_INDEX;
}

void APIENTRY glGetActiveSubroutineUniformiv(GLuint program, GLenum shadertype, GLuint index, GLenum pname, GLint* values) {
    auto* ctx = requireCurrentContext("glGetActiveSubroutineUniformiv");
    if (!ctx) return;
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformiv",
            GL_INVALID_ENUM, "invalid shader type");
        return;
    }
    switch (pname) {
        case GL_NUM_COMPATIBLE_SUBROUTINES:
        case GL_COMPATIBLE_SUBROUTINES:
        case GL_UNIFORM_SIZE:
        case GL_UNIFORM_NAME_LENGTH:
            break;
        default:
            recordValidationError(ctx, "glGetActiveSubroutineUniformiv",
                GL_INVALID_ENUM, "invalid pname");
            return;
    }
    auto* prog = ctx->objects().programs().get(program);
    if (prog == nullptr) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformiv",
            GL_INVALID_VALUE, "program is not a program object");
        return;
    }
    if (!prog->linked) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformiv",
            GL_INVALID_OPERATION, "program is not linked");
        return;
    }
    const auto& unis = prog->resourceSubroutineUniforms[si];
    if (index >= unis.size()) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformiv",
            GL_INVALID_VALUE, "subroutine uniform index out of range");
        return;
    }
    if (values == nullptr) {
        return;
    }
    const auto& entry = unis[static_cast<std::size_t>(index)];
    switch (pname) {
        case GL_NUM_COMPATIBLE_SUBROUTINES:
            *values = static_cast<GLint>(entry.activeVariables.size());
            break;
        case GL_COMPATIBLE_SUBROUTINES:
            for (std::size_t i = 0; i < entry.activeVariables.size(); ++i) {
                values[i] = entry.activeVariables[i];
            }
            break;
        case GL_UNIFORM_SIZE:
            *values = std::max<GLint>(1, entry.arraySize);
            break;
        case GL_UNIFORM_NAME_LENGTH:
            *values = static_cast<GLint>(entry.name.size() + 1);
            break;
        default:
            break;
    }
    markProgramFunction(FunctionId::glGetActiveSubroutineUniformiv, "Active subroutine uniform query via program-resource tables.");
    Runtime::shared().recordBootstrapTrace("glGetActiveSubroutineUniformiv(program=" + std::to_string(program) + ", index=" + std::to_string(index) + ")");
}

void APIENTRY glGetActiveSubroutineUniformName(GLuint program, GLenum shadertype, GLuint index, GLsizei bufsize, GLsizei* length, GLchar* name) {
    auto* ctx = requireCurrentContext("glGetActiveSubroutineUniformName");
    if (!ctx) return;
    if (length) *length = 0;
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformName",
            GL_INVALID_ENUM, "invalid shader type");
        return;
    }
    if (bufsize < 0) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformName",
            GL_INVALID_VALUE, "negative buffer size");
        return;
    }
    auto* prog = ctx->objects().programs().get(program);
    if (prog == nullptr) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformName",
            GL_INVALID_VALUE, "program is not a program object");
        return;
    }
    if (!prog->linked) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformName",
            GL_INVALID_OPERATION, "program is not linked");
        return;
    }
    const auto& unis = prog->resourceSubroutineUniforms[si];
    if (index >= unis.size()) {
        recordValidationError(ctx, "glGetActiveSubroutineUniformName",
            GL_INVALID_VALUE, "subroutine uniform index out of range");
        return;
    }
    appglCopyGLName(unis[static_cast<std::size_t>(index)].name, bufsize, length, name);
    markProgramFunction(FunctionId::glGetActiveSubroutineUniformName, "Active subroutine uniform name via program-resource tables.");
}

void APIENTRY glGetActiveSubroutineName(GLuint program, GLenum shadertype, GLuint index, GLsizei bufsize, GLsizei* length, GLchar* name) {
    auto* ctx = requireCurrentContext("glGetActiveSubroutineName");
    if (!ctx) return;
    if (length) *length = 0;
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetActiveSubroutineName",
            GL_INVALID_ENUM, "invalid shader type");
        return;
    }
    if (bufsize < 0) {
        recordValidationError(ctx, "glGetActiveSubroutineName",
            GL_INVALID_VALUE, "negative buffer size");
        return;
    }
    auto* prog = ctx->objects().programs().get(program);
    if (prog == nullptr) {
        recordValidationError(ctx, "glGetActiveSubroutineName",
            GL_INVALID_VALUE, "program is not a program object");
        return;
    }
    if (!prog->linked) {
        recordValidationError(ctx, "glGetActiveSubroutineName",
            GL_INVALID_OPERATION, "program is not linked");
        return;
    }
    const auto& subs = prog->resourceSubroutines[si];
    if (index >= subs.size()) {
        recordValidationError(ctx, "glGetActiveSubroutineName",
            GL_INVALID_VALUE, "subroutine index out of range");
        return;
    }
    appglCopyGLName(subs[static_cast<std::size_t>(index)].name, bufsize, length, name);
    markProgramFunction(FunctionId::glGetActiveSubroutineName, "Active subroutine name via program-resource tables.");
}

// Sprint 17 Day 3 (CKPT238) [Track 3A — shape-agnostic foundational]:
// glUniformSubroutinesuiv now state-tracks the current subroutine
// selections per stage on the bound program. Per GL 4.6 §7.9, the
// call sets ALL subroutine-uniform selections for one shader stage at
// once — `indices[location]` maps the subroutine uniform AT LOCATION
// to the subroutine AT INDEX value. Pipeline plumbing (consumer of
// `subroutineSelectionsDirty`) lands as Sub-task 3A.4 once SPIRV-TW
// shape decision (table-lookup vs specialization-constant) is
// finalised. This stage of the work is shape-agnostic — both shapes
// require the state-tracking scaffolding.
void APIENTRY glUniformSubroutinesuiv(GLenum shadertype, GLsizei count, const GLuint* indices) {
    auto* ctx = requireCurrentContext("glUniformSubroutinesuiv");
    if (!ctx) return;

    // GL 4.6 compatibility section 21.4: UniformSubroutinesuiv is placed in
    // a display list under construction (section 21.4.1 does not name it
    // among the commands a list executes at once), and a pointer argument
    // is read when the command is placed: the list keeps its own copy of
    // the indices. The replay runs this entry point, which checks the count
    // and the indices against the program in use then. A count above the
    // location limit keeps no copy; the replay refuses it by its count.
    {
        std::vector<GLuint> captured;
        GLint maxLocations = 0;
        ctx->capabilities().queryInteger(
            GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS, &maxLocations);
        if (indices != nullptr && count > 0 && count <= maxLocations) {
            captured.assign(indices, indices + count);
        }
        if (ctx->recordDisplayListCallback(
                [shadertype, count, captured](GLContext&) {
                    glUniformSubroutinesuiv(
                        shadertype, count,
                        captured.empty() ? nullptr : captured.data());
                })) {
            return;
        }
    }

    // Stage validation — GL 4.6 §7.9 specifies one of the 6 valid
    // shader-stage enums; anything else is GL_INVALID_ENUM.
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glUniformSubroutinesuiv",
            GL_INVALID_ENUM, "invalid shader type");
        return;
    }

    GLProgramObject* prog =
        appglCurrentSubroutineProgram(ctx, shadertype, "glUniformSubroutinesuiv");
    if (prog == nullptr) return;

    // Spec: count must equal GL_ACTIVE_SUBROUTINE_UNIFORM_LOCATIONS,
    // which is the active location span. Explicit locations can create
    // holes, so this is max(location + arraySize), not the number of
    // resource entries.
    const auto& unis = prog->resourceSubroutineUniforms[si];
    const GLint activeLocations = appglSubroutineUniformLocationCount(unis);
    if (count < 0 || count != activeLocations) {
        recordValidationError(ctx, "glUniformSubroutinesuiv",
            GL_INVALID_VALUE,
            "count does not match active subroutine uniform locations");
        return;
    }
    if (count > 0 && indices == nullptr) {
        recordValidationError(ctx, "glUniformSubroutinesuiv",
            GL_INVALID_VALUE, "indices array is null");
        return;
    }

    // Update selections by public location and validate each selected
    // public subroutine index against the uniform's compatible list.
    auto& selections = prog->currentSubroutineSelections[si];
    selections.assign(static_cast<std::size_t>(activeLocations), 0u);
    const auto& subs = prog->resourceSubroutines[si];
    for (const auto& u : unis) {
        if (u.location < 0) continue;
        const GLint elemCount = std::max<GLint>(1, u.arraySize);
        for (GLint elem = 0; elem < elemCount; ++elem) {
            const GLint loc = u.location + elem;
            if (loc < 0 || loc >= activeLocations) {
                recordValidationError(ctx, "glUniformSubroutinesuiv",
                    GL_INVALID_VALUE, "subroutine uniform location out of range");
                return;
            }
            const GLuint selected = indices[loc];
            const auto& compatibles = u.activeVariables;
            const bool found = std::find(
                compatibles.begin(), compatibles.end(), static_cast<GLint>(selected)) != compatibles.end();
            if (!found) {
                if (appglIsActiveSubroutineIndex(subs, selected)) {
                    recordValidationError(ctx, "glUniformSubroutinesuiv",
                        GL_INVALID_OPERATION,
                        "subroutine index is not compatible with uniform");
                } else {
                    recordValidationError(ctx, "glUniformSubroutinesuiv",
                        GL_INVALID_VALUE, "subroutine index is not active");
                }
                return;
            }
            selections[static_cast<std::size_t>(loc)] = selected;
        }
    }
    prog->subroutineSelectionsDirty = true;

    // Sprint 17 Day 7+ Bank-Group-C: push selection into the synthetic
    // dispatch uniform `__appgl_sub_<UNI>` so the inline if-else chain
    // emitted at call sites by `rewriteSubroutinesForSpirv` branches
    // to the requested impl. The synthetic uniform's GL location was
    // recorded in `subroutineDispatchUniformLocations[uniName]` at
    // link time by `processSubroutineDispatchUniforms`.
    //
    // Index translation: `indices[i]` is a GLOBAL stage subroutine
    // index (position in `resourceSubroutines[stage]`); the dispatch
    // chain branches on TYPE-LOCAL impl position. Translate via the
    // subroutine uniform's `activeVariables` (compatible subroutines
    // listed in declaration order; matches the chain's branch order).
    for (const auto& u : unis) {
        if (u.location < 0) continue;
        const std::string baseName = appglStripBracketZeroSuffix(u.name);
        const GLint elemCount = std::max<GLint>(1, u.arraySize);
        for (GLint elem = 0; elem < elemCount; ++elem) {
            const GLint loc = u.location + elem;
            if (loc < 0 || loc >= activeLocations) continue;
            const std::string key = appglSubroutineDispatchKey(baseName, elem, elemCount);
            auto locIt = prog->subroutineDispatchUniformLocations.find(key);
            if (locIt == prog->subroutineDispatchUniformLocations.end()) {
                continue;
            }
            const auto& compatibles = u.activeVariables;
            const GLint selected = static_cast<GLint>(selections[static_cast<std::size_t>(loc)]);
            std::size_t typeLocal = 0;
            bool found = false;
            for (std::size_t k = 0; k < compatibles.size(); ++k) {
                if (compatibles[k] == selected) {
                    typeLocal = k;
                    found = true;
                    break;
                }
            }
            if (!found) continue;
            auto valIt = prog->uniformValues.find(locIt->second);
            if (valIt == prog->uniformValues.end()) continue;
            if (valIt->second.uints.empty()) {
                valIt->second.uints.assign(1, 0u);
            }
            valIt->second.uints[0] = static_cast<GLuint>(typeLocal);
        }
    }
    if (activeLocations > 0) {
        prog->markUniformsDirty();
    }

    markProgramFunction(FunctionId::glUniformSubroutinesuiv,
        "Subroutine selection state-tracked + synthetic dispatch uniform pushed.");
    Runtime::shared().recordBootstrapTrace(
        "glUniformSubroutinesuiv(shadertype=" + std::to_string(shadertype) +
        ", count=" + std::to_string(count) + ")");
}

// Sprint 17 Day 3 (CKPT238) [Track 3A — shape-agnostic foundational]:
// reads from currentSubroutineSelections[stage] populated by
// glUniformSubroutinesuiv. Returns 0 when no selection has been made
// yet OR the location is out of range (graceful degradation; spec
// says GL_INVALID_VALUE for OOR location, which we now report).
void APIENTRY glGetUniformSubroutineuiv(GLenum shadertype, GLint location, GLuint* params) {
    auto* ctx = requireCurrentContext("glGetUniformSubroutineuiv");
    if (!ctx) return;

    if (params == nullptr) {
        // No-op rather than error; matches the stub-ish "robustness"
        // pattern of other GL getters when params is null.
        return;
    }

    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetUniformSubroutineuiv",
            GL_INVALID_ENUM, "invalid shader type");
        *params = 0;
        return;
    }

    GLProgramObject* prog =
        appglCurrentSubroutineProgram(ctx, shadertype, "glGetUniformSubroutineuiv");
    if (prog == nullptr) {
        *params = 0;
        return;
    }

    const GLint activeLocations = appglSubroutineUniformLocationCount(
        prog->resourceSubroutineUniforms[si]);
    if (location < 0 || location >= activeLocations) {
        recordValidationError(ctx, "glGetUniformSubroutineuiv",
            GL_INVALID_VALUE, "subroutine uniform location out of range");
        *params = 0;
        return;
    }

    const auto& selections = prog->currentSubroutineSelections[si];
    if (static_cast<std::size_t>(location) < selections.size()) {
        *params = selections[static_cast<std::size_t>(location)];
    } else {
        // Default per GL 4.6 §7.9: "any compatible subroutine
        // implementation"; we default to compatible-subroutine
        // index 0 (also matches what link-time default-init will
        // populate; until then, return 0).
        *params = 0;
    }

    markProgramFunction(FunctionId::glGetUniformSubroutineuiv,
        "Subroutine selection read from state.");
    Runtime::shared().recordBootstrapTrace(
        "glGetUniformSubroutineuiv(shadertype=" + std::to_string(shadertype) +
        ", location=" + std::to_string(location) + ") -> " +
        std::to_string(*params));
}

void APIENTRY glGetProgramStageiv(GLuint program, GLenum shadertype, GLenum pname, GLint* values) {
    auto* ctx = requireCurrentContext("glGetProgramStageiv");
    if (!ctx || !values) return;
    const int si = appglSubroutineStageIndex(shadertype);
    if (si < 0) {
        recordValidationError(ctx, "glGetProgramStageiv", GL_INVALID_ENUM, "invalid shadertype");
        return;
    }
    auto* prog = ctx->objects().programs().get(program);
    const auto& subs = prog ? prog->resourceSubroutines[si]
                            : std::vector<appgl::GLProgramResourceEntry>{};
    const auto& unis = prog ? prog->resourceSubroutineUniforms[si]
                            : std::vector<appgl::GLProgramResourceEntry>{};
    auto maxNameLen = [](const std::vector<appgl::GLProgramResourceEntry>& v) -> GLint {
        GLint m = 0;
        for (const auto& e : v) {
            GLint n = static_cast<GLint>(e.name.size() + 1);
            if (n > m) m = n;
        }
        return m;
    };
    auto totalLocations = [](const std::vector<appgl::GLProgramResourceEntry>& v) -> GLint {
        return appglSubroutineUniformLocationCount(v);
    };
    switch (pname) {
        case GL_ACTIVE_SUBROUTINES:
            *values = static_cast<GLint>(subs.size());
            break;
        case GL_ACTIVE_SUBROUTINE_UNIFORMS:
            *values = static_cast<GLint>(unis.size());
            break;
        case GL_ACTIVE_SUBROUTINE_UNIFORM_LOCATIONS:
            // Array subroutine uniforms each expand to arraySize
            // locations. CTS `uniformSubroutinesuiv` maxes out at
            // this count — still > 0 only when the program declared
            // subroutines. CTS `atomic_counter_buffer` is one caller.
            *values = totalLocations(unis);
            break;
        case GL_ACTIVE_SUBROUTINE_MAX_LENGTH:
            *values = maxNameLen(subs);
            break;
        case GL_ACTIVE_SUBROUTINE_UNIFORM_MAX_LENGTH:
            *values = maxNameLen(unis);
            break;
        default:
            recordValidationError(ctx, "glGetProgramStageiv", GL_INVALID_ENUM, "invalid pname");
            return;
    }
    markProgramFunction(FunctionId::glGetProgramStageiv, "GetProgramStageiv reads GL 4.0 subroutine program-resource tables.");
    Runtime::shared().recordBootstrapTrace("glGetProgramStageiv(program=" + std::to_string(program) + ", pname=" + std::to_string(pname) + ")");
}

// --- GL 4.0: Transform Feedback Objects (Group 4) ---

void APIENTRY glGenTransformFeedbacks(GLsizei n, GLuint* ids) {
    auto* ctx = requireCurrentContext("glGenTransformFeedbacks");
    if (!ctx) return;
    if (n < 0) {
        recordValidationError(ctx, "glGenTransformFeedbacks", GL_INVALID_VALUE, "n < 0");
        return;
    }
    for (GLsizei i = 0; i < n; ++i) {
        ids[i] = ctx->objects().transformFeedbacks().reserveName();
    }
    markStateFunction(FunctionId::glGenTransformFeedbacks, "Transform feedback object name generation.");
    Runtime::shared().recordBootstrapTrace("glGenTransformFeedbacks(n=" + std::to_string(n) + ")");
}

void APIENTRY glDeleteTransformFeedbacks(GLsizei n, const GLuint* ids) {
    auto* ctx = requireCurrentContext("glDeleteTransformFeedbacks");
    if (!ctx) return;
    if (n < 0) {
        recordValidationError(ctx, "glDeleteTransformFeedbacks", GL_INVALID_VALUE, "n < 0");
        return;
    }
    // GL 4.6 §6.1: INVALID_OPERATION if any of the named objects is active.
    if (ctx->isTransformFeedbackActive()) {
        for (GLsizei i = 0; i < n; ++i) {
            if (ids[i] != 0) {
                recordValidationError(ctx, "glDeleteTransformFeedbacks", GL_INVALID_OPERATION,
                                      "cannot delete transform feedback object while transform feedback is active");
                return;
            }
        }
    }
    for (GLsizei i = 0; i < n; ++i) {
        if (ids[i] != 0) {
            if (ids[i] == ctx->boundTransformFeedback()) {
                ctx->setBoundTransformFeedback(0);
                for (std::size_t index = 0;
                     index < GLTransformFeedbackObject::kMaxTfBuffers;
                     ++index) {
                    ctx->state().bindIndexedBuffer(
                        GL_TRANSFORM_FEEDBACK_BUFFER,
                        static_cast<GLuint>(index),
                        0,
                        0,
                        0);
                }
                ctx->state().bindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, 0);
            }
            ctx->objects().transformFeedbacks().erase(ids[i]);
        }
    }
    markStateFunction(FunctionId::glDeleteTransformFeedbacks, "Transform feedback object deletion.");
    Runtime::shared().recordBootstrapTrace("glDeleteTransformFeedbacks(n=" + std::to_string(n) + ")");
}

GLboolean APIENTRY glIsTransformFeedback(GLuint id) {
    auto* ctx = requireCurrentContext("glIsTransformFeedback");
    if (!ctx) return GL_FALSE;
    // GL 4.6 §13.2.3: glIsTransformFeedback returns TRUE only if the
    // name has been both RESERVED (glGenTransformFeedbacks or
    // glCreateTransformFeedbacks) AND INSTANTIATED (first
    // glBindTransformFeedback, or the DSA Create path which
    // instantiates up-front).
    auto* obj = ctx->objects().transformFeedbacks().get(id);
    GLboolean result = (obj != nullptr && obj->instantiated) ? GL_TRUE : GL_FALSE;
    markStateFunction(FunctionId::glIsTransformFeedback, "Transform feedback object existence query.");
    return result;
}

void APIENTRY glBindTransformFeedback(GLenum target, GLuint id) {
    auto* ctx = requireCurrentContext("glBindTransformFeedback");
    if (!ctx) return;
    if (target != GL_TRANSFORM_FEEDBACK) {
        recordValidationError(ctx, "glBindTransformFeedback", GL_INVALID_ENUM, "target must be GL_TRANSFORM_FEEDBACK");
        return;
    }
    // GL 4.6 §6.1.1: INVALID_OPERATION if XFB is active and not paused.
    if (ctx->isTransformFeedbackActive() && !ctx->isTransformFeedbackPaused()) {
        recordValidationError(ctx, "glBindTransformFeedback", GL_INVALID_OPERATION,
                              "cannot bind transform feedback object while transform feedback is active and not paused");
        return;
    }
    if (id != 0) {
        auto* obj = ctx->objects().transformFeedbacks().get(id);
        if (obj == nullptr) {
            recordValidationError(ctx, "glBindTransformFeedback", GL_INVALID_OPERATION, "transform feedback object does not exist");
            return;
        }
        // First bind "instantiates" a glGen-reserved name.
        obj->instantiated = true;
    }
    ctx->setBoundTransformFeedback(id);
    markStateFunction(FunctionId::glBindTransformFeedback, "Transform feedback object binding (state-tracked).");
    Runtime::shared().recordBootstrapTrace("glBindTransformFeedback(target=GL_TRANSFORM_FEEDBACK, id=" + std::to_string(id) + ")");
}

void APIENTRY glPauseTransformFeedback(void) {
    auto* ctx = requireCurrentContext("glPauseTransformFeedback");
    if (!ctx) return;
    // GL 4.6 §13.3: INVALID_OPERATION if XFB is not active or already paused.
    if (!ctx->isTransformFeedbackActive() || ctx->isTransformFeedbackPaused()) {
        recordValidationError(ctx, "glPauseTransformFeedback", GL_INVALID_OPERATION,
                              "transform feedback is not active or is already paused");
        return;
    }
    ctx->setTransformFeedbackPaused(true);
    markStateFunction(FunctionId::glPauseTransformFeedback, "PauseTransformFeedback (state-tracked).");
    Runtime::shared().recordBootstrapTrace("glPauseTransformFeedback()");
}

void APIENTRY glResumeTransformFeedback(void) {
    auto* ctx = requireCurrentContext("glResumeTransformFeedback");
    if (!ctx) return;
    // GL 4.6 §13.3: INVALID_OPERATION if XFB is not active or not paused.
    if (!ctx->isTransformFeedbackActive() || !ctx->isTransformFeedbackPaused()) {
        recordValidationError(ctx, "glResumeTransformFeedback", GL_INVALID_OPERATION,
                              "transform feedback is not active or not paused");
        return;
    }
    ctx->setTransformFeedbackPaused(false);
    markStateFunction(FunctionId::glResumeTransformFeedback, "ResumeTransformFeedback (state-tracked).");
    Runtime::shared().recordBootstrapTrace("glResumeTransformFeedback()");
}

void APIENTRY glDrawTransformFeedback(GLenum mode, GLuint id) {
    auto* ctx = requireCurrentContext("glDrawTransformFeedback");
    if (!ctx) return;
    // GL 4.6 §10.5: INVALID_VALUE if id is not the name of a transform
    // feedback object. CKPT101: use the same instantiation check as
    // glIsTransformFeedback (obj != nullptr && obj->instantiated).
    // Reserved-but-never-bound names should also fail this check —
    // CTS api_errors_test iterates `while (isTransformFeedback(id)) ++id`
    // until isTransformFeedback returns false, then expects
    // drawTransformFeedback(id) to raise INVALID_VALUE. With the prior
    // weaker `contains(id)` check, reserved-but-not-instantiated names
    // wrongly fell through to the hasCompleted INVALID_OPERATION path.
    auto* tfObj = (id != 0) ? ctx->objects().transformFeedbacks().get(id) : nullptr;
    if (id != 0 && (tfObj == nullptr || !tfObj->instantiated)) {
        recordValidationError(ctx, "glDrawTransformFeedback", GL_INVALID_VALUE,
                              "id is not a valid transform feedback object");
        return;
    }
    // GL 4.6 §10.5: INVALID_OPERATION if EndTransformFeedback was never called
    // for the object.
    if (tfObj && !tfObj->hasCompleted) {
        recordValidationError(ctx, "glDrawTransformFeedback", GL_INVALID_OPERATION,
                              "EndTransformFeedback has never been called for this object");
        return;
    }
    // Sprint 18 Bank D-2/G Mechanism 3: keep the non-instanced entry
    // on the DrawArrays-equivalent helper. The public Instanced entry
    // remains on drawTransformFeedbackInstanced / drawArraysInstanced.
    if (!ctx->drawTransformFeedback(mode, id)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawTransformFeedback, "DrawTransformFeedback delegates to non-instanced helper.");
    Runtime::shared().recordBootstrapTrace("glDrawTransformFeedback(mode=" + std::to_string(mode) + ", id=" + std::to_string(id) + ")");
}

void APIENTRY glDrawTransformFeedbackStream(GLenum mode, GLuint id, GLuint stream) {
    auto* ctx = requireCurrentContext("glDrawTransformFeedbackStream");
    if (!ctx) return;
    if (!isValidDrawMode(mode)) {
        recordValidationError(ctx, "glDrawTransformFeedbackStream", GL_INVALID_ENUM,
                              "mode is not a recognized primitive type");
        return;
    }
    // GL 4.6 §10.5: INVALID_VALUE if stream >= GL_MAX_VERTEX_STREAMS.
    if (stream >= 4) {
        recordValidationError(ctx, "glDrawTransformFeedbackStream", GL_INVALID_VALUE,
                              "stream exceeds GL_MAX_VERTEX_STREAMS");
        return;
    }
    // Sprint 18 Bank D-2/G transform_feedback: retire the zero-primitive
    // stub by mirroring the StreamInstanced validation/delegation shape.
    // CTS draw_xfb_stream_test captures GS stream 0 and stream 1, then
    // calls this non-instanced entry point; the existing
    // drawTransformFeedbackStreamInstanced path is the sister-pattern
    // that already consumes per-stream completed counts.
    {
        auto* tfObjValid = (id != 0) ? ctx->objects().transformFeedbacks().get(id) : nullptr;
        if (id != 0 && (tfObjValid == nullptr || !tfObjValid->instantiated)) {
            recordValidationError(ctx, "glDrawTransformFeedbackStream", GL_INVALID_VALUE,
                                  "id is not a valid transform feedback object");
            return;
        }
    }
    {
        const GLuint progName = ctx->state().currentProgram();
        if (progName != 0) {
            auto* prog = ctx->objects().programs().get(progName);
            if (prog && prog->gsPresent) {
                auto compat = [](GLenum gsTopo, GLenum drawMode) -> bool {
                    switch (gsTopo) {
                        case GL_POINTS:           return drawMode == GL_POINTS;
                        case GL_LINE_STRIP:       return drawMode == GL_LINES || drawMode == GL_LINE_STRIP || drawMode == GL_LINE_LOOP;
                        case GL_TRIANGLE_STRIP:   return drawMode == GL_TRIANGLES || drawMode == GL_TRIANGLE_STRIP || drawMode == GL_TRIANGLE_FAN;
                        default:                  return true;
                    }
                };
                if (!compat(prog->gsOutputTopology, mode)) {
                    recordValidationError(ctx, "glDrawTransformFeedbackStream", GL_INVALID_OPERATION,
                                          "draw mode incompatible with active geometry shader output topology");
                    return;
                }
            }
            if (prog && prog->hasTessellation && mode != GL_PATCHES) {
                recordValidationError(ctx, "glDrawTransformFeedbackStream", GL_INVALID_OPERATION,
                                      "draw mode must be GL_PATCHES when tessellation is active");
                return;
            }
        }
    }
    auto* tfObj = ctx->objects().transformFeedbacks().get(id);
    if (tfObj && !tfObj->hasCompleted) {
        recordValidationError(ctx, "glDrawTransformFeedbackStream", GL_INVALID_OPERATION,
                              "EndTransformFeedback has never been called for this object");
        return;
    }
    if (!ctx->drawTransformFeedbackStream(mode, id, stream)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawTransformFeedbackStream, "DrawTransformFeedbackStream delegates to non-instanced stream helper.");
    Runtime::shared().recordBootstrapTrace("glDrawTransformFeedbackStream(mode=" + std::to_string(mode) + ", id=" + std::to_string(id) + ", stream=" + std::to_string(stream) + ")");
}

// --- GL 4.0: Indirect Drawing (Group 6) ---

void APIENTRY glDrawArraysIndirect(GLenum mode, const void* indirect) {
    auto* ctx = requireCurrentContext("glDrawArraysIndirect");
    if (!ctx) return;
    if (!isValidDrawMode(mode)) {
        recordValidationError(ctx, "glDrawArraysIndirect", GL_INVALID_ENUM, "mode is not a recognized primitive type");
        return;
    }
    // Core profile: drawing with default VAO (0) is INVALID_OPERATION.
    if (ctx->getBoundVertexArray() == 0) {
        recordValidationError(ctx, "glDrawArraysIndirect", GL_INVALID_OPERATION, "no VAO bound (default VAO 0 in core profile)");
        return;
    }
    // Offset into indirect buffer must be 4-byte aligned.
    if (reinterpret_cast<uintptr_t>(indirect) % 4 != 0) {
        recordValidationError(ctx, "glDrawArraysIndirect", GL_INVALID_VALUE, "indirect offset not aligned to 4 bytes");
        return;
    }
    const bool ok = ctx->multiDrawArraysIndirect(mode, indirect, 1, 0);
    if (!ok) {
        return;
    }
    markDrawFunction(FunctionId::glDrawArraysIndirect, "DrawArraysIndirect delegated to guarded single-command MDI path.");
    Runtime::shared().recordBootstrapTrace(
        "glDrawArraysIndirect(mode=" + std::to_string(mode) + ")");
}

void APIENTRY glDrawElementsIndirect(GLenum mode, GLenum type, const void* indirect) {
    auto* ctx = requireCurrentContext("glDrawElementsIndirect");
    if (!ctx) return;
    if (!isValidDrawMode(mode)) {
        recordValidationError(ctx, "glDrawElementsIndirect", GL_INVALID_ENUM, "mode is not a recognized primitive type");
        return;
    }
    if (!isValidDrawElementsType(type)) {
        recordValidationError(ctx, "glDrawElementsIndirect", GL_INVALID_ENUM, "type must be UNSIGNED_BYTE/SHORT/INT");
        return;
    }
    // Core profile: drawing with default VAO (0) is INVALID_OPERATION.
    if (ctx->getBoundVertexArray() == 0) {
        recordValidationError(ctx, "glDrawElementsIndirect", GL_INVALID_OPERATION, "no VAO bound (default VAO 0 in core profile)");
        return;
    }
    // Offset into indirect buffer must be 4-byte aligned.
    if (reinterpret_cast<uintptr_t>(indirect) % 4 != 0) {
        recordValidationError(ctx, "glDrawElementsIndirect", GL_INVALID_VALUE, "indirect offset not aligned to 4 bytes");
        return;
    }
    const bool ok = ctx->multiDrawElementsIndirect(mode, type, indirect, 1, 0);
    if (!ok) {
        return;
    }
    markDrawFunction(FunctionId::glDrawElementsIndirect, "DrawElementsIndirect delegated to guarded single-command MDI path.");
    Runtime::shared().recordBootstrapTrace(
        "glDrawElementsIndirect(mode=" + std::to_string(mode)
        + ", type=" + std::to_string(type) + ")");
}

// --- GL 4.2: Memory Barriers ---

void APIENTRY glMemoryBarrier(GLbitfield barriers) {
    auto* ctx = requireCurrentContext("glMemoryBarrier");
    if (!ctx) return;
    if (!ctx->memoryBarrier(barriers)) {
        return;
    }
    markStateFunction(FunctionId::glMemoryBarrier, "MemoryBarrier validated no-op (Metal handles ordering implicitly).");
    Runtime::shared().recordBootstrapTrace("glMemoryBarrier(barriers=0x" + std::to_string(barriers) + ")");
}

// --- GL 4.3: Compute Shaders ---

void APIENTRY glDispatchCompute(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z) {
    auto* ctx = requireCurrentContext("glDispatchCompute");
    if (!ctx) return;
    if (!ctx->dispatchCompute(num_groups_x, num_groups_y, num_groups_z)) {
        return;
    }
    markStateFunction(FunctionId::glDispatchCompute, "DispatchCompute stub (validated, compute pipeline not yet wired).");
    Runtime::shared().recordBootstrapTrace(
        "glDispatchCompute(x=" + std::to_string(num_groups_x)
        + ", y=" + std::to_string(num_groups_y)
        + ", z=" + std::to_string(num_groups_z) + ")"
    );
}

void APIENTRY glDispatchComputeIndirect(GLintptr indirect) {
    auto* ctx = requireCurrentContext("glDispatchComputeIndirect");
    if (!ctx) return;
    if (!ctx->dispatchComputeIndirect(indirect)) {
        return;
    }
    markStateFunction(FunctionId::glDispatchComputeIndirect, "DispatchComputeIndirect stub (validated, compute pipeline not yet wired).");
    Runtime::shared().recordBootstrapTrace(
        "glDispatchComputeIndirect(indirect=" + std::to_string(indirect) + ")"
    );
}

// --- GL 4.2: Image Load/Store ---

void APIENTRY glBindImageTexture(GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLenum format) {
    auto* context = requireCurrentContext("glBindImageTexture");
    if (context == nullptr) {
        return;
    }
    if (!context->bindImageTexture(unit, texture, level, layered, layer, access, format)) {
        return;
    }
    markTextureFunction(FunctionId::glBindImageTexture, "Image unit binding state is tracked for load/store shaders.");
    Runtime::shared().recordBootstrapTrace(
        "glBindImageTexture(unit=" + std::to_string(unit)
        + ", texture=" + std::to_string(texture)
        + ", level=" + std::to_string(level)
        + ", layered=" + std::to_string(layered)
        + ", layer=" + std::to_string(layer)
        + ", access=0x" + std::to_string(access)
        + ", format=0x" + std::to_string(format) + ")"
    );
}

// --- GL 4.2: Atomic Counter Queries ---

void APIENTRY glGetActiveAtomicCounterBufferiv(GLuint program, GLuint bufferIndex, GLenum pname, GLint* params) {
    auto* context = requireCurrentContext("glGetActiveAtomicCounterBufferiv");
    if (context == nullptr) {
        return;
    }
    if (!context->getActiveAtomicCounterBufferiv(program, bufferIndex, pname, params)) {
        return;
    }
    markProgramFunction(FunctionId::glGetActiveAtomicCounterBufferiv, "Atomic counter buffer query returns sensible defaults (Metal has no native atomic counters).");
}

// --- GL 4.3: Program Resource Introspection ---

void APIENTRY glGetProgramInterfaceiv(GLuint program, GLenum programInterface, GLenum pname, GLint* params) {
    auto* ctx = requireCurrentContext("glGetProgramInterfaceiv");
    if (!ctx) return;
    if (!ctx->getProgramInterfaceiv(program, programInterface, pname, params)) {
        return;
    }
    markProgramFunction(FunctionId::glGetProgramInterfaceiv, "Program interface query returns resource counts from reflection tables.");
}

void APIENTRY glGetProgramResourceiv(GLuint program, GLenum programInterface, GLuint index, GLsizei propCount, const GLenum* props, GLsizei count, GLsizei* length, GLint* params) {
    auto* ctx = requireCurrentContext("glGetProgramResourceiv");
    if (!ctx) return;
    if (!ctx->getProgramResourceiv(program, programInterface, index, propCount, props, count, length, params)) {
        return;
    }
    markProgramFunction(FunctionId::glGetProgramResourceiv, "Program resource property query returns reflection data.");
}

void APIENTRY glGetProgramResourceName(GLuint program, GLenum programInterface, GLuint index, GLsizei bufSize, GLsizei* length, GLchar* name) {
    auto* ctx = requireCurrentContext("glGetProgramResourceName");
    if (!ctx) return;
    if (!ctx->getProgramResourceName(program, programInterface, index, bufSize, length, name)) {
        return;
    }
    markProgramFunction(FunctionId::glGetProgramResourceName, "Program resource name query returns reflected names.");
}

GLuint APIENTRY glGetProgramResourceIndex(GLuint program, GLenum programInterface, const GLchar* name) {
    auto* ctx = requireCurrentContext("glGetProgramResourceIndex");
    if (!ctx) return GL_INVALID_INDEX;
    GLuint result = ctx->getProgramResourceIndex(program, programInterface, name);
    markProgramFunction(FunctionId::glGetProgramResourceIndex, "Program resource index lookup by name.");
    return result;
}

GLint APIENTRY glGetProgramResourceLocation(GLuint program, GLenum programInterface, const GLchar* name) {
    auto* ctx = requireCurrentContext("glGetProgramResourceLocation");
    if (!ctx) return -1;
    GLint result = ctx->getProgramResourceLocation(program, programInterface, name);
    markProgramFunction(FunctionId::glGetProgramResourceLocation, "Program resource location lookup by name.");
    return result;
}

GLint APIENTRY glGetProgramResourceLocationIndex(GLuint program, GLenum programInterface, const GLchar* name) {
    auto* ctx = requireCurrentContext("glGetProgramResourceLocationIndex");
    if (!ctx) return -1;
    GLint result = ctx->getProgramResourceLocationIndex(program, programInterface, name);
    markProgramFunction(FunctionId::glGetProgramResourceLocationIndex, "Program resource location index (dual-source blending).");
    return result;
}

// --- GL 4.3: SSBO Binding Remapping ---

void APIENTRY glShaderStorageBlockBinding(GLuint program, GLuint storageBlockIndex, GLuint storageBlockBinding) {
    auto* ctx = requireCurrentContext("glShaderStorageBlockBinding");
    if (!ctx) return;
    if (!ctx->shaderStorageBlockBinding(program, storageBlockIndex, storageBlockBinding)) {
        return;
    }
    markProgramFunction(FunctionId::glShaderStorageBlockBinding, "SSBO block binding remapping tracked on program object.");
    Runtime::shared().recordBootstrapTrace(
        "glShaderStorageBlockBinding(program=" + std::to_string(program)
        + ", blockIndex=" + std::to_string(storageBlockIndex)
        + ", binding=" + std::to_string(storageBlockBinding) + ")"
    );
}

// --- GL 4.2: Advanced Instanced Drawing ---

void APIENTRY glDrawArraysInstancedBaseInstance(GLenum mode, GLint first, GLsizei count, GLsizei instancecount, GLuint baseinstance) {
    auto* ctx = requireCurrentContext("glDrawArraysInstancedBaseInstance");
    if (!ctx) return;
    if (!ctx->drawArraysInstancedBaseInstance(mode, first, count, instancecount, baseinstance)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawArraysInstancedBaseInstance, "DrawArraysInstancedBaseInstance stub (validated, Metal instancing ready).");
}

void APIENTRY glDrawElementsInstancedBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLuint baseinstance) {
    auto* ctx = requireCurrentContext("glDrawElementsInstancedBaseInstance");
    if (!ctx) return;
    if (!ctx->drawElementsInstancedBaseInstance(mode, count, type, indices, instancecount, baseinstance)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawElementsInstancedBaseInstance, "DrawElementsInstancedBaseInstance stub (validated, Metal instancing ready).");
}

void APIENTRY glDrawElementsInstancedBaseVertexBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLint basevertex, GLuint baseinstance) {
    auto* ctx = requireCurrentContext("glDrawElementsInstancedBaseVertexBaseInstance");
    if (!ctx) return;
    if (!ctx->drawElementsInstancedBaseVertexBaseInstance(mode, count, type, indices, instancecount, basevertex, baseinstance)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawElementsInstancedBaseVertexBaseInstance, "DrawElementsInstancedBaseVertexBaseInstance stub (validated).");
}

// --- GL 4.3: Multi-Draw Indirect ---

void APIENTRY glMultiDrawArraysIndirect(GLenum mode, const void* indirect, GLsizei drawcount, GLsizei stride) {
    auto* ctx = requireCurrentContext("glMultiDrawArraysIndirect");
    if (!ctx) return;
    if (!ctx->multiDrawArraysIndirect(mode, indirect, drawcount, stride)) {
        return;
    }
    markDrawFunction(FunctionId::glMultiDrawArraysIndirect, "MultiDrawArraysIndirect decomposed to per-command drawArraysInstancedBaseInstance.");
}

void APIENTRY glMultiDrawElementsIndirect(GLenum mode, GLenum type, const void* indirect, GLsizei drawcount, GLsizei stride) {
    auto* ctx = requireCurrentContext("glMultiDrawElementsIndirect");
    if (!ctx) return;
    if (!ctx->multiDrawElementsIndirect(mode, type, indirect, drawcount, stride)) {
        return;
    }
    markDrawFunction(FunctionId::glMultiDrawElementsIndirect, "MultiDrawElementsIndirect decomposed to per-command drawElementsInstancedBaseVertexBaseInstance.");
}

// --- GL 4.3: Buffer Clear ---

void APIENTRY glClearBufferData(GLenum target, GLenum internalformat, GLenum format, GLenum type, const void* data) {
    auto* ctx = requireCurrentContext("glClearBufferData");
    if (!ctx) return;
    if (!ctx->clearBufferData(target, internalformat, format, type, data)) {
        return;
    }
    markStateFunction(FunctionId::glClearBufferData, "Buffer data cleared with pattern fill.");
}

void APIENTRY glClearBufferSubData(GLenum target, GLenum internalformat, GLintptr offset, GLsizeiptr size, GLenum format, GLenum type, const void* data) {
    auto* ctx = requireCurrentContext("glClearBufferSubData");
    if (!ctx) return;
    if (!ctx->clearBufferSubData(target, internalformat, offset, size, format, type, data)) {
        return;
    }
    markStateFunction(FunctionId::glClearBufferSubData, "Buffer sub-range cleared with pattern fill.");
}

// --- GL 4.3: Framebuffer Parameters ---

void APIENTRY glFramebufferParameteri(GLenum target, GLenum pname, GLint param) {
    auto* ctx = requireCurrentContext("glFramebufferParameteri");
    if (!ctx) return;
    if (!ctx->framebufferParameteri(target, pname, param)) {
        return;
    }
    markStateFunction(FunctionId::glFramebufferParameteri, "Framebuffer default parameter hint accepted.");
}

void APIENTRY glGetFramebufferParameteriv(GLenum target, GLenum pname, GLint* params) {
    auto* ctx = requireCurrentContext("glGetFramebufferParameteriv");
    if (!ctx) return;
    if (!ctx->getFramebufferParameteriv(target, pname, params)) {
        return;
    }
    markStateFunction(FunctionId::glGetFramebufferParameteriv, "Framebuffer default parameter query returns defaults.");
}

// --- GL 4.3: Invalidation Hints ---

void APIENTRY glInvalidateFramebuffer(GLenum target, GLsizei numAttachments, const GLenum* attachments) {
    auto* ctx = requireCurrentContext("glInvalidateFramebuffer");
    if (!ctx) return;
    if (!ctx->invalidateFramebuffer(target, numAttachments, attachments)) {
        return;
    }
    markStateFunction(FunctionId::glInvalidateFramebuffer, "Framebuffer invalidation hint accepted (maps to MTLStoreAction.dontCare).");
}

void APIENTRY glInvalidateSubFramebuffer(GLenum target, GLsizei numAttachments, const GLenum* attachments, GLint x, GLint y, GLsizei width, GLsizei height) {
    auto* ctx = requireCurrentContext("glInvalidateSubFramebuffer");
    if (!ctx) return;
    if (!ctx->invalidateSubFramebuffer(target, numAttachments, attachments, x, y, width, height)) {
        return;
    }
    markStateFunction(FunctionId::glInvalidateSubFramebuffer, "Sub-framebuffer invalidation hint accepted.");
}

void APIENTRY glInvalidateBufferData(GLuint buffer) {
    auto* ctx = requireCurrentContext("glInvalidateBufferData");
    if (!ctx) return;
    if (!ctx->invalidateBufferData(buffer)) {
        return;
    }
    markStateFunction(FunctionId::glInvalidateBufferData, "Buffer data invalidation hint accepted.");
}

void APIENTRY glInvalidateBufferSubData(GLuint buffer, GLintptr offset, GLsizeiptr length) {
    auto* ctx = requireCurrentContext("glInvalidateBufferSubData");
    if (!ctx) return;
    if (!ctx->invalidateBufferSubData(buffer, offset, length)) {
        return;
    }
    markStateFunction(FunctionId::glInvalidateBufferSubData, "Buffer sub-data invalidation hint accepted.");
}

// --- GL 4.3: Texture Operations ---

void APIENTRY glCopyImageSubData(GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY, GLint srcZ,
                                  GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ,
                                  GLsizei srcWidth, GLsizei srcHeight, GLsizei srcDepth) {
    auto* ctx = requireCurrentContext("glCopyImageSubData");
    if (!ctx) return;
    if (!ctx->copyImageSubData(srcName, srcTarget, srcLevel, srcX, srcY, srcZ,
                                dstName, dstTarget, dstLevel, dstX, dstY, dstZ,
                                srcWidth, srcHeight, srcDepth)) {
        return;
    }
    markTextureFunction(FunctionId::glCopyImageSubData, "CopyImageSubData stub (validated, Metal blit copy deferred).");
}

void APIENTRY glTextureView(GLuint texture, GLenum target, GLuint origtexture, GLenum internalformat,
                             GLuint minlevel, GLuint numlevels, GLuint minlayer, GLuint numlayers) {
    auto* ctx = requireCurrentContext("glTextureView");
    if (!ctx) return;
    if (!ctx->textureView(texture, target, origtexture, internalformat, minlevel, numlevels, minlayer, numlayers)) {
        return;
    }
    markTextureFunction(FunctionId::glTextureView, "TextureView relationship recorded (Metal view creation deferred to draw).");
}

void APIENTRY glInvalidateTexImage(GLuint texture, GLint level) {
    auto* ctx = requireCurrentContext("glInvalidateTexImage");
    if (!ctx) return;
    if (!ctx->invalidateTexImage(texture, level)) {
        return;
    }
    markTextureFunction(FunctionId::glInvalidateTexImage, "Texture image invalidation hint accepted.");
}

void APIENTRY glInvalidateTexSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                       GLsizei width, GLsizei height, GLsizei depth) {
    auto* ctx = requireCurrentContext("glInvalidateTexSubImage");
    if (!ctx) return;
    if (!ctx->invalidateTexSubImage(texture, level, xoffset, yoffset, zoffset, width, height, depth)) {
        return;
    }
    markTextureFunction(FunctionId::glInvalidateTexSubImage, "Texture sub-image invalidation hint accepted.");
}

// --- GL 4.2: Transform Feedback Instanced Draw ---

void APIENTRY glDrawTransformFeedbackInstanced(GLenum mode, GLuint id, GLsizei instancecount) {
    auto* ctx = requireCurrentContext("glDrawTransformFeedbackInstanced");
    if (!ctx) return;
    if (!isValidDrawMode(mode)) {
        recordValidationError(ctx, "glDrawTransformFeedbackInstanced", GL_INVALID_ENUM,
                              "mode is not a recognized primitive type");
        return;
    }
    // GL 4.6 §10.5: INVALID_VALUE if id is not a valid transform feedback object.
    // CKPT101 sister-bug audit: use instantiation check matching
    // glIsTransformFeedback semantics (sister to glDrawTransformFeedback).
    {
        auto* tfObjValid = (id != 0) ? ctx->objects().transformFeedbacks().get(id) : nullptr;
        if (id != 0 && (tfObjValid == nullptr || !tfObjValid->instantiated)) {
            recordValidationError(ctx, "glDrawTransformFeedbackInstanced", GL_INVALID_VALUE,
                                  "id is not a valid transform feedback object");
            return;
        }
    }
    // CKPT101: GL 4.6 §10.5 — when the active program has a geometry shader,
    // `mode` must match the GS output topology. Without GS, any draw mode is
    // compatible with the captured TF stream. CTS api_errors_test asserts this.
    //
    // CKPT110 fix (Sprint 10 Phase 2 Day 1): the original check used
    // `gsOutputTopology != 0` as the "have-GS" guard, but GL_POINTS is
    // literally 0x0000 — so any GS program with `layout(points) out`
    // collided with the "unset" sentinel and the entire compat check
    // was skipped silently. Use `gsPresent` (boolean, set
    // unconditionally on successful GS-SPIR-V parse) as the gate.
    {
        const GLuint progName = ctx->state().currentProgram();
        if (progName != 0) {
            auto* prog = ctx->objects().programs().get(progName);
            if (prog && prog->gsPresent) {
                auto compat = [](GLenum gsTopo, GLenum drawMode) -> bool {
                    switch (gsTopo) {
                        case GL_POINTS:
                            return drawMode == GL_POINTS;
                        case GL_LINE_STRIP:
                            return drawMode == GL_LINES ||
                                   drawMode == GL_LINE_STRIP ||
                                   drawMode == GL_LINE_LOOP;
                        case GL_TRIANGLE_STRIP:
                            return drawMode == GL_TRIANGLES ||
                                   drawMode == GL_TRIANGLE_STRIP ||
                                   drawMode == GL_TRIANGLE_FAN;
                        default:
                            return true;   // unknown; accept (defensive)
                    }
                };
                if (!compat(prog->gsOutputTopology, mode)) {
                    recordValidationError(ctx, "glDrawTransformFeedbackInstanced", GL_INVALID_OPERATION,
                                          "draw mode incompatible with active geometry shader output topology");
                    return;
                }
            }
            // CKPT110 NEW: GL 4.6 §10.5 redirect to §10.4 — if a TES is
            // active, drawTransformFeedbackInstanced is equivalent to
            // drawArrays(mode), and §10.4 requires mode == GL_PATCHES
            // when tess is active. CTS api_errors_test asserts this via
            // sub-check at line 1555 with mis-leadingly-named "geometry
            // shader" log message that actually exercises the tess path.
            // Gate is `hasTessellation` (set unconditionally at link time
            // for any program with TES; sister to `gsPresent`).
            if (prog && prog->hasTessellation && mode != GL_PATCHES) {
                recordValidationError(ctx, "glDrawTransformFeedbackInstanced", GL_INVALID_OPERATION,
                                      "draw mode must be GL_PATCHES when tessellation is active");
                return;
            }
        }
    }
    // Sprint 8 #9-C (CKPT68): GL 4.6 §10.5 does NOT require draw `mode`
    // to match the captured XFB primitive mode for glDrawTransformFeedback*.
    // The captured-mode-compat check that lived here was over-strict —
    // transferred from the glDrawArrays-while-TF-active rule (§13.3) where
    // it does apply. For the DrawTransformFeedback* family, the captured
    // vertices are reused as input to a NEW draw whose primitive mode is
    // the `mode` parameter; no compat constraint between captured and
    // new mode. Mirror with the non-Instanced glDrawTransformFeedback
    // variants at lines 7062-7081 which never had this check (sister
    // entry-point asymmetry confirms the check was a transplant from
    // the wrong context). CTS draw_xfb_instanced_test captures GL_POINTS
    // and re-draws as GL_TRIANGLE_STRIP — spec-allowed; our impl was
    // rejecting.
    if (!ctx->drawTransformFeedbackInstanced(mode, id, instancecount)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawTransformFeedbackInstanced, "DrawTransformFeedbackInstanced stub (0 captured prims).");
}

void APIENTRY glDrawTransformFeedbackStreamInstanced(GLenum mode, GLuint id, GLuint stream, GLsizei instancecount) {
    auto* ctx = requireCurrentContext("glDrawTransformFeedbackStreamInstanced");
    if (!ctx) return;
    if (!isValidDrawMode(mode)) {
        recordValidationError(ctx, "glDrawTransformFeedbackStreamInstanced", GL_INVALID_ENUM,
                              "mode is not a recognized primitive type");
        return;
    }
    // GL 4.6 §10.5: INVALID_VALUE if stream >= GL_MAX_VERTEX_STREAMS.
    if (stream >= 4) {
        recordValidationError(ctx, "glDrawTransformFeedbackStreamInstanced", GL_INVALID_VALUE,
                              "stream exceeds GL_MAX_VERTEX_STREAMS");
        return;
    }
    // GL 4.6 §10.5: INVALID_VALUE if id is not a valid transform feedback object.
    // CKPT101 sister-bug audit: instantiation check.
    {
        auto* tfObjValid = (id != 0) ? ctx->objects().transformFeedbacks().get(id) : nullptr;
        if (id != 0 && (tfObjValid == nullptr || !tfObjValid->instantiated)) {
            recordValidationError(ctx, "glDrawTransformFeedbackStreamInstanced", GL_INVALID_VALUE,
                                  "id is not a valid transform feedback object");
            return;
        }
    }
    // CKPT101: GL 4.6 §10.5 — GS output topology must match `mode`.
    // Mirror of the check in glDrawTransformFeedbackInstanced. CKPT110
    // fix: gate on `gsPresent` (not `gsOutputTopology != 0`) because
    // GL_POINTS == 0x0000 collides with the "unset" sentinel.
    {
        const GLuint progName = ctx->state().currentProgram();
        if (progName != 0) {
            auto* prog = ctx->objects().programs().get(progName);
            if (prog && prog->gsPresent) {
                auto compat = [](GLenum gsTopo, GLenum drawMode) -> bool {
                    switch (gsTopo) {
                        case GL_POINTS:           return drawMode == GL_POINTS;
                        case GL_LINE_STRIP:       return drawMode == GL_LINES || drawMode == GL_LINE_STRIP || drawMode == GL_LINE_LOOP;
                        case GL_TRIANGLE_STRIP:   return drawMode == GL_TRIANGLES || drawMode == GL_TRIANGLE_STRIP || drawMode == GL_TRIANGLE_FAN;
                        default:                  return true;
                    }
                };
                if (!compat(prog->gsOutputTopology, mode)) {
                    recordValidationError(ctx, "glDrawTransformFeedbackStreamInstanced", GL_INVALID_OPERATION,
                                          "draw mode incompatible with active geometry shader output topology");
                    return;
                }
            }
            // CKPT110: tess-active mode-must-be-PATCHES check (sister
            // to drawTransformFeedbackInstanced).
            if (prog && prog->hasTessellation && mode != GL_PATCHES) {
                recordValidationError(ctx, "glDrawTransformFeedbackStreamInstanced", GL_INVALID_OPERATION,
                                      "draw mode must be GL_PATCHES when tessellation is active");
                return;
            }
        }
    }
    // GL 4.6 §10.5: INVALID_OPERATION if EndTransformFeedback was never called.
    auto* tfObj = ctx->objects().transformFeedbacks().get(id);
    if (tfObj && !tfObj->hasCompleted) {
        recordValidationError(ctx, "glDrawTransformFeedbackStreamInstanced", GL_INVALID_OPERATION,
                              "EndTransformFeedback has never been called for this object");
        return;
    }
    // Sprint 8 #9-C (CKPT68) — see glDrawTransformFeedbackInstanced
    // rationale above. Captured-mode-compat check removed.
    if (!ctx->drawTransformFeedbackStreamInstanced(mode, id, stream, instancecount)) {
        return;
    }
    markDrawFunction(FunctionId::glDrawTransformFeedbackStreamInstanced, "DrawTransformFeedbackStreamInstanced stub (0 captured prims).");
}

// --- GL 4.2/4.3: Internal Format Query ---

void APIENTRY glGetInternalformativ(GLenum target, GLenum internalformat, GLenum pname, GLsizei count, GLint* params) {
    auto* ctx = requireCurrentContext("glGetInternalformativ");
    if (!ctx) return;
    if (!ctx->getInternalformativ(target, internalformat, pname, count, params)) {
        return;
    }
    markStateFunction(FunctionId::glGetInternalformativ, "Internal format query returns Metal-appropriate capabilities.");
}

void APIENTRY glGetInternalformati64v(GLenum target, GLenum internalformat, GLenum pname, GLsizei count, GLint64* params) {
    auto* ctx = requireCurrentContext("glGetInternalformati64v");
    if (!ctx) return;
    if (!ctx->getInternalformati64v(target, internalformat, pname, count, params)) {
        return;
    }
    markStateFunction(FunctionId::glGetInternalformati64v, "Internal format i64 query returns Metal-appropriate capabilities.");
}

// ---------------------------------------------------------------------------
// GL 4.4 — Immutable buffer storage.
// ---------------------------------------------------------------------------

void APIENTRY glBufferStorage(GLenum target, GLsizeiptr size, const void* data, GLbitfield flags) {
    auto* ctx = requireCurrentContext("glBufferStorage");
    if (!ctx) return;
    if (!ctx->bufferStorage(target, size, data, flags)) return;
    markBufferFunction(FunctionId::glBufferStorage, "Immutable buffer storage created.");
}

void APIENTRY glBufferPageCommitmentARB(GLenum target, GLintptr offset, GLsizeiptr size, GLboolean commit) {
    auto* ctx = requireCurrentContext("glBufferPageCommitmentARB");
    if (!ctx) return;
    if (!ctx->bufferPageCommitment(target, offset, size, commit)) return;
    markBufferFunction(FunctionId::glBufferPageCommitmentARB, "Sparse buffer page commitment updated.");
}

// ---------------------------------------------------------------------------
// GL 4.4 — Multi-bind.
// ---------------------------------------------------------------------------

void APIENTRY glBindBuffersBase(GLenum target, GLuint first, GLsizei count, const GLuint* buffers) {
    auto* ctx = requireCurrentContext("glBindBuffersBase");
    if (!ctx) return;
    if (!ctx->bindBuffersBase(target, first, count, buffers)) return;
    markBufferFunction(FunctionId::glBindBuffersBase, "Batch buffer base binding.");
}

void APIENTRY glBindBuffersRange(GLenum target, GLuint first, GLsizei count, const GLuint* buffers,
                                  const GLintptr* offsets, const GLsizeiptr* sizes) {
    auto* ctx = requireCurrentContext("glBindBuffersRange");
    if (!ctx) return;
    if (!ctx->bindBuffersRange(target, first, count, buffers, offsets, sizes)) return;
    markBufferFunction(FunctionId::glBindBuffersRange, "Batch buffer range binding.");
}

void APIENTRY glBindVertexBuffers(GLuint first, GLsizei count, const GLuint* buffers,
                                   const GLintptr* offsets, const GLsizei* strides) {
    auto* ctx = requireCurrentContext("glBindVertexBuffers");
    if (!ctx) return;
    if (!ctx->bindVertexBuffers(first, count, buffers, offsets, strides)) return;
    markVertexInputFunction(FunctionId::glBindVertexBuffers, "Batch vertex buffer binding.");
}

void APIENTRY glBindTextures(GLuint first, GLsizei count, const GLuint* textures) {
    auto* ctx = requireCurrentContext("glBindTextures");
    if (!ctx) return;
    if (!ctx->bindTextures(first, count, textures)) return;
    markTextureFunction(FunctionId::glBindTextures, "Batch texture binding.");
}

void APIENTRY glBindSamplers(GLuint first, GLsizei count, const GLuint* samplers) {
    auto* ctx = requireCurrentContext("glBindSamplers");
    if (!ctx) return;
    if (!ctx->bindSamplers(first, count, samplers)) return;
    markTextureFunction(FunctionId::glBindSamplers, "Batch sampler binding.");
}

void APIENTRY glBindImageTextures(GLuint first, GLsizei count, const GLuint* textures) {
    auto* ctx = requireCurrentContext("glBindImageTextures");
    if (!ctx) return;
    if (!ctx->bindImageTextures(first, count, textures)) return;
    markTextureFunction(FunctionId::glBindImageTextures, "Batch image texture binding.");
}

// ---------------------------------------------------------------------------
// GL 4.4 — Texture clear.
// ---------------------------------------------------------------------------

void APIENTRY glClearTexImage(GLuint texture, GLint level, GLenum format, GLenum type, const void* data) {
    auto* ctx = requireCurrentContext("glClearTexImage");
    if (!ctx) return;
    if (!ctx->clearTexImage(texture, level, format, type, data)) return;
    markTextureFunction(FunctionId::glClearTexImage, "Texture image cleared.");
}

void APIENTRY glClearTexSubImage(GLuint texture, GLint level,
                                  GLint xoffset, GLint yoffset, GLint zoffset,
                                  GLsizei width, GLsizei height, GLsizei depth,
                                  GLenum format, GLenum type, const void* data) {
    auto* ctx = requireCurrentContext("glClearTexSubImage");
    if (!ctx) return;
    if (!ctx->clearTexSubImage(texture, level, xoffset, yoffset, zoffset, width, height, depth, format, type, data)) return;
    markTextureFunction(FunctionId::glClearTexSubImage, "Texture sub-image cleared.");
}

// ---------------------------------------------------------------------------
// GL 4.5 — DSA object creation.
// ---------------------------------------------------------------------------

void APIENTRY glCreateBuffers(GLsizei n, GLuint* buffers) {
    auto* ctx = requireCurrentContext("glCreateBuffers");
    if (!ctx) return;
    if (!ctx->createBuffers(n, buffers)) return;
    markBufferFunction(FunctionId::glCreateBuffers, "DSA buffer creation.");
}

void APIENTRY glCreateTextures(GLenum target, GLsizei n, GLuint* textures) {
    auto* ctx = requireCurrentContext("glCreateTextures");
    if (!ctx) return;
    if (!ctx->createTextures(target, n, textures)) return;
    markTextureFunction(FunctionId::glCreateTextures, "DSA texture creation.");
}

void APIENTRY glCreateSamplers(GLsizei n, GLuint* samplers) {
    auto* ctx = requireCurrentContext("glCreateSamplers");
    if (!ctx) return;
    if (!ctx->createSamplers(n, samplers)) return;
    markTextureFunction(FunctionId::glCreateSamplers, "DSA sampler creation.");
}

void APIENTRY glCreateFramebuffers(GLsizei n, GLuint* framebuffers) {
    auto* ctx = requireCurrentContext("glCreateFramebuffers");
    if (!ctx) return;
    if (!ctx->createFramebuffers(n, framebuffers)) return;
    markFramebufferFunction(FunctionId::glCreateFramebuffers, "DSA framebuffer creation.");
}

void APIENTRY glCreateRenderbuffers(GLsizei n, GLuint* renderbuffers) {
    auto* ctx = requireCurrentContext("glCreateRenderbuffers");
    if (!ctx) return;
    if (!ctx->createRenderbuffers(n, renderbuffers)) return;
    markFramebufferFunction(FunctionId::glCreateRenderbuffers, "DSA renderbuffer creation.");
}

void APIENTRY glCreateVertexArrays(GLsizei n, GLuint* arrays) {
    auto* ctx = requireCurrentContext("glCreateVertexArrays");
    if (!ctx) return;
    if (!ctx->createVertexArrays(n, arrays)) return;
    markVertexInputFunction(FunctionId::glCreateVertexArrays, "DSA vertex array creation.");
}

void APIENTRY glCreateTransformFeedbacks(GLsizei n, GLuint* ids) {
    auto* ctx = requireCurrentContext("glCreateTransformFeedbacks");
    if (!ctx) return;
    if (!ctx->createTransformFeedbacks(n, ids)) return;
    markStateFunction(FunctionId::glCreateTransformFeedbacks, "DSA transform feedback creation.");
}

void APIENTRY glCreateProgramPipelines(GLsizei n, GLuint* pipelines) {
    auto* ctx = requireCurrentContext("glCreateProgramPipelines");
    if (!ctx) return;
    if (!ctx->createProgramPipelines(n, pipelines)) return;
    markShaderFunction(FunctionId::glCreateProgramPipelines, "DSA program pipeline creation.");
}

void APIENTRY glCreateQueries(GLenum target, GLsizei n, GLuint* ids) {
    auto* ctx = requireCurrentContext("glCreateQueries");
    if (!ctx) return;
    if (!ctx->createQueries(target, n, ids)) return;
    markStateFunction(FunctionId::glCreateQueries, "DSA query creation.");
}

// ---------------------------------------------------------------------------
// GL 4.5 — DSA buffer operations.
// ---------------------------------------------------------------------------

#define DSA_BUF_VOID(glName, ctxMethod, ...) \
void APIENTRY glName(__VA_ARGS__) { \
    auto* ctx = requireCurrentContext(#glName); \
    if (!ctx) return; \
    if (!ctx->ctxMethod) return; \
    markBufferFunction(FunctionId::glName, "DSA " #glName "."); \
}

void APIENTRY glNamedBufferStorage(GLuint buffer, GLsizeiptr size, const void* data, GLbitfield flags) {
    auto* ctx = requireCurrentContext("glNamedBufferStorage"); if (!ctx) return;
    if (!ctx->namedBufferStorage(buffer, size, data, flags)) return;
    markBufferFunction(FunctionId::glNamedBufferStorage, "DSA immutable buffer storage.");
}
void APIENTRY glNamedBufferPageCommitmentARB(GLuint buffer, GLintptr offset, GLsizeiptr size, GLboolean commit) {
    auto* ctx = requireCurrentContext("glNamedBufferPageCommitmentARB"); if (!ctx) return;
    if (!ctx->namedBufferPageCommitment(buffer, offset, size, commit)) return;
    markBufferFunction(FunctionId::glNamedBufferPageCommitmentARB, "DSA sparse buffer page commitment updated.");
}
void APIENTRY glNamedBufferPageCommitmentEXT(GLuint buffer, GLintptr offset, GLsizeiptr size, GLboolean commit) {
    auto* ctx = requireCurrentContext("glNamedBufferPageCommitmentEXT"); if (!ctx) return;
    // EXT_direct_state_access: a name with no buffer object yet gets one
    // before the command is applied, so the name is a buffer afterwards even
    // when the command fails (a new object has no sparse storage).
    ctx->extEnsureBufferObject(buffer);
    if (!ctx->namedBufferPageCommitment(buffer, offset, size, commit)) return;
    markBufferFunction(FunctionId::glNamedBufferPageCommitmentEXT, "EXT DSA sparse buffer page commitment updated.");
}
void APIENTRY glNamedBufferData(GLuint buffer, GLsizeiptr size, const void* data, GLenum usage) {
    auto* ctx = requireCurrentContext("glNamedBufferData"); if (!ctx) return;
    if (!ctx->namedBufferData(buffer, size, data, usage)) return;
    markBufferFunction(FunctionId::glNamedBufferData, "DSA buffer data upload.");
}
void APIENTRY glNamedBufferSubData(GLuint buffer, GLintptr offset, GLsizeiptr size, const void* data) {
    auto* ctx = requireCurrentContext("glNamedBufferSubData"); if (!ctx) return;
    if (!ctx->namedBufferSubData(buffer, offset, size, data)) return;
    markBufferFunction(FunctionId::glNamedBufferSubData, "DSA buffer sub-data upload.");
}
void APIENTRY glCopyNamedBufferSubData(GLuint readBuffer, GLuint writeBuffer, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size) {
    auto* ctx = requireCurrentContext("glCopyNamedBufferSubData"); if (!ctx) return;
    if (!ctx->copyNamedBufferSubData(readBuffer, writeBuffer, readOffset, writeOffset, size)) return;
    markBufferFunction(FunctionId::glCopyNamedBufferSubData, "DSA buffer copy.");
}
void* APIENTRY glMapNamedBuffer(GLuint buffer, GLenum access) {
    auto* ctx = requireCurrentContext("glMapNamedBuffer"); if (!ctx) return nullptr;
    void* result = nullptr;
    ctx->mapNamedBuffer(buffer, access, &result);
    markBufferFunction(FunctionId::glMapNamedBuffer, "DSA buffer map.");
    return result;
}
void* APIENTRY glMapNamedBufferRange(GLuint buffer, GLintptr offset, GLsizeiptr length, GLbitfield access) {
    auto* ctx = requireCurrentContext("glMapNamedBufferRange"); if (!ctx) return nullptr;
    void* result = nullptr;
    ctx->mapNamedBufferRange(buffer, offset, length, access, &result);
    markBufferFunction(FunctionId::glMapNamedBufferRange, "DSA buffer range map.");
    return result;
}
GLboolean APIENTRY glUnmapNamedBuffer(GLuint buffer) {
    auto* ctx = requireCurrentContext("glUnmapNamedBuffer"); if (!ctx) return GL_FALSE;
    GLboolean result = GL_FALSE;
    ctx->unmapNamedBuffer(buffer, &result);
    markBufferFunction(FunctionId::glUnmapNamedBuffer, "DSA buffer unmap.");
    return result;
}
void APIENTRY glFlushMappedNamedBufferRange(GLuint buffer, GLintptr offset, GLsizeiptr length) {
    auto* ctx = requireCurrentContext("glFlushMappedNamedBufferRange"); if (!ctx) return;
    if (!ctx->flushMappedNamedBufferRange(buffer, offset, length)) return;
    markBufferFunction(FunctionId::glFlushMappedNamedBufferRange, "DSA mapped buffer flush.");
}
void APIENTRY glClearNamedBufferData(GLuint buffer, GLenum internalformat, GLenum format, GLenum type, const void* data) {
    auto* ctx = requireCurrentContext("glClearNamedBufferData"); if (!ctx) return;
    if (!ctx->clearNamedBufferData(buffer, internalformat, format, type, data)) return;
    markBufferFunction(FunctionId::glClearNamedBufferData, "DSA buffer clear.");
}
void APIENTRY glClearNamedBufferSubData(GLuint buffer, GLenum internalformat, GLintptr offset, GLsizeiptr size, GLenum format, GLenum type, const void* data) {
    auto* ctx = requireCurrentContext("glClearNamedBufferSubData"); if (!ctx) return;
    if (!ctx->clearNamedBufferSubData(buffer, internalformat, offset, size, format, type, data)) return;
    markBufferFunction(FunctionId::glClearNamedBufferSubData, "DSA buffer sub-range clear.");
}
void APIENTRY glGetNamedBufferParameteriv(GLuint buffer, GLenum pname, GLint* params) {
    auto* ctx = requireCurrentContext("glGetNamedBufferParameteriv"); if (!ctx) return;
    if (!ctx->getNamedBufferParameteriv(buffer, pname, params)) return;
    markBufferFunction(FunctionId::glGetNamedBufferParameteriv, "DSA buffer parameter query.");
}
void APIENTRY glGetNamedBufferParameteri64v(GLuint buffer, GLenum pname, GLint64* params) {
    auto* ctx = requireCurrentContext("glGetNamedBufferParameteri64v"); if (!ctx) return;
    if (!ctx->getNamedBufferParameteri64v(buffer, pname, params)) return;
    markBufferFunction(FunctionId::glGetNamedBufferParameteri64v, "DSA buffer i64 parameter query.");
}
void APIENTRY glGetNamedBufferPointerv(GLuint buffer, GLenum pname, void** params) {
    auto* ctx = requireCurrentContext("glGetNamedBufferPointerv"); if (!ctx) return;
    if (!ctx->getNamedBufferPointerv(buffer, pname, params)) return;
    markBufferFunction(FunctionId::glGetNamedBufferPointerv, "DSA buffer pointer query.");
}
void APIENTRY glGetNamedBufferSubData(GLuint buffer, GLintptr offset, GLsizeiptr size, void* data) {
    auto* ctx = requireCurrentContext("glGetNamedBufferSubData"); if (!ctx) return;
    if (!ctx->getNamedBufferSubData(buffer, offset, size, data)) return;
    markBufferFunction(FunctionId::glGetNamedBufferSubData, "DSA buffer sub-data readback.");
}

#undef DSA_BUF_VOID

// ---------------------------------------------------------------------------
// GL 4.5 — DSA texture operations.
// ---------------------------------------------------------------------------

#define DSA_TEX_FN(glName, ctxCall) \
    auto* ctx = requireCurrentContext(#glName); if (!ctx) return; \
    if (!ctx->ctxCall) return; \
    markTextureFunction(FunctionId::glName, "DSA " #glName ".");

void APIENTRY glTextureStorage1D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width) {
    DSA_TEX_FN(glTextureStorage1D, textureStorage1D(texture, levels, internalformat, width))
}
void APIENTRY glTextureStorage2D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height) {
    DSA_TEX_FN(glTextureStorage2D, textureStorage2D(texture, levels, internalformat, width, height))
}
void APIENTRY glTextureStorage3D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth) {
    DSA_TEX_FN(glTextureStorage3D, textureStorage3D(texture, levels, internalformat, width, height, depth))
}
void APIENTRY glTextureStorage2DMultisample(GLuint texture, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLboolean fixed) {
    DSA_TEX_FN(glTextureStorage2DMultisample, textureStorage2DMultisample(texture, samples, internalformat, width, height, fixed))
}
void APIENTRY glTextureStorage3DMultisample(GLuint texture, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixed) {
    DSA_TEX_FN(glTextureStorage3DMultisample, textureStorage3DMultisample(texture, samples, internalformat, width, height, depth, fixed))
}
void APIENTRY glTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void* pixels) {
    DSA_TEX_FN(glTextureSubImage1D, textureSubImage1D(texture, level, xoffset, width, format, type, pixels))
}
void APIENTRY glTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) {
    DSA_TEX_FN(glTextureSubImage2D, textureSubImage2D(texture, level, xoffset, yoffset, width, height, format, type, pixels))
}
void APIENTRY glTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void* pixels) {
    DSA_TEX_FN(glTextureSubImage3D, textureSubImage3D(texture, level, xoffset, yoffset, zoffset, width, height, depth, format, type, pixels))
}
void APIENTRY glTextureBuffer(GLuint texture, GLenum internalformat, GLuint buffer) {
    DSA_TEX_FN(glTextureBuffer, textureBuffer(texture, internalformat, buffer))
}
void APIENTRY glTextureBufferRange(GLuint texture, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size) {
    DSA_TEX_FN(glTextureBufferRange, textureBufferRange(texture, internalformat, buffer, offset, size))
}
void APIENTRY glCompressedTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLsizei width, GLenum format, GLsizei imageSize, const void* data) {
    DSA_TEX_FN(glCompressedTextureSubImage1D, compressedTextureSubImage1D(texture, level, xoffset, width, format, imageSize, data))
}
void APIENTRY glCompressedTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void* data) {
    DSA_TEX_FN(glCompressedTextureSubImage2D, compressedTextureSubImage2D(texture, level, xoffset, yoffset, width, height, format, imageSize, data))
}
void APIENTRY glCompressedTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void* data) {
    DSA_TEX_FN(glCompressedTextureSubImage3D, compressedTextureSubImage3D(texture, level, xoffset, yoffset, zoffset, width, height, depth, format, imageSize, data))
}
void APIENTRY glCopyTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width) {
    DSA_TEX_FN(glCopyTextureSubImage1D, copyTextureSubImage1D(texture, level, xoffset, x, y, width))
}
void APIENTRY glCopyTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height) {
    DSA_TEX_FN(glCopyTextureSubImage2D, copyTextureSubImage2D(texture, level, xoffset, yoffset, x, y, width, height))
}
void APIENTRY glCopyTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height) {
    DSA_TEX_FN(glCopyTextureSubImage3D, copyTextureSubImage3D(texture, level, xoffset, yoffset, zoffset, x, y, width, height))
}
void APIENTRY glTextureParameterf(GLuint texture, GLenum pname, GLfloat param) {
    DSA_TEX_FN(glTextureParameterf, textureParameterf(texture, pname, param))
}
void APIENTRY glTextureParameterfv(GLuint texture, GLenum pname, const GLfloat* param) {
    DSA_TEX_FN(glTextureParameterfv, textureParameterfv(texture, pname, param))
}
void APIENTRY glTextureParameteri(GLuint texture, GLenum pname, GLint param) {
    DSA_TEX_FN(glTextureParameteri, textureParameteri(texture, pname, param))
}
void APIENTRY glTextureParameteriv(GLuint texture, GLenum pname, const GLint* param) {
    DSA_TEX_FN(glTextureParameteriv, textureParameteriv(texture, pname, param))
}
void APIENTRY glTextureParameterIiv(GLuint texture, GLenum pname, const GLint* params) {
    DSA_TEX_FN(glTextureParameterIiv, textureParameterIiv(texture, pname, params))
}
void APIENTRY glTextureParameterIuiv(GLuint texture, GLenum pname, const GLuint* params) {
    DSA_TEX_FN(glTextureParameterIuiv, textureParameterIuiv(texture, pname, params))
}
void APIENTRY glTexturePageCommitmentEXT(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLboolean commit) {
    auto* ctx = requireCurrentContext("glTexturePageCommitmentEXT");
    if (!ctx) return;
    if (!ctx->texturePageCommitment(texture, level, xoffset, yoffset, zoffset, width, height, depth, commit)) return;
    markTextureFunction(FunctionId::glTexturePageCommitmentEXT, "DSA sparse commitment reached Metal sparse mapping.");
}
void APIENTRY glGetTextureParameterfv(GLuint texture, GLenum pname, GLfloat* params) {
    DSA_TEX_FN(glGetTextureParameterfv, getTextureParameterfv(texture, pname, params))
}
void APIENTRY glGetTextureParameteriv(GLuint texture, GLenum pname, GLint* params) {
    DSA_TEX_FN(glGetTextureParameteriv, getTextureParameteriv(texture, pname, params))
}
void APIENTRY glGetTextureParameterIiv(GLuint texture, GLenum pname, GLint* params) {
    DSA_TEX_FN(glGetTextureParameterIiv, getTextureParameterIiv(texture, pname, params))
}
void APIENTRY glGetTextureParameterIuiv(GLuint texture, GLenum pname, GLuint* params) {
    DSA_TEX_FN(glGetTextureParameterIuiv, getTextureParameterIuiv(texture, pname, params))
}
void APIENTRY glGetTextureLevelParameterfv(GLuint texture, GLint level, GLenum pname, GLfloat* params) {
    DSA_TEX_FN(glGetTextureLevelParameterfv, getTextureLevelParameterfv(texture, level, pname, params))
}
void APIENTRY glGetTextureLevelParameteriv(GLuint texture, GLint level, GLenum pname, GLint* params) {
    DSA_TEX_FN(glGetTextureLevelParameteriv, getTextureLevelParameteriv(texture, level, pname, params))
}
void APIENTRY glGetTextureImage(GLuint texture, GLint level, GLenum format, GLenum type, GLsizei bufSize, void* pixels) {
    DSA_TEX_FN(glGetTextureImage, getTextureImage(texture, level, format, type, bufSize, pixels))
}
void APIENTRY glGetTextureSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                    GLsizei width, GLsizei height, GLsizei depth,
                                    GLenum format, GLenum type, GLsizei bufSize, void* pixels) {
    DSA_TEX_FN(glGetTextureSubImage, getTextureSubImage(texture, level, xoffset, yoffset, zoffset, width, height, depth, format, type, bufSize, pixels))
}
void APIENTRY glGetCompressedTextureImage(GLuint texture, GLint level, GLsizei bufSize, void* pixels) {
    DSA_TEX_FN(glGetCompressedTextureImage, getCompressedTextureImage(texture, level, bufSize, pixels))
}
void APIENTRY glGetCompressedTextureSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                              GLsizei width, GLsizei height, GLsizei depth,
                                              GLsizei bufSize, void* pixels) {
    DSA_TEX_FN(glGetCompressedTextureSubImage, getCompressedTextureSubImage(texture, level, xoffset, yoffset, zoffset, width, height, depth, bufSize, pixels))
}
void APIENTRY glGenerateTextureMipmap(GLuint texture) {
    DSA_TEX_FN(glGenerateTextureMipmap, generateTextureMipmap(texture))
}
void APIENTRY glGenerateTextureMipmapEXT(GLuint texture, GLenum target) {
    (void)target;
    auto* ctx = requireCurrentContext("glGenerateTextureMipmapEXT");
    if (!ctx) return;
    if (!ctx->generateTextureMipmap(texture)) return;
    markTextureFunction(FunctionId::glGenerateTextureMipmapEXT, "EXT DSA texture mipmap generation.");
}
void APIENTRY glBindTextureUnit(GLuint unit, GLuint texture) {
    DSA_TEX_FN(glBindTextureUnit, bindTextureUnit(unit, texture))
}

#undef DSA_TEX_FN

// ---------------------------------------------------------------------------
// Pass C — DSA framebuffer / renderbuffer (20 functions)
// ---------------------------------------------------------------------------

#define DSA_FB_FN(glName, ctxCall) \
    auto* ctx = requireCurrentContext(#glName); if (!ctx) return; \
    if (!ctx->ctxCall) return; \
    markFramebufferFunction(FunctionId::glName, "DSA " #glName ".");

void APIENTRY glNamedFramebufferRenderbuffer(GLuint framebuffer, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer) {
    DSA_FB_FN(glNamedFramebufferRenderbuffer, namedFramebufferRenderbuffer(framebuffer, attachment, renderbuffertarget, renderbuffer))
}
void APIENTRY glNamedFramebufferTexture(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level) {
    DSA_FB_FN(glNamedFramebufferTexture, namedFramebufferTexture(framebuffer, attachment, texture, level))
}
void APIENTRY glNamedFramebufferTexture1DEXT(GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    DSA_FB_FN(glNamedFramebufferTexture1DEXT, namedFramebufferTexture1DEXT(framebuffer, attachment, textarget, texture, level))
}
void APIENTRY glNamedFramebufferTexture2DEXT(GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    DSA_FB_FN(glNamedFramebufferTexture2DEXT, namedFramebufferTexture2DEXT(framebuffer, attachment, textarget, texture, level))
}
void APIENTRY glNamedFramebufferTexture3DEXT(GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level, GLint zoffset) {
    DSA_FB_FN(glNamedFramebufferTexture3DEXT, namedFramebufferTexture3DEXT(framebuffer, attachment, textarget, texture, level, zoffset))
}
void APIENTRY glNamedFramebufferTextureFaceEXT(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLenum face) {
    DSA_FB_FN(glNamedFramebufferTextureFaceEXT, namedFramebufferTextureFaceEXT(framebuffer, attachment, texture, level, face))
}
void APIENTRY glNamedFramebufferTextureLayer(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLint layer) {
    DSA_FB_FN(glNamedFramebufferTextureLayer, namedFramebufferTextureLayer(framebuffer, attachment, texture, level, layer))
}
void APIENTRY glNamedFramebufferTextureMultiviewOVR(GLuint framebuffer,
                                                    GLenum attachment,
                                                    GLuint texture,
                                                    GLint level,
                                                    GLint baseViewIndex,
                                                    GLsizei numViews) {
    DSA_FB_FN(glNamedFramebufferTextureMultiviewOVR, namedFramebufferTextureMultiviewOVR(framebuffer, attachment, texture, level, baseViewIndex, numViews))
}
void APIENTRY glNamedFramebufferDrawBuffer(GLuint framebuffer, GLenum buf) {
    DSA_FB_FN(glNamedFramebufferDrawBuffer, namedFramebufferDrawBuffer(framebuffer, buf))
}
void APIENTRY glNamedFramebufferDrawBuffers(GLuint framebuffer, GLsizei n, const GLenum* bufs) {
    DSA_FB_FN(glNamedFramebufferDrawBuffers, namedFramebufferDrawBuffers(framebuffer, n, bufs))
}
void APIENTRY glNamedFramebufferReadBuffer(GLuint framebuffer, GLenum src) {
    DSA_FB_FN(glNamedFramebufferReadBuffer, namedFramebufferReadBuffer(framebuffer, src))
}
void APIENTRY glNamedFramebufferParameteri(GLuint framebuffer, GLenum pname, GLint param) {
    DSA_FB_FN(glNamedFramebufferParameteri, namedFramebufferParameteri(framebuffer, pname, param))
}
void APIENTRY glGetNamedFramebufferParameteriv(GLuint framebuffer, GLenum pname, GLint* param) {
    DSA_FB_FN(glGetNamedFramebufferParameteriv, getNamedFramebufferParameteriv(framebuffer, pname, param))
}
void APIENTRY glGetNamedFramebufferAttachmentParameteriv(GLuint framebuffer, GLenum attachment, GLenum pname, GLint* params) {
    DSA_FB_FN(glGetNamedFramebufferAttachmentParameteriv, getNamedFramebufferAttachmentParameteriv(framebuffer, attachment, pname, params))
}
GLenum APIENTRY glCheckNamedFramebufferStatus(GLuint framebuffer, GLenum target) {
    auto* ctx = requireCurrentContext("glCheckNamedFramebufferStatus");
    if (!ctx) return 0;
    GLenum result = ctx->checkNamedFramebufferStatus(framebuffer, target);
    markFramebufferFunction(FunctionId::glCheckNamedFramebufferStatus, "DSA glCheckNamedFramebufferStatus.");
    return result;
}
void APIENTRY glBlitNamedFramebuffer(GLuint readFramebuffer, GLuint drawFramebuffer,
                                     GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1,
                                     GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1,
                                     GLbitfield mask, GLenum filter) {
    DSA_FB_FN(glBlitNamedFramebuffer, blitNamedFramebuffer(readFramebuffer, drawFramebuffer, srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1, mask, filter))
}
void APIENTRY glClearNamedFramebufferfv(GLuint framebuffer, GLenum buffer, GLint drawbuffer, const GLfloat* value) {
    DSA_FB_FN(glClearNamedFramebufferfv, clearNamedFramebufferfv(framebuffer, buffer, drawbuffer, value))
}
void APIENTRY glClearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer, const GLint* value) {
    DSA_FB_FN(glClearNamedFramebufferiv, clearNamedFramebufferiv(framebuffer, buffer, drawbuffer, value))
}
void APIENTRY glClearNamedFramebufferuiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer, const GLuint* value) {
    DSA_FB_FN(glClearNamedFramebufferuiv, clearNamedFramebufferuiv(framebuffer, buffer, drawbuffer, value))
}
void APIENTRY glClearNamedFramebufferfi(GLuint framebuffer, GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil) {
    DSA_FB_FN(glClearNamedFramebufferfi, clearNamedFramebufferfi(framebuffer, buffer, drawbuffer, depth, stencil))
}
void APIENTRY glInvalidateNamedFramebufferData(GLuint framebuffer, GLsizei numAttachments, const GLenum* attachments) {
    DSA_FB_FN(glInvalidateNamedFramebufferData, invalidateNamedFramebufferData(framebuffer, numAttachments, attachments))
}
void APIENTRY glInvalidateNamedFramebufferSubData(GLuint framebuffer, GLsizei numAttachments, const GLenum* attachments,
                                                   GLint x, GLint y, GLsizei width, GLsizei height) {
    DSA_FB_FN(glInvalidateNamedFramebufferSubData, invalidateNamedFramebufferSubData(framebuffer, numAttachments, attachments, x, y, width, height))
}
void APIENTRY glNamedRenderbufferStorage(GLuint renderbuffer, GLenum internalformat, GLsizei width, GLsizei height) {
    DSA_FB_FN(glNamedRenderbufferStorage, namedRenderbufferStorage(renderbuffer, internalformat, width, height))
}
void APIENTRY glNamedRenderbufferStorageMultisample(GLuint renderbuffer, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height) {
    DSA_FB_FN(glNamedRenderbufferStorageMultisample, namedRenderbufferStorageMultisample(renderbuffer, samples, internalformat, width, height))
}
void APIENTRY glNamedRenderbufferStorageMultisampleCoverageEXT(GLuint renderbuffer, GLsizei coverageSamples, GLsizei colorSamples, GLenum internalformat, GLsizei width, GLsizei height) {
    const GLsizei effectiveSamples = colorSamples > 0 ? colorSamples : coverageSamples;
    DSA_FB_FN(glNamedRenderbufferStorageMultisampleCoverageEXT, namedRenderbufferStorageMultisample(renderbuffer, effectiveSamples, internalformat, width, height))
}
void APIENTRY glGetNamedRenderbufferParameteriv(GLuint renderbuffer, GLenum pname, GLint* params) {
    DSA_FB_FN(glGetNamedRenderbufferParameteriv, getNamedRenderbufferParameteriv(renderbuffer, pname, params))
}

#undef DSA_FB_FN

// ---------------------------------------------------------------------------
// Pass C — DSA vertex array (13 functions)
// ---------------------------------------------------------------------------

#define DSA_VAO_FN(glName, ctxCall) \
    auto* ctx = requireCurrentContext(#glName); if (!ctx) return; \
    if (!ctx->ctxCall) return; \
    markVertexInputFunction(FunctionId::glName, "DSA " #glName ".");

void APIENTRY glVertexArrayAttribFormat(GLuint vaobj, GLuint attribindex, GLint size, GLenum type, GLboolean normalized, GLuint relativeoffset) {
    DSA_VAO_FN(glVertexArrayAttribFormat, vertexArrayAttribFormat(vaobj, attribindex, size, type, normalized, relativeoffset))
}
void APIENTRY glVertexArrayAttribIFormat(GLuint vaobj, GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset) {
    DSA_VAO_FN(glVertexArrayAttribIFormat, vertexArrayAttribIFormat(vaobj, attribindex, size, type, relativeoffset))
}
void APIENTRY glVertexArrayAttribLFormat(GLuint vaobj, GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset) {
    DSA_VAO_FN(glVertexArrayAttribLFormat, vertexArrayAttribLFormat(vaobj, attribindex, size, type, relativeoffset))
}
void APIENTRY glVertexArrayAttribBinding(GLuint vaobj, GLuint attribindex, GLuint bindingindex) {
    DSA_VAO_FN(glVertexArrayAttribBinding, vertexArrayAttribBinding(vaobj, attribindex, bindingindex))
}
void APIENTRY glVertexArrayBindingDivisor(GLuint vaobj, GLuint bindingindex, GLuint divisor) {
    DSA_VAO_FN(glVertexArrayBindingDivisor, vertexArrayBindingDivisor(vaobj, bindingindex, divisor))
}
void APIENTRY glVertexArrayVertexAttribDivisorEXT(GLuint vaobj, GLuint index, GLuint divisor) {
    DSA_VAO_FN(glVertexArrayVertexAttribDivisorEXT, vertexArrayVertexAttribDivisorEXT(vaobj, index, divisor))
}
void APIENTRY glVertexArrayVertexBuffer(GLuint vaobj, GLuint bindingindex, GLuint buffer, GLintptr offset, GLsizei stride) {
    DSA_VAO_FN(glVertexArrayVertexBuffer, vertexArrayVertexBuffer(vaobj, bindingindex, buffer, offset, stride))
}
void APIENTRY glVertexArrayVertexBuffers(GLuint vaobj, GLuint first, GLsizei count, const GLuint* buffers, const GLintptr* offsets, const GLsizei* strides) {
    DSA_VAO_FN(glVertexArrayVertexBuffers, vertexArrayVertexBuffers(vaobj, first, count, buffers, offsets, strides))
}
void APIENTRY glVertexArrayElementBuffer(GLuint vaobj, GLuint buffer) {
    DSA_VAO_FN(glVertexArrayElementBuffer, vertexArrayElementBuffer(vaobj, buffer))
}
void APIENTRY glEnableVertexArrayAttrib(GLuint vaobj, GLuint index) {
    DSA_VAO_FN(glEnableVertexArrayAttrib, enableVertexArrayAttrib(vaobj, index))
}
void APIENTRY glDisableVertexArrayAttrib(GLuint vaobj, GLuint index) {
    DSA_VAO_FN(glDisableVertexArrayAttrib, disableVertexArrayAttrib(vaobj, index))
}
void APIENTRY glGetVertexArrayiv(GLuint vaobj, GLenum pname, GLint* param) {
    DSA_VAO_FN(glGetVertexArrayiv, getVertexArrayiv(vaobj, pname, param))
}
void APIENTRY glGetVertexArrayIndexediv(GLuint vaobj, GLuint index, GLenum pname, GLint* param) {
    DSA_VAO_FN(glGetVertexArrayIndexediv, getVertexArrayIndexediv(vaobj, index, pname, param))
}
void APIENTRY glGetVertexArrayIndexed64iv(GLuint vaobj, GLuint index, GLenum pname, GLint64* param) {
    DSA_VAO_FN(glGetVertexArrayIndexed64iv, getVertexArrayIndexed64iv(vaobj, index, pname, param))
}

#undef DSA_VAO_FN

// ---------------------------------------------------------------------------
// Pass C — DSA transform feedback (5 functions)
// ---------------------------------------------------------------------------

#define DSA_TF_FN(glName, ctxCall) \
    auto* ctx = requireCurrentContext(#glName); if (!ctx) return; \
    if (!ctx->ctxCall) return; \
    markStateFunction(FunctionId::glName, "DSA " #glName ".");

void APIENTRY glTransformFeedbackBufferBase(GLuint xfb, GLuint index, GLuint buffer) {
    DSA_TF_FN(glTransformFeedbackBufferBase, transformFeedbackBufferBase(xfb, index, buffer))
}
void APIENTRY glTransformFeedbackBufferRange(GLuint xfb, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size) {
    DSA_TF_FN(glTransformFeedbackBufferRange, transformFeedbackBufferRange(xfb, index, buffer, offset, size))
}
void APIENTRY glGetTransformFeedbackiv(GLuint xfb, GLenum pname, GLint* param) {
    DSA_TF_FN(glGetTransformFeedbackiv, getTransformFeedbackiv(xfb, pname, param))
}
void APIENTRY glGetTransformFeedbacki_v(GLuint xfb, GLenum pname, GLuint index, GLint* param) {
    DSA_TF_FN(glGetTransformFeedbacki_v, getTransformFeedbacki_v(xfb, pname, index, param))
}
void APIENTRY glGetTransformFeedbacki64_v(GLuint xfb, GLenum pname, GLuint index, GLint64* param) {
    DSA_TF_FN(glGetTransformFeedbacki64_v, getTransformFeedbacki64_v(xfb, pname, index, param))
}

#undef DSA_TF_FN

// ---------------------------------------------------------------------------
// Pass D — ClipControl, robustness, barriers, query buffer objects (15 functions)
// ---------------------------------------------------------------------------

void APIENTRY glClipControl(GLenum origin, GLenum depth) {
    auto* ctx = requireCurrentContext("glClipControl");
    if (!ctx) return;
    if (!ctx->clipControl(origin, depth)) return;
    markStateFunction(FunctionId::glClipControl, "ClipControl origin/depth mode set.");
}
GLenum APIENTRY glGetGraphicsResetStatus(void) {
    auto* ctx = requireCurrentContext("glGetGraphicsResetStatus");
    if (!ctx) return GL_NO_ERROR;
    GLenum result = ctx->getGraphicsResetStatus();
    markStateFunction(FunctionId::glGetGraphicsResetStatus, "GetGraphicsResetStatus (always GL_NO_ERROR on Metal).");
    return result;
}
void APIENTRY glReadnPixels(GLint x, GLint y, GLsizei width, GLsizei height,
                            GLenum format, GLenum type, GLsizei bufSize, void* data) {
    auto* ctx = requireCurrentContext("glReadnPixels");
    if (!ctx) return;
    if (!ctx->readnPixels(x, y, width, height, format, type, bufSize, data)) return;
    markFramebufferFunction(FunctionId::glReadnPixels, "ReadnPixels robustness delegate.");
}
void APIENTRY glGetnUniformfv(GLuint program, GLint location, GLsizei bufSize, GLfloat* params) {
    auto* ctx = requireCurrentContext("glGetnUniformfv");
    if (!ctx) return;
    if (!ctx->getnUniformfv(program, location, bufSize, params)) return;
    markProgramFunction(FunctionId::glGetnUniformfv, "GetnUniformfv robustness delegate.");
}
void APIENTRY glGetnUniformiv(GLuint program, GLint location, GLsizei bufSize, GLint* params) {
    auto* ctx = requireCurrentContext("glGetnUniformiv");
    if (!ctx) return;
    if (!ctx->getnUniformiv(program, location, bufSize, params)) return;
    markProgramFunction(FunctionId::glGetnUniformiv, "GetnUniformiv robustness delegate.");
}
void APIENTRY glGetnUniformuiv(GLuint program, GLint location, GLsizei bufSize, GLuint* params) {
    auto* ctx = requireCurrentContext("glGetnUniformuiv");
    if (!ctx) return;
    if (!ctx->getnUniformuiv(program, location, bufSize, params)) return;
    markProgramFunction(FunctionId::glGetnUniformuiv, "GetnUniformuiv robustness delegate.");
}
void APIENTRY glGetnUniformdv(GLuint program, GLint location, GLsizei bufSize, GLdouble* params) {
    auto* ctx = requireCurrentContext("glGetnUniformdv");
    if (!ctx) return;
    if (!ctx->getnUniformdv(program, location, bufSize, params)) return;
    markProgramFunction(FunctionId::glGetnUniformdv, "GetnUniformdv robustness delegate.");
}
void APIENTRY glGetnTexImage(GLenum target, GLint level, GLenum format, GLenum type,
                             GLsizei bufSize, void* pixels) {
    auto* ctx = requireCurrentContext("glGetnTexImage");
    if (!ctx) return;
    if (!ctx->getnTexImage(target, level, format, type, bufSize, pixels)) return;
    markTextureFunction(FunctionId::glGetnTexImage, "GetnTexImage robustness stub.");
}
void APIENTRY glGetnCompressedTexImage(GLenum target, GLint lod, GLsizei bufSize, void* pixels) {
    auto* ctx = requireCurrentContext("glGetnCompressedTexImage");
    if (!ctx) return;
    if (!ctx->getnCompressedTexImage(target, lod, bufSize, pixels)) return;
    markTextureFunction(FunctionId::glGetnCompressedTexImage, "GetnCompressedTexImage robustness stub.");
}
void APIENTRY glMemoryBarrierByRegion(GLbitfield barriers) {
    auto* ctx = requireCurrentContext("glMemoryBarrierByRegion");
    if (!ctx) return;
    if (!ctx->memoryBarrierByRegion(barriers)) return;
    markStateFunction(FunctionId::glMemoryBarrierByRegion, "MemoryBarrierByRegion no-op (Metal handles ordering).");
}
void APIENTRY glTextureBarrier(void) {
    auto* ctx = requireCurrentContext("glTextureBarrier");
    if (!ctx) return;
    if (!ctx->textureBarrier()) return;
    markStateFunction(FunctionId::glTextureBarrier, "TextureBarrier no-op hint.");
}
// GL_EXT_shader_framebuffer_fetch_non_coherent: FramebufferFetchBarrierEXT
// makes the framebuffer writes made before it, by any command, visible to
// the fragment shader reads of the framebuffer that follow. A fragment
// function reads its colour attachments in the order the primitives are
// drawn, a render pass begins from what the earlier passes, clears and
// copies stored, and a clear kept for a later pass is that pass's load
// action: every read is coherent (the extension's issue 9 lets an
// implementation make every output coherent), so the command has nothing
// to do. appglGetProcAddress resolves it only while
// extensions::extShaderFramebufferFetchNonCoherentRequested() is true;
// while it is false a call through the exported symbol returns at once.
void APIENTRY glFramebufferFetchBarrierEXT(void) {
    if (!extensions::extShaderFramebufferFetchNonCoherentRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glFramebufferFetchBarrierEXT");
    if (!ctx) return;
    markStateFunction(FunctionId::glFramebufferFetchBarrierEXT,
                      "FramebufferFetchBarrierEXT: the reads are coherent.");
}
// GL_NV_primitive_restart: PrimitiveRestartNV restarts the primitive
// between Begin and End (End, then Begin with the same mode) and is
// INVALID_OPERATION outside them; PrimitiveRestartIndexNV sets the
// restart index of section 10.3.6, executes at once while a display list
// is compiled and is INVALID_OPERATION between the execution of Begin
// and End. appglGetProcAddress resolves both only while
// extensions::nvPrimitiveRestartAvailable() is true; while it is false a
// call through the exported symbol returns at once.
void APIENTRY glPrimitiveRestartNV(void) {
    if (!extensions::nvPrimitiveRestartAvailable()) {
        return;
    }
    auto* ctx = requireCurrentContext("glPrimitiveRestartNV");
    if (!ctx) return;
    ctx->primitiveRestartCompat();
    markStateFunction(FunctionId::glPrimitiveRestartNV,
                      "PrimitiveRestartNV restarts the primitive.");
}
void APIENTRY glPrimitiveRestartIndexNV(GLuint index) {
    if (!extensions::nvPrimitiveRestartAvailable()) {
        return;
    }
    auto* ctx = requireCurrentContext("glPrimitiveRestartIndexNV");
    if (!ctx) return;
    ctx->primitiveRestartIndexCompat(index, "glPrimitiveRestartIndexNV");
    markStateFunction(FunctionId::glPrimitiveRestartIndexNV,
                      "PrimitiveRestartIndexNV sets the restart index.");
}
// GL_ARB_sample_locations: the programmable sample locations of a
// framebuffer (GLContextFramebuffer.inc.mm) and the evaluation of the depth
// buffer's values at them. appglGetProcAddress resolves the three only while
// extensions::arbSampleLocationsRequested() is true; while it is false a
// call through the exported symbol returns at once.
void APIENTRY glFramebufferSampleLocationsfvARB(GLenum target, GLuint start, GLsizei count, const GLfloat* v) {
    if (!extensions::arbSampleLocationsRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glFramebufferSampleLocationsfvARB");
    if (!ctx) return;
    if (ctx->framebufferSampleLocationsfv(target, start, count, v)) {
        markStateFunction(FunctionId::glFramebufferSampleLocationsfvARB,
                          "FramebufferSampleLocationsfvARB sets programmable sample locations.");
    }
}
void APIENTRY glNamedFramebufferSampleLocationsfvARB(GLuint framebuffer, GLuint start, GLsizei count, const GLfloat* v) {
    if (!extensions::arbSampleLocationsRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glNamedFramebufferSampleLocationsfvARB");
    if (!ctx) return;
    if (ctx->namedFramebufferSampleLocationsfv(framebuffer, start, count, v)) {
        markStateFunction(FunctionId::glNamedFramebufferSampleLocationsfvARB,
                          "NamedFramebufferSampleLocationsfvARB sets programmable sample locations.");
    }
}
void APIENTRY glEvaluateDepthValuesARB(void) {
    if (!extensions::arbSampleLocationsRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glEvaluateDepthValuesARB");
    if (!ctx) return;
    if (ctx->evaluateDepthValues()) {
        markStateFunction(FunctionId::glEvaluateDepthValuesARB,
                          "EvaluateDepthValuesARB: stored depth values are per sample.");
    }
}
// GL_EXT_window_rectangles: the window rectangles of the scissor group
// (GLContextState.inc.mm). appglGetProcAddress resolves the command only
// while extensions::extWindowRectanglesRequested() is true; while it is false
// a call through the exported symbol returns at once.
void APIENTRY glWindowRectanglesEXT(GLenum mode, GLsizei count, const GLint* box) {
    if (!extensions::extWindowRectanglesRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glWindowRectanglesEXT");
    if (!ctx) return;
    if (ctx->setWindowRectangles(mode, count, box)) {
        markStateFunction(FunctionId::glWindowRectanglesEXT,
                          "WindowRectanglesEXT sets the window rectangles.");
    }
}
// GL_NV_viewport_swizzle: the swizzle of each viewport of the viewport group
// (GLContextState.inc.mm). appglGetProcAddress resolves the command only while
// extensions::nvViewportSwizzleRequested() is true; while it is false a call
// through the exported symbol returns at once.
void APIENTRY glViewportSwizzleNV(GLuint index, GLenum swizzlex, GLenum swizzley,
                                  GLenum swizzlez, GLenum swizzlew) {
    if (!extensions::nvViewportSwizzleRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glViewportSwizzleNV");
    if (!ctx) return;
    if (ctx->setViewportSwizzle(index, swizzlex, swizzley, swizzlez, swizzlew)) {
        markStateFunction(FunctionId::glViewportSwizzleNV,
                          "ViewportSwizzleNV sets a viewport's swizzle.");
    }
}
// GL_EXT_depth_bounds_test: the bounds of the depth bounds test
// (GLContextState.inc.mm). appglGetProcAddress resolves the command only
// while extensions::extDepthBoundsTestRequested() is true; while it is false
// a call through the exported symbol returns at once.
void APIENTRY glDepthBoundsEXT(GLclampd zmin, GLclampd zmax) {
    if (!extensions::extDepthBoundsTestRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glDepthBoundsEXT");
    if (!ctx) return;
    if (ctx->setDepthBounds(zmin, zmax)) {
        markStateFunction(FunctionId::glDepthBoundsEXT,
                          "DepthBoundsEXT sets the depth bounds.");
    }
}
// GL_EXT_shader_image_load_store: BindImageTextureEXT and MemoryBarrierEXT
// are BindImageTexture and MemoryBarrier (GL 4.6 sections 8.26 and 7.13.2)
// under the extension's names: the same units, formats, barrier bits and
// errors, the image unit format taken as the int the extension passes.
// appglGetProcAddress resolves the two commands only while
// extensions::extShaderImageLoadStoreRequested() is true; while it is false a
// call through an exported symbol returns at once.
void APIENTRY glBindImageTextureEXT(GLuint index, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLint format) {
    if (!extensions::extShaderImageLoadStoreRequested()) {
        return;
    }
    auto* context = requireCurrentContext("glBindImageTextureEXT");
    if (context == nullptr) {
        return;
    }
    if (context->bindImageTexture(index, texture, level, layered, layer, access, static_cast<GLenum>(format))) {
        markTextureFunction(FunctionId::glBindImageTextureEXT,
                            "BindImageTextureEXT binds an image unit as BindImageTexture does.");
    }
}
void APIENTRY glMemoryBarrierEXT(GLbitfield barriers) {
    if (!extensions::extShaderImageLoadStoreRequested()) {
        return;
    }
    auto* ctx = requireCurrentContext("glMemoryBarrierEXT");
    if (!ctx) return;
    if (ctx->memoryBarrier(barriers)) {
        markStateFunction(FunctionId::glMemoryBarrierEXT,
                          "MemoryBarrierEXT orders memory accesses as MemoryBarrier does.");
    }
}
void APIENTRY glGetQueryBufferObjectiv(GLuint id, GLuint buffer, GLenum pname, GLintptr offset) {
    auto* ctx = requireCurrentContext("glGetQueryBufferObjectiv");
    if (!ctx) return;
    if (!ctx->getQueryBufferObjectiv(id, buffer, pname, offset)) return;
    markStateFunction(FunctionId::glGetQueryBufferObjectiv, "GetQueryBufferObjectiv stub.");
}
void APIENTRY glGetQueryBufferObjectuiv(GLuint id, GLuint buffer, GLenum pname, GLintptr offset) {
    auto* ctx = requireCurrentContext("glGetQueryBufferObjectuiv");
    if (!ctx) return;
    if (!ctx->getQueryBufferObjectuiv(id, buffer, pname, offset)) return;
    markStateFunction(FunctionId::glGetQueryBufferObjectuiv, "GetQueryBufferObjectuiv stub.");
}
void APIENTRY glGetQueryBufferObjecti64v(GLuint id, GLuint buffer, GLenum pname, GLintptr offset) {
    auto* ctx = requireCurrentContext("glGetQueryBufferObjecti64v");
    if (!ctx) return;
    if (!ctx->getQueryBufferObjecti64v(id, buffer, pname, offset)) return;
    markStateFunction(FunctionId::glGetQueryBufferObjecti64v, "GetQueryBufferObjecti64v stub.");
}
void APIENTRY glGetQueryBufferObjectui64v(GLuint id, GLuint buffer, GLenum pname, GLintptr offset) {
    auto* ctx = requireCurrentContext("glGetQueryBufferObjectui64v");
    if (!ctx) return;
    if (!ctx->getQueryBufferObjectui64v(id, buffer, pname, offset)) return;
    markStateFunction(FunctionId::glGetQueryBufferObjectui64v, "GetQueryBufferObjectui64v stub.");
}

// ---------------------------------------------------------------------------
// Pass E — GL 4.6 (4 functions)
// ---------------------------------------------------------------------------

void APIENTRY glMultiDrawArraysIndirectCount(GLenum mode, const void* indirect,
                                              GLintptr drawcount, GLsizei maxdrawcount, GLsizei stride) {
    auto* ctx = requireCurrentContext("glMultiDrawArraysIndirectCount");
    if (!ctx) return;
    if (!ctx->multiDrawArraysIndirectCount(mode, indirect, drawcount, maxdrawcount, stride)) return;
    markDrawFunction(FunctionId::glMultiDrawArraysIndirectCount, "MultiDrawArraysIndirectCount (GPU-sourced count).");
}
void APIENTRY glMultiDrawElementsIndirectCount(GLenum mode, GLenum type, const void* indirect,
                                                GLintptr drawcount, GLsizei maxdrawcount, GLsizei stride) {
    auto* ctx = requireCurrentContext("glMultiDrawElementsIndirectCount");
    if (!ctx) return;
    if (!ctx->multiDrawElementsIndirectCount(mode, type, indirect, drawcount, maxdrawcount, stride)) return;
    markDrawFunction(FunctionId::glMultiDrawElementsIndirectCount, "MultiDrawElementsIndirectCount (GPU-sourced count).");
}
void APIENTRY glSpecializeShader(GLuint shader, const GLchar* pEntryPoint,
                                  GLuint numSpecializationConstants,
                                  const GLuint* pConstantIndex, const GLuint* pConstantValue) {
    auto* ctx = requireCurrentContext("glSpecializeShader");
    if (!ctx) return;
    if (!ctx->specializeShader(shader, pEntryPoint, numSpecializationConstants, pConstantIndex, pConstantValue)) return;
    markShaderFunction(FunctionId::glSpecializeShader, "SpecializeShader SPIR-V stub.");
}
void APIENTRY glPolygonOffsetClamp(GLfloat factor, GLfloat units, GLfloat clamp) {
    auto* ctx = requireCurrentContext("glPolygonOffsetClamp");
    if (!ctx) return;
    if (!ctx->polygonOffsetClamp(factor, units, clamp)) return;
    markStateFunction(FunctionId::glPolygonOffsetClamp, "PolygonOffsetClamp extends PolygonOffset with clamp.");
}

// ---------------------------------------------------------------------------
// GL_EXT_mesh_shader drawing commands (4 functions)
// ---------------------------------------------------------------------------

void APIENTRY glDrawMeshTasksEXT(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z) {
    auto* ctx = requireCurrentContext("glDrawMeshTasksEXT");
    if (!ctx) return;
    if (!ctx->drawMeshTasks(num_groups_x, num_groups_y, num_groups_z)) return;
    markDrawFunction(FunctionId::glDrawMeshTasksEXT, "DrawMeshTasksEXT draws the current mesh pipeline program.");
}
void APIENTRY glDrawMeshTasksIndirectEXT(GLintptr indirect) {
    auto* ctx = requireCurrentContext("glDrawMeshTasksIndirectEXT");
    if (!ctx) return;
    if (!ctx->drawMeshTasksIndirect(indirect)) return;
    markDrawFunction(FunctionId::glDrawMeshTasksIndirectEXT, "DrawMeshTasksIndirectEXT reads its record on the CPU.");
}
void APIENTRY glMultiDrawMeshTasksIndirectEXT(GLintptr indirect, GLsizei drawcount, GLsizei stride) {
    auto* ctx = requireCurrentContext("glMultiDrawMeshTasksIndirectEXT");
    if (!ctx) return;
    if (!ctx->multiDrawMeshTasksIndirect(indirect, drawcount, stride)) return;
    markDrawFunction(FunctionId::glMultiDrawMeshTasksIndirectEXT,
                     "MultiDrawMeshTasksIndirectEXT draws one record at a time.");
}
void APIENTRY glMultiDrawMeshTasksIndirectCountEXT(GLintptr indirect, GLintptr drawcount,
                                                   GLsizei maxdrawcount, GLsizei stride) {
    auto* ctx = requireCurrentContext("glMultiDrawMeshTasksIndirectCountEXT");
    if (!ctx) return;
    if (!ctx->multiDrawMeshTasksIndirectCount(indirect, drawcount, maxdrawcount, stride)) return;
    markDrawFunction(FunctionId::glMultiDrawMeshTasksIndirectCountEXT,
                     "MultiDrawMeshTasksIndirectCountEXT reads its draw count on the CPU.");
}

// GL_EXT_separate_shader_objects (GLContext, GLContextShaderProgramQuery.inc.mm),
// resolved by appglGetProcAddress only while
// extensions::extSeparateShaderObjectsRequested() is true.
void APIENTRY glUseShaderProgramEXT(GLenum type, GLuint program) {
    auto* ctx = requireCurrentContext("glUseShaderProgramEXT");
    if (!ctx) return;
    if (ctx->useShaderProgramEXT(type, program)) {
        markProgramFunction(FunctionId::glUseShaderProgramEXT,
                            "UseShaderProgramEXT sets the program of one stage.");
    }
}
void APIENTRY glActiveProgramEXT(GLuint program) {
    auto* ctx = requireCurrentContext("glActiveProgramEXT");
    if (!ctx) return;
    if (ctx->activeProgramEXT(program)) {
        markProgramFunction(FunctionId::glActiveProgramEXT,
                            "ActiveProgramEXT sets the program the Uniform commands update.");
    }
}
// The command sequence of the extension's section 2.20.2: create the shader,
// load the string, compile, create the program, attach, link and detach the
// shader when it compiled, append the shader's info log to the program's,
// delete the shader and return the program (zero only when the shader
// cannot be created). The extension does not make the program separable.
// The command is executed at once, not compiled into a display list.
GLuint APIENTRY glCreateShaderProgramEXT(GLenum type, const GLchar* string) {
    auto* ctx = requireCurrentContext("glCreateShaderProgramEXT");
    if (!ctx || !ctx->extSeparateShaderObjectsAvailable()) return 0;
    const GLuint shader = ctx->createShader(type);
    if (shader == 0) {
        // createShader generated the error for the type.
        return 0;
    }
    const GLchar* const strings[1] = {string};
    ctx->shaderSource(shader, 1, strings, nullptr);
    ctx->compileShader(shader);
    GLint compiled = 0;
    ctx->getShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    const GLuint program = ctx->createProgram();
    if (compiled) {
        ctx->attachShader(program, shader);
        ctx->linkProgram(program);
        ctx->detachShader(program, shader);
    }
    const GLShaderObject* shaderObject = ctx->objects().shaders().get(shader);
    GLProgramObject* programObject = ctx->objects().programs().get(program);
    if (shaderObject != nullptr && programObject != nullptr &&
        !shaderObject->compileLog.empty()) {
        if (!programObject->linkLog.empty() && programObject->linkLog.back() != '\n') {
            programObject->linkLog += '\n';
        }
        programObject->linkLog += shaderObject->compileLog;
    }
    ctx->deleteShader(shader);
    markProgramFunction(FunctionId::glCreateShaderProgramEXT,
                        "CreateShaderProgramEXT creates, compiles and links one shader.");
    return program;
}

// GL_ARB_vertex_program and GL_ARB_fragment_program: the program object
// commands (GLContext, GLContextAssemblyPrograms.inc.mm). The double forms
// narrow to the single-precision parameters the program objects keep.
void APIENTRY glProgramStringARB(GLenum target, GLenum format, GLsizei len, const void* string) {
    auto* ctx = requireCurrentContext("glProgramStringARB");
    if (!ctx) return;
    ctx->programStringARB(target, format, len, string);
}
void APIENTRY glBindProgramARB(GLenum target, GLuint program) {
    auto* ctx = requireCurrentContext("glBindProgramARB");
    if (!ctx) return;
    ctx->bindProgramARB(target, program);
}
void APIENTRY glDeleteProgramsARB(GLsizei n, const GLuint* programs) {
    auto* ctx = requireCurrentContext("glDeleteProgramsARB");
    if (!ctx) return;
    ctx->deleteProgramsARB(n, programs);
}
void APIENTRY glGenProgramsARB(GLsizei n, GLuint* programs) {
    auto* ctx = requireCurrentContext("glGenProgramsARB");
    if (!ctx) return;
    ctx->genProgramsARB(n, programs);
}
GLboolean APIENTRY glIsProgramARB(GLuint program) {
    auto* ctx = requireCurrentContext("glIsProgramARB");
    if (!ctx) return GL_FALSE;
    return ctx->isProgramARB(program);
}
void APIENTRY glProgramEnvParameter4dARB(GLenum target, GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* ctx = requireCurrentContext("glProgramEnvParameter4dARB");
    if (!ctx) return;
    const GLfloat values[4] = {static_cast<GLfloat>(x), static_cast<GLfloat>(y),
                               static_cast<GLfloat>(z), static_cast<GLfloat>(w)};
    ctx->programEnvParameterARB(target, index, values);
}
void APIENTRY glProgramEnvParameter4dvARB(GLenum target, GLuint index, const GLdouble* params) {
    auto* ctx = requireCurrentContext("glProgramEnvParameter4dvARB");
    if (!ctx || params == nullptr) return;
    const GLfloat values[4] = {static_cast<GLfloat>(params[0]), static_cast<GLfloat>(params[1]),
                               static_cast<GLfloat>(params[2]), static_cast<GLfloat>(params[3])};
    ctx->programEnvParameterARB(target, index, values);
}
void APIENTRY glProgramEnvParameter4fARB(GLenum target, GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    auto* ctx = requireCurrentContext("glProgramEnvParameter4fARB");
    if (!ctx) return;
    const GLfloat values[4] = {x, y, z, w};
    ctx->programEnvParameterARB(target, index, values);
}
void APIENTRY glProgramEnvParameter4fvARB(GLenum target, GLuint index, const GLfloat* params) {
    auto* ctx = requireCurrentContext("glProgramEnvParameter4fvARB");
    if (!ctx || params == nullptr) return;
    ctx->programEnvParameterARB(target, index, params);
}
void APIENTRY glProgramLocalParameter4dARB(GLenum target, GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* ctx = requireCurrentContext("glProgramLocalParameter4dARB");
    if (!ctx) return;
    const GLfloat values[4] = {static_cast<GLfloat>(x), static_cast<GLfloat>(y),
                               static_cast<GLfloat>(z), static_cast<GLfloat>(w)};
    ctx->programLocalParameterARB(target, index, values);
}
void APIENTRY glProgramLocalParameter4dvARB(GLenum target, GLuint index, const GLdouble* params) {
    auto* ctx = requireCurrentContext("glProgramLocalParameter4dvARB");
    if (!ctx || params == nullptr) return;
    const GLfloat values[4] = {static_cast<GLfloat>(params[0]), static_cast<GLfloat>(params[1]),
                               static_cast<GLfloat>(params[2]), static_cast<GLfloat>(params[3])};
    ctx->programLocalParameterARB(target, index, values);
}
void APIENTRY glProgramLocalParameter4fARB(GLenum target, GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    auto* ctx = requireCurrentContext("glProgramLocalParameter4fARB");
    if (!ctx) return;
    const GLfloat values[4] = {x, y, z, w};
    ctx->programLocalParameterARB(target, index, values);
}
void APIENTRY glProgramLocalParameter4fvARB(GLenum target, GLuint index, const GLfloat* params) {
    auto* ctx = requireCurrentContext("glProgramLocalParameter4fvARB");
    if (!ctx || params == nullptr) return;
    ctx->programLocalParameterARB(target, index, params);
}
void APIENTRY glGetProgramEnvParameterdvARB(GLenum target, GLuint index, GLdouble* params) {
    auto* ctx = requireCurrentContext("glGetProgramEnvParameterdvARB");
    if (!ctx) return;
    GLfloat values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (ctx->getProgramEnvParameterARB(target, index, values) && params != nullptr) {
        for (int c = 0; c < 4; ++c) params[c] = static_cast<GLdouble>(values[c]);
    }
}
void APIENTRY glGetProgramEnvParameterfvARB(GLenum target, GLuint index, GLfloat* params) {
    auto* ctx = requireCurrentContext("glGetProgramEnvParameterfvARB");
    if (!ctx) return;
    (void)ctx->getProgramEnvParameterARB(target, index, params);
}
void APIENTRY glGetProgramLocalParameterdvARB(GLenum target, GLuint index, GLdouble* params) {
    auto* ctx = requireCurrentContext("glGetProgramLocalParameterdvARB");
    if (!ctx) return;
    GLfloat values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (ctx->getProgramLocalParameterARB(target, index, values) && params != nullptr) {
        for (int c = 0; c < 4; ++c) params[c] = static_cast<GLdouble>(values[c]);
    }
}
void APIENTRY glGetProgramLocalParameterfvARB(GLenum target, GLuint index, GLfloat* params) {
    auto* ctx = requireCurrentContext("glGetProgramLocalParameterfvARB");
    if (!ctx) return;
    (void)ctx->getProgramLocalParameterARB(target, index, params);
}
void APIENTRY glGetProgramivARB(GLenum target, GLenum pname, GLint* params) {
    auto* ctx = requireCurrentContext("glGetProgramivARB");
    if (!ctx) return;
    ctx->getProgramivARB(target, pname, params);
}
void APIENTRY glGetProgramStringARB(GLenum target, GLenum pname, void* string) {
    auto* ctx = requireCurrentContext("glGetProgramStringARB");
    if (!ctx) return;
    ctx->getProgramStringARB(target, pname, string);
}

// GL_EXT_direct_state_access: the program commands that name their program
// object (GLContextAssemblyPrograms.inc.mm). The double forms narrow to the
// single-precision parameters the program objects keep.
void APIENTRY glNamedProgramStringEXT(GLuint program, GLenum target, GLenum format, GLsizei len, const void* string) {
    auto* ctx = requireCurrentContext("glNamedProgramStringEXT");
    if (!ctx) return;
    ctx->namedProgramStringEXT(program, target, format, len, string);
}
void APIENTRY glNamedProgramLocalParameter4dEXT(GLuint program, GLenum target, GLuint index, GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* ctx = requireCurrentContext("glNamedProgramLocalParameter4dEXT");
    if (!ctx) return;
    const GLfloat values[4] = {static_cast<GLfloat>(x), static_cast<GLfloat>(y),
                               static_cast<GLfloat>(z), static_cast<GLfloat>(w)};
    ctx->namedProgramLocalParameterEXT(program, target, index, values);
}
void APIENTRY glNamedProgramLocalParameter4dvEXT(GLuint program, GLenum target, GLuint index, const GLdouble* params) {
    auto* ctx = requireCurrentContext("glNamedProgramLocalParameter4dvEXT");
    if (!ctx || params == nullptr) return;
    const GLfloat values[4] = {static_cast<GLfloat>(params[0]), static_cast<GLfloat>(params[1]),
                               static_cast<GLfloat>(params[2]), static_cast<GLfloat>(params[3])};
    ctx->namedProgramLocalParameterEXT(program, target, index, values);
}
void APIENTRY glNamedProgramLocalParameter4fEXT(GLuint program, GLenum target, GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    auto* ctx = requireCurrentContext("glNamedProgramLocalParameter4fEXT");
    if (!ctx) return;
    const GLfloat values[4] = {x, y, z, w};
    ctx->namedProgramLocalParameterEXT(program, target, index, values);
}
void APIENTRY glNamedProgramLocalParameter4fvEXT(GLuint program, GLenum target, GLuint index, const GLfloat* params) {
    auto* ctx = requireCurrentContext("glNamedProgramLocalParameter4fvEXT");
    if (!ctx || params == nullptr) return;
    ctx->namedProgramLocalParameterEXT(program, target, index, params);
}
void APIENTRY glGetNamedProgramLocalParameterdvEXT(GLuint program, GLenum target, GLuint index, GLdouble* params) {
    auto* ctx = requireCurrentContext("glGetNamedProgramLocalParameterdvEXT");
    if (!ctx) return;
    GLfloat values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (ctx->getNamedProgramLocalParameterEXT(program, target, index, values) && params != nullptr) {
        for (int c = 0; c < 4; ++c) params[c] = static_cast<GLdouble>(values[c]);
    }
}
void APIENTRY glGetNamedProgramLocalParameterfvEXT(GLuint program, GLenum target, GLuint index, GLfloat* params) {
    auto* ctx = requireCurrentContext("glGetNamedProgramLocalParameterfvEXT");
    if (!ctx) return;
    (void)ctx->getNamedProgramLocalParameterEXT(program, target, index, params);
}
void APIENTRY glGetNamedProgramivEXT(GLuint program, GLenum target, GLenum pname, GLint* params) {
    auto* ctx = requireCurrentContext("glGetNamedProgramivEXT");
    if (!ctx) return;
    ctx->getNamedProgramivEXT(program, target, pname, params);
}
void APIENTRY glGetNamedProgramStringEXT(GLuint program, GLenum target, GLenum pname, void* string) {
    auto* ctx = requireCurrentContext("glGetNamedProgramStringEXT");
    if (!ctx) return;
    ctx->getNamedProgramStringEXT(program, target, pname, string);
}

// ---------------------------------------------------------------------------
// GL_ARB_shader_objects generic object commands (6 functions), resolved by
// appglGetProcAddress only while extensions::arbShaderObjectsRequested() is
// true. A handle carries the 32-bit name of a shader or program object (the
// handle type is a pointer on this platform). The extension's section 2.5:
// a handle that names no shader or program object is INVALID_VALUE; its
// section 6.1.12: a parameter or a command the object's type does not have
// is INVALID_OPERATION, and nothing is written on an error.
// ---------------------------------------------------------------------------

namespace {
constexpr GLenum kProgramObjectArb = 0x8B40;
constexpr GLenum kShaderObjectArb = 0x8B48;
constexpr GLenum kObjectTypeArb = 0x8B4E;
constexpr GLenum kObjectSubtypeArb = 0x8B4F;
constexpr GLenum kObjectDeleteStatusArb = 0x8B80;
constexpr GLenum kObjectCompileStatusArb = 0x8B81;
constexpr GLenum kObjectLinkStatusArb = 0x8B82;
constexpr GLenum kObjectValidateStatusArb = 0x8B83;
constexpr GLenum kObjectInfoLogLengthArb = 0x8B84;
constexpr GLenum kObjectAttachedObjectsArb = 0x8B85;
constexpr GLenum kObjectActiveUniformsArb = 0x8B86;
constexpr GLenum kObjectActiveUniformMaxLengthArb = 0x8B87;
constexpr GLenum kObjectShaderSourceLengthArb = 0x8B88;

GLuint shaderObjectName(GLhandleARB handle) {
    return static_cast<GLuint>(reinterpret_cast<std::uintptr_t>(handle));
}

GLhandleARB shaderObjectHandle(GLuint name) {
    return reinterpret_cast<GLhandleARB>(static_cast<std::uintptr_t>(name));
}

// While the launch flag is off the six commands return at once, with no
// error and no state, as for a command the library does not have.
bool shaderObjectCommandsOff() {
    return !extensions::arbShaderObjectsRequested();
}

// ARB_shader_objects section 6.1.12: the value of an object parameter, or
// the error the parameter takes for an object of that type. Shader and
// program objects share the core parameter names of the same values.
bool shaderObjectParameter(const char* label, GLhandleARB obj, GLenum pname, GLint& value) {
    const GLuint name = shaderObjectName(obj);
    const bool isShader = name != 0 && glIsShader(name) == GL_TRUE;
    const bool isProgram = name != 0 && !isShader && glIsProgram(name) == GL_TRUE;
    auto* ctx = requireCurrentContext(label);
    if (ctx == nullptr) {
        return false;
    }
    if (!isShader && !isProgram) {
        ctx->pushError(GL_INVALID_VALUE, label, "the handle names no shader or program object");
        return false;
    }
    switch (pname) {
        case kObjectTypeArb:
            value = static_cast<GLint>(isShader ? kShaderObjectArb : kProgramObjectArb);
            return true;
        case kObjectSubtypeArb:
            if (!isShader) {
                break;
            }
            glGetShaderiv(name, GL_SHADER_TYPE, &value);
            return true;
        case kObjectDeleteStatusArb:
        case kObjectInfoLogLengthArb:
            if (isShader) {
                glGetShaderiv(name, pname, &value);
            } else {
                glGetProgramiv(name, pname, &value);
            }
            return true;
        case kObjectCompileStatusArb:
        case kObjectShaderSourceLengthArb:
            if (!isShader) {
                break;
            }
            glGetShaderiv(name, pname, &value);
            return true;
        case kObjectLinkStatusArb:
        case kObjectValidateStatusArb:
        case kObjectAttachedObjectsArb:
        case kObjectActiveUniformsArb:
        case kObjectActiveUniformMaxLengthArb:
            if (!isProgram) {
                break;
            }
            glGetProgramiv(name, pname, &value);
            return true;
        default:
            ctx->pushError(GL_INVALID_ENUM, label, "pname is not an object parameter");
            return false;
    }
    ctx->pushError(GL_INVALID_OPERATION, label, "the object has no such parameter");
    return false;
}
}  // namespace

void APIENTRY glDeleteObjectARB(GLhandleARB obj) {
    if (shaderObjectCommandsOff()) {
        return;
    }
    const GLuint name = shaderObjectName(obj);
    // DeleteObjectARB silently ignores the value zero.
    if (name == 0) {
        return;
    }
    if (glIsShader(name) == GL_TRUE) {
        glDeleteShader(name);
        return;
    }
    if (glIsProgram(name) == GL_TRUE) {
        glDeleteProgram(name);
        return;
    }
    if (auto* ctx = requireCurrentContext("glDeleteObjectARB")) {
        ctx->pushError(GL_INVALID_VALUE, "glDeleteObjectARB",
                       "the handle names no shader or program object");
    }
}

GLhandleARB APIENTRY glGetHandleARB(GLenum pname) {
    if (shaderObjectCommandsOff()) {
        return shaderObjectHandle(0);
    }
    // Section 6.1.12: PROGRAM_OBJECT_ARB names the program object in use.
    if (pname != kProgramObjectArb) {
        if (auto* ctx = requireCurrentContext("glGetHandleARB")) {
            ctx->pushError(GL_INVALID_ENUM, "glGetHandleARB", "pname is not a state item");
        }
        return shaderObjectHandle(0);
    }
    GLint program = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    return shaderObjectHandle(static_cast<GLuint>(program));
}

void APIENTRY glGetObjectParameterivARB(GLhandleARB obj, GLenum pname, GLint* params) {
    if (shaderObjectCommandsOff()) {
        return;
    }
    GLint value = 0;
    if (shaderObjectParameter("glGetObjectParameterivARB", obj, pname, value) && params != nullptr) {
        params[0] = value;
    }
}

void APIENTRY glGetObjectParameterfvARB(GLhandleARB obj, GLenum pname, GLfloat* params) {
    if (shaderObjectCommandsOff()) {
        return;
    }
    GLint value = 0;
    if (shaderObjectParameter("glGetObjectParameterfvARB", obj, pname, value) && params != nullptr) {
        params[0] = static_cast<GLfloat>(value);
    }
}

void APIENTRY glGetInfoLogARB(GLhandleARB obj, GLsizei maxLength, GLsizei* length, GLcharARB* infoLog) {
    if (shaderObjectCommandsOff()) {
        return;
    }
    const GLuint name = shaderObjectName(obj);
    if (name != 0 && glIsShader(name) == GL_TRUE) {
        glGetShaderInfoLog(name, maxLength, length, infoLog);
        return;
    }
    if (name != 0 && glIsProgram(name) == GL_TRUE) {
        glGetProgramInfoLog(name, maxLength, length, infoLog);
        return;
    }
    if (auto* ctx = requireCurrentContext("glGetInfoLogARB")) {
        ctx->pushError(GL_INVALID_VALUE, "glGetInfoLogARB",
                       "the handle names no shader or program object");
    }
}

void APIENTRY glGetAttachedObjectsARB(GLhandleARB containerObj, GLsizei maxCount, GLsizei* count,
                                      GLhandleARB* obj) {
    if (shaderObjectCommandsOff()) {
        return;
    }
    const GLuint name = shaderObjectName(containerObj);
    auto* ctx = requireCurrentContext("glGetAttachedObjectsARB");
    if (ctx == nullptr) {
        return;
    }
    if (name == 0 || (glIsProgram(name) != GL_TRUE && glIsShader(name) != GL_TRUE)) {
        ctx->pushError(GL_INVALID_VALUE, "glGetAttachedObjectsARB",
                       "the handle names no shader or program object");
        return;
    }
    if (glIsProgram(name) != GL_TRUE) {
        ctx->pushError(GL_INVALID_OPERATION, "glGetAttachedObjectsARB",
                       "the container is not a program object");
        return;
    }
    if (maxCount < 0) {
        ctx->pushError(GL_INVALID_VALUE, "glGetAttachedObjectsARB", "maxCount is negative");
        return;
    }
    // The names the core query returns, each written as a handle.
    GLint attached = 0;
    glGetProgramiv(name, GL_ATTACHED_SHADERS, &attached);
    std::vector<GLuint> names(static_cast<std::size_t>(std::max<GLint>(attached, 0)) + 1u, 0u);
    GLsizei written = 0;
    glGetAttachedShaders(name, std::min<GLsizei>(maxCount, static_cast<GLsizei>(names.size())),
                         &written, names.data());
    if (obj != nullptr) {
        for (GLsizei i = 0; i < written; ++i) {
            obj[i] = shaderObjectHandle(names[static_cast<std::size_t>(i)]);
        }
    }
    if (count != nullptr) {
        *count = written;
    }
}

// ---------------------------------------------------------------------------
// GL_ARB_bindless_texture (16 functions), resolved by appglGetProcAddress only
// while extensions::bindlessTextureRequested() is true
// ---------------------------------------------------------------------------

GLuint64 APIENTRY glGetTextureHandleARB(GLuint texture) {
    auto* ctx = requireCurrentContext("glGetTextureHandleARB");
    if (!ctx) return 0;
    const GLuint64 handle = ctx->getTextureHandle(texture, 0, false);
    if (handle != 0) markTextureFunction(FunctionId::glGetTextureHandleARB, "GetTextureHandleARB names a texture with its own sampler state.");
    return handle;
}
GLuint64 APIENTRY glGetTextureSamplerHandleARB(GLuint texture, GLuint sampler) {
    auto* ctx = requireCurrentContext("glGetTextureSamplerHandleARB");
    if (!ctx) return 0;
    const GLuint64 handle = ctx->getTextureHandle(texture, sampler, true);
    if (handle != 0) markTextureFunction(FunctionId::glGetTextureSamplerHandleARB, "GetTextureSamplerHandleARB names a texture with a sampler object's state.");
    return handle;
}
void APIENTRY glMakeTextureHandleResidentARB(GLuint64 handle) {
    auto* ctx = requireCurrentContext("glMakeTextureHandleResidentARB");
    if (!ctx) return;
    if (ctx->makeTextureHandleResident(handle, true)) markTextureFunction(FunctionId::glMakeTextureHandleResidentARB, "Texture handle residency is tracked.");
}
void APIENTRY glMakeTextureHandleNonResidentARB(GLuint64 handle) {
    auto* ctx = requireCurrentContext("glMakeTextureHandleNonResidentARB");
    if (!ctx) return;
    if (ctx->makeTextureHandleResident(handle, false)) markTextureFunction(FunctionId::glMakeTextureHandleNonResidentARB, "Texture handle residency is tracked.");
}
GLuint64 APIENTRY glGetImageHandleARB(GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum format) {
    auto* ctx = requireCurrentContext("glGetImageHandleARB");
    if (!ctx) return 0;
    const GLuint64 handle = ctx->getImageHandle(texture, level, layered, layer, format);
    if (handle != 0) markTextureFunction(FunctionId::glGetImageHandleARB, "GetImageHandleARB names a level, layer and format of a texture.");
    return handle;
}
void APIENTRY glMakeImageHandleResidentARB(GLuint64 handle, GLenum access) {
    auto* ctx = requireCurrentContext("glMakeImageHandleResidentARB");
    if (!ctx) return;
    if (ctx->makeImageHandleResident(handle, access)) markTextureFunction(FunctionId::glMakeImageHandleResidentARB, "Image handle residency is tracked.");
}
void APIENTRY glMakeImageHandleNonResidentARB(GLuint64 handle) {
    auto* ctx = requireCurrentContext("glMakeImageHandleNonResidentARB");
    if (!ctx) return;
    if (ctx->makeImageHandleNonResident(handle)) markTextureFunction(FunctionId::glMakeImageHandleNonResidentARB, "Image handle residency is tracked.");
}
void APIENTRY glUniformHandleui64ARB(GLint location, GLuint64 value) {
    auto* ctx = requireCurrentContext("glUniformHandleui64ARB");
    if (!ctx) return;
    if (ctx->uniformHandle(0, false, location, 1, &value)) markProgramFunction(FunctionId::glUniformHandleui64ARB, "Handle uniforms are checked.");
}
void APIENTRY glUniformHandleui64vARB(GLint location, GLsizei count, const GLuint64* value) {
    auto* ctx = requireCurrentContext("glUniformHandleui64vARB");
    if (!ctx) return;
    if (ctx->uniformHandle(0, false, location, count, value)) markProgramFunction(FunctionId::glUniformHandleui64vARB, "Handle uniforms are checked.");
}
void APIENTRY glProgramUniformHandleui64ARB(GLuint program, GLint location, GLuint64 value) {
    auto* ctx = requireCurrentContext("glProgramUniformHandleui64ARB");
    if (!ctx) return;
    if (ctx->uniformHandle(program, true, location, 1, &value)) markProgramFunction(FunctionId::glProgramUniformHandleui64ARB, "Handle uniforms are checked.");
}
void APIENTRY glProgramUniformHandleui64vARB(GLuint program, GLint location, GLsizei count, const GLuint64* values) {
    auto* ctx = requireCurrentContext("glProgramUniformHandleui64vARB");
    if (!ctx) return;
    if (ctx->uniformHandle(program, true, location, count, values)) markProgramFunction(FunctionId::glProgramUniformHandleui64vARB, "Handle uniforms are checked.");
}
GLboolean APIENTRY glIsTextureHandleResidentARB(GLuint64 handle) {
    auto* ctx = requireCurrentContext("glIsTextureHandleResidentARB");
    if (!ctx) return GL_FALSE;
    return ctx->isTextureHandleResident(handle);
}
GLboolean APIENTRY glIsImageHandleResidentARB(GLuint64 handle) {
    auto* ctx = requireCurrentContext("glIsImageHandleResidentARB");
    if (!ctx) return GL_FALSE;
    return ctx->isImageHandleResident(handle);
}
void APIENTRY glVertexAttribL1ui64ARB(GLuint index, GLuint64EXT x) {
    auto* ctx = requireCurrentContext("glVertexAttribL1ui64ARB");
    if (!ctx) return;
    const GLuint64 v = x;
    if (ctx->vertexAttribL1ui64(index, &v)) markStateFunction(FunctionId::glVertexAttribL1ui64ARB, "64-bit vertex attribute value stored.");
}
void APIENTRY glVertexAttribL1ui64vARB(GLuint index, const GLuint64EXT* v) {
    auto* ctx = requireCurrentContext("glVertexAttribL1ui64vARB");
    if (!ctx) return;
    if (ctx->vertexAttribL1ui64(index, reinterpret_cast<const GLuint64*>(v))) markStateFunction(FunctionId::glVertexAttribL1ui64vARB, "64-bit vertex attribute value stored.");
}
void APIENTRY glGetVertexAttribLui64vARB(GLuint index, GLenum pname, GLuint64EXT* params) {
    auto* ctx = requireCurrentContext("glGetVertexAttribLui64vARB");
    if (!ctx) return;
    if (ctx->getVertexAttribLui64v(index, pname, reinterpret_cast<GLuint64*>(params))) markStateFunction(FunctionId::glGetVertexAttribLui64vARB, "64-bit vertex attribute value read back.");
}

}  // namespace impl

}  // namespace appgl

namespace {

bool appglIsValidAlphaTestFunc(GLenum func) {
    switch (func) {
        case GL_NEVER:
        case GL_LESS:
        case GL_EQUAL:
        case GL_LEQUAL:
        case GL_GREATER:
        case GL_NOTEQUAL:
        case GL_GEQUAL:
        case GL_ALWAYS:
            return true;
        default:
            return false;
    }
}

}  // namespace

extern "C" void APIENTRY glAlphaFunc(GLenum func, GLfloat ref) {
    appgl::GLContext* context = appgl::Runtime::shared().currentContext();
    if (context == nullptr) {
        appgl::Runtime::shared().recordBootstrapTrace("glAlphaFunc: no current context");
        return;
    }
    if (!appgl::appglCompatFeatureEnabled(appgl::AppGLCompatFeature::AlphaTest)) {
        appgl::Runtime::shared().recordFixedFunctionStub("glAlphaFunc");
        return;
    }
    // GL 4.6 compatibility section 10.7.5 (the stub above applies it too).
    if (appgl::Runtime::shared().commandChecksActive() &&
        !appgl::Runtime::shared().admitCommand("glAlphaFunc")) {
        return;
    }
    if (!appglIsValidAlphaTestFunc(func)) {
        context->pushError(GL_INVALID_ENUM,
                           "glAlphaFunc",
                           "func is not a valid alpha-test comparison");
        return;
    }
    (void)context->setAlphaFuncCompat(func, ref);
    appgl::Runtime::shared().recordBootstrapTrace(
        "glAlphaFunc(" + std::to_string(func) + ", " + std::to_string(ref) + ")");
}

namespace {

// Reads the attribute list of a creation entry: name, value pairs ended by a
// name of 0, or no list at all. Returns false for a request this runtime
// cannot honour, in which case no context is created: the window-system
// creation calls this follows either create a context compatible with the
// request or fail (GL 4.6 appendix E), they never drop part of it.
#ifndef GL_ALPHA_BITS
#define GL_ALPHA_BITS 0x0D55
#endif
bool appglReadContextAttributes(const int* attributes, GLbitfield& contextFlags,
                                GLint& defaultFramebufferAlphaBits) {
    contextFlags = 0;
    defaultFramebufferAlphaBits = 8;
    if (attributes == nullptr) {
        return true;
    }
    for (const int* attribute = attributes; attribute[0] != 0; attribute += 2) {
        switch (attribute[0]) {
            case GL_CONTEXT_FLAGS:
                contextFlags = static_cast<GLbitfield>(attribute[1]);
                break;
            case GL_ALPHA_BITS:
                // The window-system calls this follows ask for a minimum: a
                // request of 0 is met by a window without alpha, any other
                // by the 8 bits a colour buffer has today.
                if (attribute[1] < 0) {
                    return false;
                }
                defaultFramebufferAlphaBits = attribute[1] == 0 ? 0 : 8;
                break;
            default:
                return false;
        }
    }
    // The bits that have a consumer in the context. Robust buffer access
    // (section 10.3.7) is not among them: nothing bounds vertex fetches.
    constexpr GLbitfield kHonouredFlags = GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT |
                                          GL_CONTEXT_FLAG_DEBUG_BIT |
                                          GL_CONTEXT_FLAG_NO_ERROR_BIT;
    if ((contextFlags & ~kHonouredFlags) != 0) {
        return false;
    }
    // A context that reports no errors cannot also be asked to log them.
    if ((contextFlags & GL_CONTEXT_FLAG_NO_ERROR_BIT) != 0 &&
        (contextFlags & GL_CONTEXT_FLAG_DEBUG_BIT) != 0) {
        return false;
    }
    // Appendix E: a forward-compatible context supports no deprecated
    // feature, and everything the compatibility profile adds is one. The
    // profile is a process-wide choice, so the request can only be met
    // while the process provides the core profile.
    if ((contextFlags & GL_CONTEXT_FLAG_FORWARD_COMPATIBLE_BIT) != 0 &&
        appgl::appglAdvertiseCompatProfile()) {
        return false;
    }
    return true;
}

AppGLContext* appglAdoptCreatedContext(appgl::GLContext* context) {
    appgl::Runtime::shared().noteRenderer(context->rendererString());
    context->setClaimedVersionString(appgl::Runtime::shared().claimedVersionString());
    return reinterpret_cast<AppGLContext*>(context);
}

}  // namespace

extern "C" AppGLContext* appglCreateContextForLayerWithAttributes(void* layer, const int* attributes) {
    GLbitfield contextFlags = 0;
    GLint alphaBits = 8;
    if (!appglReadContextAttributes(attributes, contextFlags, alphaBits)) {
        return nullptr;
    }
    return appglAdoptCreatedContext(new appgl::GLContext(layer, contextFlags, alphaBits));
}

extern "C" AppGLContext* appglCreateOffscreenContextWithAttributes(int width, int height, const int* attributes) {
    GLbitfield contextFlags = 0;
    GLint alphaBits = 8;
    if (!appglReadContextAttributes(attributes, contextFlags, alphaBits)) {
        return nullptr;
    }
    return appglAdoptCreatedContext(new appgl::GLContext(width, height, contextFlags, alphaBits));
}

extern "C" AppGLContext* appglCreateContextForLayer(void* layer) {
    return appglCreateContextForLayerWithAttributes(layer, nullptr);
}

extern "C" AppGLContext* appglCreateOffscreenContext(int width, int height) {
    return appglCreateOffscreenContextWithAttributes(width, height, nullptr);
}

extern "C" void appglDestroyContext(AppGLContext* context) {
    delete reinterpret_cast<appgl::GLContext*>(context);
}

extern "C" void appglMakeCurrent(AppGLContext* context) {
    appgl::Runtime::shared().makeCurrent(reinterpret_cast<appgl::GLContext*>(context));
}

extern "C" void appglSwapBuffers(AppGLContext* context) {
    if (context == nullptr) {
        return;
    }
    reinterpret_cast<appgl::GLContext*>(context)->swapBuffers();
}

extern "C" std::size_t appglCoverageSnapshotJSON(char* out, std::size_t cap) {
    return appgl::Runtime::shared().writeCoverageSnapshotJSON(out, cap);
}

extern "C" std::size_t appglDiagnosticsJSON(char* out, std::size_t cap) {
    return appgl::Runtime::shared().writeDiagnosticsJSON(out, cap);
}

extern "C" std::size_t appglLiveDiagnosticsJSON(char* out, std::size_t cap) {
    return appgl::Runtime::shared().writeLiveDiagnosticsJSON(out, cap);
}

extern "C" std::uint64_t appglR5EvictDerivedCachesForTesting(std::uint64_t budget) {
    appgl::GLContext* context = appgl::Runtime::shared().currentContext();
    if (context == nullptr) {
        return 0;
    }
    return context->evictR5DerivedCachesForTesting(budget);
}

extern "C" std::uint64_t appglR5ForceMemoryPressureForTesting(
    std::uint64_t level) {
    return appgl::Runtime::shared().forceMemoryPressureLevelForTesting(level);
}

extern "C" std::uint64_t appglR5ForceMemoryClassForTesting(
    std::uint64_t memoryClass) {
    return appgl::Runtime::shared().forceMemoryClassForTesting(memoryClass);
}

extern "C" std::uint64_t appglR8RefreshHeapSegmentationForTesting() {
    return appgl::Runtime::shared().refreshR8HeapSegmentationEnabled() ? 1 : 0;
}
