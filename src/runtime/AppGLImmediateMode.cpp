// Hand-written compat-profile immediate-mode entry points.
//
// Phase 8X Group 4d follow-up¹⁷ — these entries were moved from the
// auto-generated `gl_fixed_function.gen.cpp` silent-stub path into this
// hand-written translation unit because Chobby's Chili UI renders every
// panel / border / button through OpenGL 1.x immediate mode
// (glBegin / glVertex* / glColor* / glTexCoord* / glMultiTexCoord* /
// glEnd), which the core profile stubs as error pushes. Without real
// implementations BAR reaches its main-menu state with an empty render
// target — audio plays, custom cursor shows, but no UI chrome appears.
//
// The names listed in `MANUAL_FIXED_FUNCTION_OVERRIDES` (see
// `tools/gen_from_registry/generate_from_registry.py`) are EXCLUDED
// from codegen stub emission so this TU can supply the real definitions
// without `multiple definition` link errors. Forward declarations in
// `gl_procaddress.gen.cpp` are still emitted, so engines that resolve
// names through `appglGetProcAddress` get a function pointer that lands
// here.
//
// The five methods on `GLContext` (`beginImmediate`, `immediateVertex`,
// `immediateColor`, `immediateTexCoord`, `endImmediate`) implement the
// actual capture state machine. This file is just a thin set of extern
// "C" trampolines that normalize the many GL variant arities (2f/3f/4f/
// 2fv/3fv/4fv/3ub/4ub/3ubv/4ubv) into the unified GLContext surface.
// That keeps the capture logic testable independently of the
// extern-C binding layer and parallels the pattern used by
// AppGLMatrixOverrides.cpp for the matrix stack entry points.
//
// `glLightModel*` is silently accepted as a no-op — BAR Chobby sets
// GL_LIGHT_MODEL_TWO_SIDE during its compat init but AppGL has no
// fixed-function lighting (compat shaders do their own lighting math
// on top of the matrix uniforms), so there is nothing to store and
// nothing downstream reads it. Advertising the entry points as
// well-formed no-ops is enough to keep the engine past its init
// phase — the alternative (a GL_INVALID_ENUM push from the generic
// stub) would get logged as a spec violation on every cold boot.

#include "../../include/AppGL/glcorearb.h"

#include "../context/GLContext.h"
#include "../runtime/AppGLProfile.h"
#include "../state/GLStateTracker.h"
#include "AppGLRuntime.h"

#include <cmath>
#include <cstdint>
#include <vector>

#ifndef GL_SHADE_MODEL
#define GL_SHADE_MODEL 0x0B54
#endif
#ifndef GL_FLAT
#define GL_FLAT 0x1D00
#endif
#ifndef GL_SMOOTH
#define GL_SMOOTH 0x1D01
#endif
#ifndef GL_COLOR_ARRAY
#define GL_COLOR_ARRAY 0x8076
#endif
#ifndef GL_SECONDARY_COLOR_ARRAY
#define GL_SECONDARY_COLOR_ARRAY 0x845E
#endif
#ifndef GL_TEXTURE_COORD_ARRAY
#define GL_TEXTURE_COORD_ARRAY 0x8078
#endif
#ifndef GL_TEXTURE_COORD_ARRAY_POINTER
#define GL_TEXTURE_COORD_ARRAY_POINTER 0x8092
#endif
#ifndef GL_CLIENT_ACTIVE_TEXTURE
#define GL_CLIENT_ACTIVE_TEXTURE 0x84E1
#endif
#ifndef GL_VERTEX_ARRAY
#define GL_VERTEX_ARRAY 0x8074
#endif
#ifndef GL_VERTEX_ARRAY_POINTER
#define GL_VERTEX_ARRAY_POINTER 0x808E
#endif
#ifndef GL_COLOR_ARRAY_POINTER
#define GL_COLOR_ARRAY_POINTER 0x8090
#endif
#ifndef GL_EDGE_FLAG_ARRAY
#define GL_EDGE_FLAG_ARRAY 0x8079
#endif
#ifndef GL_EDGE_FLAG_ARRAY_POINTER
#define GL_EDGE_FLAG_ARRAY_POINTER 0x8093
#endif
#ifndef GL_INDEX_ARRAY
#define GL_INDEX_ARRAY 0x8077
#endif
#ifndef GL_INDEX_ARRAY_POINTER
#define GL_INDEX_ARRAY_POINTER 0x8091
#endif
#ifndef GL_NORMAL_ARRAY
#define GL_NORMAL_ARRAY 0x8075
#endif
#ifndef GL_NORMAL_ARRAY_POINTER
#define GL_NORMAL_ARRAY_POINTER 0x808F
#endif
#ifndef GL_FOG_COORD_ARRAY
#define GL_FOG_COORD_ARRAY 0x8457
#endif
#ifndef GL_FOG_COORD_ARRAY_POINTER
#define GL_FOG_COORD_ARRAY_POINTER 0x8456
#endif
#ifndef GL_SECONDARY_COLOR_ARRAY_POINTER
#define GL_SECONDARY_COLOR_ARRAY_POINTER 0x845D
#endif
#ifndef GL_TEXTURE_COORD_ARRAY_SIZE
#define GL_TEXTURE_COORD_ARRAY_SIZE 0x8088
#endif
#ifndef GL_TEXTURE_COORD_ARRAY_TYPE
#define GL_TEXTURE_COORD_ARRAY_TYPE 0x8089
#endif
#ifndef GL_TEXTURE_COORD_ARRAY_STRIDE
#define GL_TEXTURE_COORD_ARRAY_STRIDE 0x808A
#endif
#ifndef GL_TEXTURE_COORD_ARRAY_BUFFER_BINDING
#define GL_TEXTURE_COORD_ARRAY_BUFFER_BINDING 0x889A
#endif
#ifndef GL_RENDER
#define GL_RENDER 0x1C00
#endif
#ifndef GL_SELECT
#define GL_SELECT 0x1C02
#endif
#ifndef GL_FOG_START
#define GL_FOG_START 0x0B63
#endif
#ifndef GL_FOG_COLOR
#define GL_FOG_COLOR 0x0B66
#endif
#ifndef GL_COMPILE
#define GL_COMPILE 0x1300
#endif
#ifndef GL_COMPILE_AND_EXECUTE
#define GL_COMPILE_AND_EXECUTE 0x1301
#endif
#ifndef GL_FRONT_AND_BACK
#define GL_FRONT_AND_BACK 0x0408
#endif
#ifndef GL_AMBIENT_AND_DIFFUSE
#define GL_AMBIENT_AND_DIFFUSE 0x1602
#endif
#ifndef GL_AMBIENT
#define GL_AMBIENT 0x1200
#endif
#ifndef GL_DIFFUSE
#define GL_DIFFUSE 0x1201
#endif
#ifndef GL_SPECULAR
#define GL_SPECULAR 0x1202
#endif
#ifndef GL_POSITION
#define GL_POSITION 0x1203
#endif
#ifndef GL_SPOT_DIRECTION
#define GL_SPOT_DIRECTION 0x1204
#endif
#ifndef GL_LIGHT_MODEL_TWO_SIDE
#define GL_LIGHT_MODEL_TWO_SIDE 0x0B52
#endif
#ifndef GL_LIGHT_MODEL_AMBIENT
#define GL_LIGHT_MODEL_AMBIENT 0x0B53
#endif
#ifndef GL_LIGHT_MODEL_LOCAL_VIEWER
#define GL_LIGHT_MODEL_LOCAL_VIEWER 0x0B51
#endif
#ifndef GL_LIGHT_MODEL_COLOR_CONTROL
#define GL_LIGHT_MODEL_COLOR_CONTROL 0x81F8
#endif
#ifndef GL_EMISSION
#define GL_EMISSION 0x1600
#endif
#ifndef GL_SHININESS
#define GL_SHININESS 0x1601
#endif
#ifndef GL_COLOR_INDEXES
#define GL_COLOR_INDEXES 0x1603
#endif
#ifndef GL_SPOT_EXPONENT
#define GL_SPOT_EXPONENT 0x1205
#endif
#ifndef GL_SPOT_CUTOFF
#define GL_SPOT_CUTOFF 0x1206
#endif
#ifndef GL_CONSTANT_ATTENUATION
#define GL_CONSTANT_ATTENUATION 0x1207
#endif
#ifndef GL_LINEAR_ATTENUATION
#define GL_LINEAR_ATTENUATION 0x1208
#endif
#ifndef GL_QUADRATIC_ATTENUATION
#define GL_QUADRATIC_ATTENUATION 0x1209
#endif
#ifndef GL_CLIP_PLANE0
#define GL_CLIP_PLANE0 0x3000
#endif
#ifndef GL_TEXTURE_ENV
#define GL_TEXTURE_ENV 0x2300
#endif
#ifndef GL_TEXTURE_ENV_MODE
#define GL_TEXTURE_ENV_MODE 0x2200
#endif
#ifndef GL_TEXTURE_ENV_COLOR
#define GL_TEXTURE_ENV_COLOR 0x2201
#endif
#ifndef GL_TEXTURE_FILTER_CONTROL
#define GL_TEXTURE_FILTER_CONTROL 0x8500
#endif
#ifndef GL_COORD_REPLACE
#define GL_COORD_REPLACE 0x8862
#endif
#ifndef GL_TEXTURE_LOD_BIAS
#define GL_TEXTURE_LOD_BIAS 0x8501
#endif
#ifndef GL_LUMINANCE
#define GL_LUMINANCE 0x1909
#endif
#ifndef GL_LUMINANCE_ALPHA
#define GL_LUMINANCE_ALPHA 0x190A
#endif
#ifndef GL_INTENSITY
#define GL_INTENSITY 0x8049
#endif
#ifndef GL_COMBINE
#define GL_COMBINE 0x8570
#endif
#ifndef GL_ADD_SIGNED
#define GL_ADD_SIGNED 0x8574
#endif
#ifndef GL_DOT3_RGB
#define GL_DOT3_RGB 0x86AE
#endif
#ifndef GL_DOT3_RGBA
#define GL_DOT3_RGBA 0x86AF
#endif
#ifndef GL_S
#define GL_S 0x2000
#endif
#ifndef GL_T
#define GL_T 0x2001
#endif
#ifndef GL_R
#define GL_R 0x2002
#endif
#ifndef GL_Q
#define GL_Q 0x2003
#endif
#ifndef GL_TEXTURE_GEN_MODE
#define GL_TEXTURE_GEN_MODE 0x2500
#endif
#ifndef GL_OBJECT_PLANE
#define GL_OBJECT_PLANE 0x2501
#endif
#ifndef GL_EYE_PLANE
#define GL_EYE_PLANE 0x2502
#endif
#ifndef GL_ACCUM_BUFFER_BIT
#define GL_ACCUM_BUFFER_BIT 0x00000200
#endif
#ifndef GL_RED_SCALE
#define GL_RED_SCALE 0x0D14
#endif
#ifndef GL_RED_BIAS
#define GL_RED_BIAS 0x0D15
#endif
#ifndef GL_GREEN_SCALE
#define GL_GREEN_SCALE 0x0D18
#endif
#ifndef GL_GREEN_BIAS
#define GL_GREEN_BIAS 0x0D19
#endif
#ifndef GL_BLUE_SCALE
#define GL_BLUE_SCALE 0x0D1A
#endif
#ifndef GL_BLUE_BIAS
#define GL_BLUE_BIAS 0x0D1B
#endif
#ifndef GL_ALPHA_SCALE
#define GL_ALPHA_SCALE 0x0D1C
#endif
#ifndef GL_ALPHA_BIAS
#define GL_ALPHA_BIAS 0x0D1D
#endif

namespace {

// Every trampoline starts with a context lookup. When no context is current
// we silently no-op (matches the rest of the runtime: drop the call
// instead of crashing, since there is no spec-defined error to report).
//
// immediateContext() also applies GL 4.6 compatibility section 10.7.5 to
// the entry point that calls it, named by std::source_location: between
// Begin and End a command the section does not allow generates
// INVALID_OPERATION and has no effect, and the lookup then answers as if no
// context were current. The commands allowed there (the vertex data
// commands, ArrayElement, Material, EdgeFlag, CallList and CallLists, and
// End with its own rule) and their helpers take vertexCommandContext(),
// which applies no rule and costs nothing between Begin and End.
appgl::GLContext* vertexCommandContext() {
    return appgl::Runtime::shared().currentContext();
}

appgl::GLContext* immediateContext(
    std::source_location entry = std::source_location::current()) {
    auto& runtime = appgl::Runtime::shared();
    if (runtime.commandChecksActive() && !runtime.admitCommand(entry.function_name())) {
        return nullptr;
    }
    return runtime.currentContext();
}

const void* offsetAsPointer(GLintptr offset) {
    return reinterpret_cast<const void*>(
        static_cast<std::uintptr_t>(offset));
}

GLenum appglExtDsaBindingTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_CUBE_MAP_POSITIVE_X:
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_X:
        case GL_TEXTURE_CUBE_MAP_POSITIVE_Y:
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_Y:
        case GL_TEXTURE_CUBE_MAP_POSITIVE_Z:
        case GL_TEXTURE_CUBE_MAP_NEGATIVE_Z:
            return GL_TEXTURE_CUBE_MAP;
        default:
            return target;
    }
}

bool appglExtDsaIsProxyTextureTarget(GLenum target) {
    switch (target) {
        case GL_PROXY_TEXTURE_1D:
        case GL_PROXY_TEXTURE_2D:
        case GL_PROXY_TEXTURE_3D:
        case GL_PROXY_TEXTURE_1D_ARRAY:
        case GL_PROXY_TEXTURE_2D_ARRAY:
        case GL_PROXY_TEXTURE_RECTANGLE:
        case GL_PROXY_TEXTURE_CUBE_MAP:
        case GL_PROXY_TEXTURE_CUBE_MAP_ARRAY:
        case GL_PROXY_TEXTURE_2D_MULTISAMPLE:
        case GL_PROXY_TEXTURE_2D_MULTISAMPLE_ARRAY:
            return true;
        default:
            return false;
    }
}

std::size_t appglExtDsaComponentCount(GLenum format) {
    switch (format) {
        case GL_RED:
        case GL_GREEN:
        case GL_BLUE:
        case GL_ALPHA:
        case GL_LUMINANCE:
        case GL_INTENSITY:
        case GL_DEPTH_COMPONENT:
        case GL_STENCIL_INDEX:
        case GL_RED_INTEGER:
        case GL_GREEN_INTEGER:
        case GL_BLUE_INTEGER:
            return 1;
        case GL_RG:
        case GL_LUMINANCE_ALPHA:
        case GL_RG_INTEGER:
        case GL_DEPTH_STENCIL:
            return 2;
        case GL_RGB:
        case GL_BGR:
        case GL_RGB_INTEGER:
        case GL_BGR_INTEGER:
            return 3;
        case GL_RGBA:
        case GL_BGRA:
        case GL_RGBA_INTEGER:
        case GL_BGRA_INTEGER:
            return 4;
        default:
            return 0;
    }
}

std::size_t appglExtDsaTypeSize(GLenum type) {
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
            return 1;
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
        case GL_HALF_FLOAT:
            return 2;
        case GL_INT:
        case GL_UNSIGNED_INT:
        case GL_FLOAT:
            return 4;
        case GL_DOUBLE:
            return 8;
        default:
            return 0;
    }
}

std::vector<std::uint8_t> appglExtDsaCapturePixels(GLenum format,
                                                   GLenum type,
                                                   GLsizei width,
                                                   GLsizei height,
                                                   GLsizei depth,
                                                   const void* pixels) {
    if (pixels == nullptr || width <= 0 || height <= 0 || depth <= 0) {
        return {};
    }
    const std::size_t components = appglExtDsaComponentCount(format);
    const std::size_t typeSize = appglExtDsaTypeSize(type);
    if (components == 0 || typeSize == 0) {
        return {};
    }
    const std::size_t byteCount =
        static_cast<std::size_t>(width) *
        static_cast<std::size_t>(height) *
        static_cast<std::size_t>(depth) *
        components * typeSize;
    const auto* first = static_cast<const std::uint8_t*>(pixels);
    return std::vector<std::uint8_t>(first, first + byteCount);
}

std::size_t appglExtDsaTexParameterElementCount(GLenum pname) {
    return (pname == GL_TEXTURE_BORDER_COLOR ||
            pname == GL_TEXTURE_SWIZZLE_RGBA)
        ? 4u
        : 1u;
}

// GL 4.6 section 8.10: "An INVALID_ENUM error is generated if
// Tex*Parameter{if} is called for a non-scalar parameter (pname
// TEXTURE_BORDER_COLOR or TEXTURE_SWIZZLE_RGBA)". The texture and
// multi-texture commands of EXT_direct_state_access operate as the
// TexParameter command they name, so their scalar forms refuse the two
// parameters of four values as well, and read nothing past their value.
bool appglExtDsaScalarTexParameterRefused(appgl::GLContext& context,
                                          GLenum pname,
                                          const char* functionName) {
    if (appglExtDsaTexParameterElementCount(pname) == 1u) {
        return false;
    }
    context.pushError(GL_INVALID_ENUM, functionName,
                      "pname takes four values: use the vector form");
    return true;
}

std::size_t appglExtDsaTexEnvElementCount(GLenum pname) {
    return pname == GL_TEXTURE_ENV_COLOR ? 4u : 1u;
}

std::size_t appglExtDsaTexGenElementCount(GLenum pname) {
    return (pname == GL_OBJECT_PLANE || pname == GL_EYE_PLANE) ? 4u : 1u;
}

class ScopedActiveTextureUnitRestore {
public:
    ScopedActiveTextureUnitRestore(appgl::GLContext* context, GLenum texture)
        : context_(context),
          previous_(context != nullptr ? context->state().activeTextureUnit() : 0u) {
        if (context_ != nullptr) {
            valid_ = context_->activeTexture(texture);
        }
    }

    ~ScopedActiveTextureUnitRestore() {
        if (context_ != nullptr && valid_) {
            (void)context_->activeTexture(GL_TEXTURE0 + previous_);
        }
    }

    bool valid() const { return valid_; }

    ScopedActiveTextureUnitRestore(const ScopedActiveTextureUnitRestore&) = delete;
    ScopedActiveTextureUnitRestore& operator=(const ScopedActiveTextureUnitRestore&) = delete;

private:
    appgl::GLContext* context_ = nullptr;
    GLuint previous_ = 0;
    bool valid_ = false;
};

// The direct state access commands that address one texture coordinate
// array act as if CLIENT_ACTIVE_TEXTURE selected that set
// (EXT_direct_state_access); the selector is restored after the call.
class ScopedClientActiveTextureUnitRestore {
public:
    ScopedClientActiveTextureUnitRestore(appgl::GLContext* context, GLenum texture)
        : context_(context),
          previousClientUnit_(
              context != nullptr ? context->state().clientActiveTextureUnit() : 0u) {
        if (context_ != nullptr) {
            selected_ = context_->clientActiveTexture(texture);
        }
    }

    ~ScopedClientActiveTextureUnitRestore() {
        if (context_ != nullptr && selected_) {
            (void)context_->clientActiveTexture(GL_TEXTURE0 + previousClientUnit_);
        }
    }

    bool valid() const { return selected_; }

    ScopedClientActiveTextureUnitRestore(const ScopedClientActiveTextureUnitRestore&) = delete;
    ScopedClientActiveTextureUnitRestore& operator=(const ScopedClientActiveTextureUnitRestore&) = delete;

private:
    appgl::GLContext* context_ = nullptr;
    GLuint previousClientUnit_ = 0;
    bool selected_ = false;
};

class ScopedTextureBindingRestore {
public:
    ScopedTextureBindingRestore(appgl::GLContext* context,
                                GLenum target,
                                GLuint texture,
                                const char* functionName)
        : context_(context),
          target_(appglExtDsaBindingTarget(target)),
          previous_(context != nullptr ? context->state().boundTexture(target_) : 0u) {
        if (context_ == nullptr) {
            return;
        }
        if (texture == 0) {
            context_->pushError(GL_INVALID_OPERATION, functionName,
                                "texture name 0 is invalid for named EXT DSA texture command");
            return;
        }
        valid_ = context_->bindTexture(target_, texture);
    }

    ~ScopedTextureBindingRestore() {
        if (context_ != nullptr && valid_) {
            (void)context_->bindTexture(target_, previous_);
        }
    }

    bool valid() const { return valid_; }

    ScopedTextureBindingRestore(const ScopedTextureBindingRestore&) = delete;
    ScopedTextureBindingRestore& operator=(const ScopedTextureBindingRestore&) = delete;

private:
    appgl::GLContext* context_ = nullptr;
    GLenum target_ = 0;
    GLuint previous_ = 0;
    bool valid_ = false;
};

class ScopedVaoArrayBufferState {
public:
    explicit ScopedVaoArrayBufferState(appgl::GLContext* context)
        : context_(context),
          vertexArray_(context != nullptr ? context->state().boundVertexArray() : 0u),
          arrayBuffer_(context != nullptr ? context->state().boundBuffer(GL_ARRAY_BUFFER) : 0u),
          activeTextureUnit_(context != nullptr ? context->state().activeTextureUnit() : 0u),
          clientActiveTextureUnit_(
              context != nullptr ? context->state().clientActiveTextureUnit() : 0u) {}

    ~ScopedVaoArrayBufferState() {
        if (context_ == nullptr) {
            return;
        }
        (void)context_->bindVertexArray(vertexArray_);
        (void)context_->activeTexture(GL_TEXTURE0 + activeTextureUnit_);
        (void)context_->clientActiveTexture(GL_TEXTURE0 + clientActiveTextureUnit_);
        (void)context_->bindBuffer(GL_ARRAY_BUFFER, arrayBuffer_);
    }

    ScopedVaoArrayBufferState(const ScopedVaoArrayBufferState&) = delete;
    ScopedVaoArrayBufferState& operator=(const ScopedVaoArrayBufferState&) = delete;

private:
    appgl::GLContext* context_;
    GLuint vertexArray_;
    GLuint arrayBuffer_;
    GLuint activeTextureUnit_;
    GLuint clientActiveTextureUnit_;
};

bool withExtDsaVertexArray(appgl::GLContext* context, GLuint vaobj) {
    return context != nullptr && context->bindVertexArray(vaobj);
}

void setVertexArrayLegacyOffset(GLuint vaobj,
                                GLuint buffer,
                                GLenum array,
                                GLint size,
                                GLenum type,
                                GLsizei stride,
                                GLintptr offset) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (!context->bindBuffer(GL_ARRAY_BUFFER, buffer)) {
        return;
    }
    (void)context->setLegacyClientArrayPointer(
        array, size, type, stride, offsetAsPointer(offset));
}

void setVertexArrayEdgeFlagOffset(GLuint vaobj,
                                  GLuint buffer,
                                  GLsizei stride,
                                  GLintptr offset) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (!context->bindBuffer(GL_ARRAY_BUFFER, buffer)) {
        return;
    }
    (void)context->setLegacyEdgeFlagPointer(stride, offsetAsPointer(offset));
}

void setVertexArrayTexCoordOffset(GLuint vaobj,
                                  GLuint buffer,
                                  GLenum texunit,
                                  GLint size,
                                  GLenum type,
                                  GLsizei stride,
                                  GLintptr offset) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (!context->clientActiveTexture(texunit)) {
        return;
    }
    if (!context->bindBuffer(GL_ARRAY_BUFFER, buffer)) {
        return;
    }
    (void)context->setLegacyClientArrayPointer(
        GL_TEXTURE_COORD_ARRAY, size, type, stride, offsetAsPointer(offset));
}

// Which glVertexAttrib*Pointer family a named-VAO attrib offset command
// stands in for.
enum class VertexArrayAttribPointerKind {
    Float,
    Integer,
    Long,
};

void setVertexArrayAttribOffset(GLuint vaobj,
                                GLuint buffer,
                                GLuint index,
                                GLint size,
                                GLenum type,
                                GLboolean normalized,
                                GLsizei stride,
                                GLintptr offset,
                                VertexArrayAttribPointerKind kind) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (!context->bindBuffer(GL_ARRAY_BUFFER, buffer)) {
        return;
    }
    switch (kind) {
        case VertexArrayAttribPointerKind::Integer:
            (void)context->vertexAttribIPointer(
                index, size, type, stride, offsetAsPointer(offset));
            break;
        case VertexArrayAttribPointerKind::Long:
            (void)context->vertexAttribLPointer(
                index, size, type, stride, offsetAsPointer(offset));
            break;
        case VertexArrayAttribPointerKind::Float:
            (void)context->vertexAttribPointer(
                index, size, type, normalized, stride, offsetAsPointer(offset));
            break;
    }
}

bool isTextureCoordIntegerPname(GLenum pname) {
    switch (pname) {
        case GL_TEXTURE_COORD_ARRAY:
        case GL_TEXTURE_COORD_ARRAY_SIZE:
        case GL_TEXTURE_COORD_ARRAY_TYPE:
        case GL_TEXTURE_COORD_ARRAY_STRIDE:
        case GL_TEXTURE_COORD_ARRAY_BUFFER_BINDING:
            return true;
        default:
            return false;
    }
}

void appglTextureImage1DEXTExecute(appgl::GLContext& context,
                                   GLuint texture,
                                   GLenum target,
                                   GLint level,
                                   GLint internalformat,
                                   GLsizei width,
                                   GLint border,
                                   GLenum format,
                                   GLenum type,
                                   const void* pixels) {
    if (appglExtDsaIsProxyTextureTarget(target)) {
        if (texture != 0) {
            context.pushError(GL_INVALID_OPERATION, "glTextureImage1DEXT",
                              "proxy target requires texture name 0");
            return;
        }
        (void)context.texImage(target, level, internalformat, width, 1, 1,
                               border, format, type, pixels);
        return;
    }
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureImage1DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texImage(target, level, internalformat, width, 1, 1,
                           border, format, type, pixels);
}

void appglTextureImage2DEXTExecute(appgl::GLContext& context,
                                   GLuint texture,
                                   GLenum target,
                                   GLint level,
                                   GLint internalformat,
                                   GLsizei width,
                                   GLsizei height,
                                   GLint border,
                                   GLenum format,
                                   GLenum type,
                                   const void* pixels) {
    if (appglExtDsaIsProxyTextureTarget(target)) {
        if (texture != 0) {
            context.pushError(GL_INVALID_OPERATION, "glTextureImage2DEXT",
                              "proxy target requires texture name 0");
            return;
        }
        (void)context.texImage(target, level, internalformat, width, height, 1,
                               border, format, type, pixels);
        return;
    }
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureImage2DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texImage(target, level, internalformat, width, height, 1,
                           border, format, type, pixels);
}

void appglTextureImage3DEXTExecute(appgl::GLContext& context,
                                   GLuint texture,
                                   GLenum target,
                                   GLint level,
                                   GLint internalformat,
                                   GLsizei width,
                                   GLsizei height,
                                   GLsizei depth,
                                   GLint border,
                                   GLenum format,
                                   GLenum type,
                                   const void* pixels) {
    if (appglExtDsaIsProxyTextureTarget(target)) {
        if (texture != 0) {
            context.pushError(GL_INVALID_OPERATION, "glTextureImage3DEXT",
                              "proxy target requires texture name 0");
            return;
        }
        (void)context.texImage(target, level, internalformat, width, height,
                               depth, border, format, type, pixels);
        return;
    }
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureImage3DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texImage(target, level, internalformat, width, height, depth,
                           border, format, type, pixels);
}

void appglTextureSubImage1DEXTExecute(appgl::GLContext& context,
                                      GLuint texture,
                                      GLenum target,
                                      GLint level,
                                      GLint xoffset,
                                      GLsizei width,
                                      GLenum format,
                                      GLenum type,
                                      const void* pixels) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureSubImage1DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texSubImage(target, level, xoffset, 0, 0, width, 1, 1,
                              format, type, pixels);
}

void appglTextureSubImage2DEXTExecute(appgl::GLContext& context,
                                      GLuint texture,
                                      GLenum target,
                                      GLint level,
                                      GLint xoffset,
                                      GLint yoffset,
                                      GLsizei width,
                                      GLsizei height,
                                      GLenum format,
                                      GLenum type,
                                      const void* pixels) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureSubImage2DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texSubImage(target, level, xoffset, yoffset, 0, width,
                              height, 1, format, type, pixels);
}

void appglTextureSubImage3DEXTExecute(appgl::GLContext& context,
                                      GLuint texture,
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
                                      const void* pixels) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureSubImage3DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texSubImage(target, level, xoffset, yoffset, zoffset, width,
                              height, depth, format, type, pixels);
}

void appglTextureStorage1DEXTExecute(appgl::GLContext& context,
                                     GLuint texture,
                                     GLenum target,
                                     GLsizei levels,
                                     GLenum internalformat,
                                     GLsizei width) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureStorage1DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texStorage(appglExtDsaBindingTarget(target), levels,
                             internalformat, width, 1, 1);
}

void appglTextureStorage2DEXTExecute(appgl::GLContext& context,
                                     GLuint texture,
                                     GLenum target,
                                     GLsizei levels,
                                     GLenum internalformat,
                                     GLsizei width,
                                     GLsizei height) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureStorage2DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texStorage(appglExtDsaBindingTarget(target), levels,
                             internalformat, width, height, 1);
}

void appglTextureStorage3DEXTExecute(appgl::GLContext& context,
                                     GLuint texture,
                                     GLenum target,
                                     GLsizei levels,
                                     GLenum internalformat,
                                     GLsizei width,
                                     GLsizei height,
                                     GLsizei depth) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glTextureStorage3DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.texStorage(appglExtDsaBindingTarget(target), levels,
                             internalformat, width, height, depth);
}

void appglCopyTextureImage1DEXTExecute(appgl::GLContext& context,
                                       GLuint texture,
                                       GLenum target,
                                       GLint level,
                                       GLenum internalformat,
                                       GLint x,
                                       GLint y,
                                       GLsizei width,
                                       GLint border) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glCopyTextureImage1DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.copyTexImage1D(target, level, internalformat, x, y, width,
                                 border);
}

void appglCopyTextureImage2DEXTExecute(appgl::GLContext& context,
                                       GLuint texture,
                                       GLenum target,
                                       GLint level,
                                       GLenum internalformat,
                                       GLint x,
                                       GLint y,
                                       GLsizei width,
                                       GLsizei height,
                                       GLint border) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glCopyTextureImage2DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.copyTexImage2D(target, level, internalformat, x, y, width,
                                 height, border);
}

void appglCopyTextureSubImage1DEXTExecute(appgl::GLContext& context,
                                          GLuint texture,
                                          GLenum target,
                                          GLint level,
                                          GLint xoffset,
                                          GLint x,
                                          GLint y,
                                          GLsizei width) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glCopyTextureSubImage1DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.copyTexSubImage1D(target, level, xoffset, x, y, width);
}

void appglCopyTextureSubImage2DEXTExecute(appgl::GLContext& context,
                                          GLuint texture,
                                          GLenum target,
                                          GLint level,
                                          GLint xoffset,
                                          GLint yoffset,
                                          GLint x,
                                          GLint y,
                                          GLsizei width,
                                          GLsizei height) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glCopyTextureSubImage2DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.copyTexSubImage2D(target, level, xoffset, yoffset, x, y,
                                    width, height);
}

void appglCopyTextureSubImage3DEXTExecute(appgl::GLContext& context,
                                          GLuint texture,
                                          GLenum target,
                                          GLint level,
                                          GLint xoffset,
                                          GLint yoffset,
                                          GLint zoffset,
                                          GLint x,
                                          GLint y,
                                          GLsizei width,
                                          GLsizei height) {
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        "glCopyTextureSubImage3DEXT");
    if (!binding.valid()) {
        return;
    }
    (void)context.copyTexSubImage3D(target, level, xoffset, yoffset, zoffset,
                                    x, y, width, height);
}

template <typename Fn>
void appglWithTextureBinding(appgl::GLContext& context,
                             GLuint texture,
                             GLenum target,
                             const char* functionName,
                             Fn&& fn) {
    ScopedTextureBindingRestore binding(&context, target, texture, functionName);
    if (!binding.valid()) {
        return;
    }
    fn();
}

template <typename Fn>
void appglWithActiveTexture(appgl::GLContext& context,
                            GLenum texunit,
                            Fn&& fn) {
    ScopedActiveTextureUnitRestore active(&context, texunit);
    if (!active.valid()) {
        return;
    }
    fn();
}

}  // namespace

// ── glBegin / glEnd ──────────────────────────────────────────────────

extern "C" void APIENTRY glBegin(GLenum mode) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->beginImmediate(mode);
}

extern "C" void APIENTRY glEnd(void) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->endImmediate();
}

// ── Display lists ───────────────────────────────────────────────────

extern "C" void APIENTRY glNewList(GLuint list, GLenum mode) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->newListCompat(list, mode);
}

extern "C" void APIENTRY glEndList(void) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->endListCompat();
}

extern "C" void APIENTRY glCallList(GLuint list) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->callListCompat(list);
}

extern "C" void APIENTRY glCallLists(GLsizei n, GLenum type, const void* lists) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->callListsCompat(n, type, lists);
}

extern "C" void APIENTRY glDeleteLists(GLuint list, GLsizei range) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->deleteListsCompat(list, range);
}

extern "C" GLuint APIENTRY glGenLists(GLsizei range) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return 0;
    }
    return ctx->genListsCompat(range);
}

extern "C" GLboolean APIENTRY glIsList(GLuint list) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return GL_FALSE;
    }
    return ctx->isListCompat(list);
}

extern "C" void APIENTRY glListBase(GLuint base) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: ListBase is placed in a display
    // list under construction (section 21.4.1 does not name it); in
    // COMPILE mode the base changes when the list is called.
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([base](appgl::GLContext& replayContext) {
            replayContext.listBaseCompat(base);
        })) {
        return;
    }
    ctx->listBaseCompat(base);
}

// ── glRect* ─────────────────────────────────────────────────────────

extern "C" void APIENTRY glRectf(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->rectCompat(x1, y1, x2, y2);
}

extern "C" void APIENTRY glRectfv(const GLfloat* v1, const GLfloat* v2) {
    if (v1 == nullptr || v2 == nullptr) {
        return;
    }
    glRectf(v1[0], v1[1], v2[0], v2[1]);
}

extern "C" void APIENTRY glRectd(GLdouble x1, GLdouble y1, GLdouble x2, GLdouble y2) {
    glRectf(static_cast<GLfloat>(x1),
            static_cast<GLfloat>(y1),
            static_cast<GLfloat>(x2),
            static_cast<GLfloat>(y2));
}

extern "C" void APIENTRY glRectdv(const GLdouble* v1, const GLdouble* v2) {
    if (v1 == nullptr || v2 == nullptr) {
        return;
    }
    glRectd(v1[0], v1[1], v2[0], v2[1]);
}

extern "C" void APIENTRY glRecti(GLint x1, GLint y1, GLint x2, GLint y2) {
    glRectf(static_cast<GLfloat>(x1),
            static_cast<GLfloat>(y1),
            static_cast<GLfloat>(x2),
            static_cast<GLfloat>(y2));
}

extern "C" void APIENTRY glRectiv(const GLint* v1, const GLint* v2) {
    if (v1 == nullptr || v2 == nullptr) {
        return;
    }
    glRecti(v1[0], v1[1], v2[0], v2[1]);
}

extern "C" void APIENTRY glRects(GLshort x1, GLshort y1, GLshort x2, GLshort y2) {
    glRectf(static_cast<GLfloat>(x1),
            static_cast<GLfloat>(y1),
            static_cast<GLfloat>(x2),
            static_cast<GLfloat>(y2));
}

extern "C" void APIENTRY glRectsv(const GLshort* v1, const GLshort* v2) {
    if (v1 == nullptr || v2 == nullptr) {
        return;
    }
    glRects(v1[0], v1[1], v2[0], v2[1]);
}

extern "C" void APIENTRY glShadeModel(GLenum mode) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setShadeModel(mode);
}

extern "C" void APIENTRY glPushAttrib(GLbitfield mask) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->pushAttribCompat(mask);
}

extern "C" void APIENTRY glPopAttrib(void) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->popAttribCompat();
}

extern "C" void APIENTRY glPushClientAttrib(GLbitfield mask) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->pushClientAttribCompat(mask);
}

extern "C" void APIENTRY glPopClientAttrib(void) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->popClientAttribCompat();
}

extern "C" void APIENTRY glLineStipple(GLint factor, GLushort pattern) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: placed in a display list under
    // construction; in COMPILE mode the pattern changes when the list is
    // called.
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([factor, pattern](appgl::GLContext& replayContext) {
            replayContext.setLineStipple(factor, pattern);
        })) {
        return;
    }
    ctx->setLineStipple(factor, pattern);
}

extern "C" void APIENTRY glPolygonStipple(const GLubyte* mask) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->polygonStippleCompat(mask);
}

extern "C" void APIENTRY glGetPolygonStipple(GLubyte* mask) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPolygonStippleCompat(mask, 0, false);
}

extern "C" void APIENTRY glGetnPolygonStipple(GLsizei bufSize, GLubyte* pattern) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPolygonStippleCompat(pattern, bufSize, true);
}

// ── Fixed-function material state ───────────────────────────────────

namespace {

// GL 4.6 compatibility section 12.2.2, table 12.2: the number of values of
// each lighting parameter. A vector command reads exactly that many values
// from its pointer; a name the table does not list reads none, and the
// command refuses it.
std::size_t appglMaterialParameterValueCount(GLenum pname) {
    switch (pname) {
        case GL_AMBIENT:
        case GL_DIFFUSE:
        case GL_AMBIENT_AND_DIFFUSE:
        case GL_SPECULAR:
        case GL_EMISSION:
            return 4;
        case GL_COLOR_INDEXES:
            return 3;
        case GL_SHININESS:
            return 1;
        default:
            return 0;
    }
}

std::size_t appglLightParameterValueCount(GLenum pname) {
    switch (pname) {
        case GL_AMBIENT:
        case GL_DIFFUSE:
        case GL_SPECULAR:
        case GL_POSITION:
            return 4;
        case GL_SPOT_DIRECTION:
            return 3;
        case GL_SPOT_EXPONENT:
        case GL_SPOT_CUTOFF:
        case GL_CONSTANT_ATTENUATION:
        case GL_LINEAR_ATTENUATION:
        case GL_QUADRATIC_ATTENUATION:
            return 1;
        default:
            return 0;
    }
}

std::size_t appglLightModelParameterValueCount(GLenum pname) {
    switch (pname) {
        case GL_LIGHT_MODEL_AMBIENT:
            return 4;
        case GL_LIGHT_MODEL_LOCAL_VIEWER:
        case GL_LIGHT_MODEL_TWO_SIDE:
        case GL_LIGHT_MODEL_COLOR_CONTROL:
            return 1;
        default:
            return 0;
    }
}

// Section 12.2.2: "An INVALID_ENUM error is generated by the scalar
// commands Material{if}, Light{if}, and LightModel{if} if param is a
// non-scalar parameter (e.g. if the number of values for that parameter,
// as shown in table 12.2, is greater than 1)." The command then has no
// other effect (section 2.3.1). A command placed in a display list under
// construction is executed when the list is called (section 21.4), so in
// COMPILE mode the list holds the refusal and the error is generated then.
// `vertexData`: the command may run between Begin and End (Material).
void appglRefuseNonScalarLightingParameter(appgl::GLContext* context,
                                           const char* functionName,
                                           bool vertexData) {
    if (context == nullptr) {
        return;
    }
    if (context->recordDisplayListCallback(
            [functionName](appgl::GLContext& replayContext) {
                replayContext.pushError(GL_INVALID_ENUM, functionName,
                                        "pname names a parameter of more than one value");
            },
            vertexData)) {
        return;
    }
    context->pushError(GL_INVALID_ENUM, functionName,
                       "pname names a parameter of more than one value");
}

}  // namespace

extern "C" void APIENTRY glColorMaterial(GLenum face, GLenum mode) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setColorMaterialCompat(face, mode);
}

extern "C" void APIENTRY glMaterialfv(GLenum face, GLenum pname, const GLfloat* params) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setMaterialFloatCompat(face, pname, params);
}

extern "C" void APIENTRY glMaterialf(GLenum face, GLenum pname, GLfloat param) {
    if (appglMaterialParameterValueCount(pname) > 1) {
        appglRefuseNonScalarLightingParameter(vertexCommandContext(), "glMaterialf", true);
        return;
    }
    // The vector command reads as many values as the parameter has, so it
    // is given four copies of the one value, as glMateriali gives it: never
    // the memory past the value.
    const GLfloat values[4] = {param, param, param, param};
    glMaterialfv(face, pname, values);
}

extern "C" void APIENTRY glMaterialiv(GLenum face, GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return;
    }
    GLfloat converted[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const std::size_t count = appglMaterialParameterValueCount(pname);
    for (std::size_t i = 0; i < count; ++i) {
        converted[i] = static_cast<GLfloat>(params[i]);
    }
    glMaterialfv(face, pname, converted);
}

extern "C" void APIENTRY glMateriali(GLenum face, GLenum pname, GLint param) {
    if (appglMaterialParameterValueCount(pname) > 1) {
        appglRefuseNonScalarLightingParameter(vertexCommandContext(), "glMateriali", true);
        return;
    }
    const GLint values[4] = {param, param, param, param};
    glMaterialiv(face, pname, values);
}

extern "C" void APIENTRY glGetMaterialfv(GLenum face, GLenum pname, GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getMaterialFloatCompat(face, pname, params);
}

extern "C" void APIENTRY glGetMaterialiv(GLenum face, GLenum pname, GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getMaterialIntegerCompat(face, pname, params);
}

// ── Fixed-function fog state ────────────────────────────────────────

// GL 4.6 compatibility section 21.4: Fog is placed in a display list under
// construction; in COMPILE mode the fog state changes when the list is
// called. Fogi and Fogiv reach these two forms, so each call is placed in
// the list once.
extern "C" void APIENTRY glFogf(GLenum pname, GLfloat param) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([pname, param](appgl::GLContext& replayContext) {
            replayContext.setFogFloat(pname, param);
        })) {
        return;
    }
    ctx->setFogFloat(pname, param);
}

extern "C" void APIENTRY glFogfv(GLenum pname, const GLfloat* params) {
    if (params == nullptr) {
        return;
    }
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // FOG_COLOR holds four values, the other names one.
    if (ctx->displayListCompiling()) {
        GLfloat values[4] = {params[0], 0.0f, 0.0f, 0.0f};
        if (pname == GL_FOG_COLOR) {
            values[1] = params[1];
            values[2] = params[2];
            values[3] = params[3];
        }
        if (ctx->recordDisplayListCallback([pname, values](appgl::GLContext& replayContext) {
                replayContext.setFogFloatVector(pname, values);
            })) {
            return;
        }
    }
    ctx->setFogFloatVector(pname, params);
}

extern "C" void APIENTRY glFogi(GLenum pname, GLint param) {
    glFogf(pname, static_cast<GLfloat>(param));
}

extern "C" void APIENTRY glFogiv(GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return;
    }
    if (pname != GL_FOG_COLOR) {
        glFogi(pname, params[0]);
        return;
    }
    const GLfloat converted[4] = {
        static_cast<GLfloat>(params[0]),
        static_cast<GLfloat>(params[1]),
        static_cast<GLfloat>(params[2]),
        static_cast<GLfloat>(params[3]),
    };
    glFogfv(pname, converted);
}

// GL 4.6 compatibility section 10.2.2: FogCoord sets the current fog
// coordinate. It is valid inside and outside Begin / End; a vertex takes
// the value current when it is specified, and the command is compiled
// into the display list under construction.
extern "C" void APIENTRY glFogCoordf(GLfloat coord) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateFogCoord(coord);
}

extern "C" void APIENTRY glFogCoordfv(const GLfloat* coord) {
    if (coord == nullptr) {
        return;
    }
    glFogCoordf(coord[0]);
}

extern "C" void APIENTRY glFogCoordd(GLdouble coord) {
    glFogCoordf(static_cast<GLfloat>(coord));
}

extern "C" void APIENTRY glFogCoorddv(const GLdouble* coord) {
    if (coord == nullptr) {
        return;
    }
    glFogCoordf(static_cast<GLfloat>(coord[0]));
}

// ── GL_SELECT / name stack ──────────────────────────────────────────

extern "C" void APIENTRY glSelectBuffer(GLsizei size, GLuint* buffer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->selectBufferCompat(size, buffer);
}

extern "C" GLint APIENTRY glRenderMode(GLenum mode) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return 0;
    }
    return ctx->renderModeCompat(mode);
}

// GL 4.6 compatibility section 21.4: the name stack commands are placed in
// a display list under construction; in COMPILE mode the stack changes
// when the list is called.
extern "C" void APIENTRY glInitNames(void) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([](appgl::GLContext& replayContext) {
            replayContext.initNamesCompat();
        })) {
        return;
    }
    ctx->initNamesCompat();
}

extern "C" void APIENTRY glPushName(GLuint name) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([name](appgl::GLContext& replayContext) {
            replayContext.pushNameCompat(name);
        })) {
        return;
    }
    ctx->pushNameCompat(name);
}

extern "C" void APIENTRY glPopName(void) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([](appgl::GLContext& replayContext) {
            replayContext.popNameCompat();
        })) {
        return;
    }
    ctx->popNameCompat();
}

extern "C" void APIENTRY glLoadName(GLuint name) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([name](appgl::GLContext& replayContext) {
            replayContext.loadNameCompat(name);
        })) {
        return;
    }
    ctx->loadNameCompat(name);
}

// ── Feedback mode ──────────────────────────────────────────────────

extern "C" void APIENTRY glFeedbackBuffer(GLsizei size, GLenum type, GLfloat* buffer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->feedbackBufferCompat(size, type, buffer);
}

extern "C" void APIENTRY glPassThrough(GLfloat token) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->passThroughCompat(token);
}

extern "C" void APIENTRY glVertexPointer(GLint size,
                                         GLenum type,
                                         GLsizei stride,
                                         const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(GL_VERTEX_ARRAY, size, type, stride, pointer);
}

extern "C" void APIENTRY glColorPointer(GLint size,
                                        GLenum type,
                                        GLsizei stride,
                                        const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(GL_COLOR_ARRAY, size, type, stride, pointer);
}

extern "C" void APIENTRY glSecondaryColorPointer(GLint size,
                                                  GLenum type,
                                                  GLsizei stride,
                                                  const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(
        GL_SECONDARY_COLOR_ARRAY, size, type, stride, pointer);
}

extern "C" void APIENTRY glTexCoordPointer(GLint size,
                                           GLenum type,
                                           GLsizei stride,
                                           const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(GL_TEXTURE_COORD_ARRAY, size, type, stride, pointer);
}

extern "C" void APIENTRY glNormalPointer(GLenum type,
                                         GLsizei stride,
                                         const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(GL_NORMAL_ARRAY, 3, type, stride, pointer);
}

extern "C" void APIENTRY glIndexPointer(GLenum type,
                                        GLsizei stride,
                                        const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(GL_INDEX_ARRAY, 1, type, stride, pointer);
}

extern "C" void APIENTRY glFogCoordPointer(GLenum type,
                                           GLsizei stride,
                                           const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayPointer(GL_FOG_COORD_ARRAY, 1, type, stride, pointer);
}

extern "C" void APIENTRY glEnableClientState(GLenum array) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayEnabled(array, true);
}

extern "C" void APIENTRY glDisableClientState(GLenum array) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyClientArrayEnabled(array, false);
}

namespace {
void setIndexedTextureCoordClientState(GLenum array,
                                       GLuint index,
                                       bool enabled,
                                       const char* functionName) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (array != GL_TEXTURE_COORD_ARRAY) {
        ctx->pushError(GL_INVALID_ENUM, functionName,
                       "EXT DSA indexed client-state commands only accept GL_TEXTURE_COORD_ARRAY");
        return;
    }
    (void)ctx->setLegacyTextureCoordArrayEnabledIndexed(index, enabled);
}

void getIndexedTextureCoordPointer(GLenum pname,
                                   GLuint index,
                                   void** params,
                                   const char* functionName) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (params == nullptr) {
        ctx->pushError(GL_INVALID_VALUE, functionName, "params must be non-null");
        return;
    }
    if (pname != GL_TEXTURE_COORD_ARRAY_POINTER) {
        ctx->pushError(GL_INVALID_ENUM, functionName,
                       "EXT DSA indexed pointer queries only accept GL_TEXTURE_COORD_ARRAY_POINTER");
        return;
    }
    if (!ctx->getLegacyTextureCoordArrayPointerIndexed(index, params)) {
        ctx->pushError(GL_INVALID_VALUE, functionName, "texture coordinate index is out of range");
    }
}
}  // namespace

extern "C" void APIENTRY glEnableClientStateIndexedEXT(GLenum array, GLuint index) {
    setIndexedTextureCoordClientState(array, index, true, "glEnableClientStateIndexedEXT");
}

extern "C" void APIENTRY glDisableClientStateIndexedEXT(GLenum array, GLuint index) {
    setIndexedTextureCoordClientState(array, index, false, "glDisableClientStateIndexedEXT");
}

extern "C" void APIENTRY glEnableClientStateiEXT(GLenum array, GLuint index) {
    setIndexedTextureCoordClientState(array, index, true, "glEnableClientStateiEXT");
}

extern "C" void APIENTRY glDisableClientStateiEXT(GLenum array, GLuint index) {
    setIndexedTextureCoordClientState(array, index, false, "glDisableClientStateiEXT");
}

extern "C" void APIENTRY glGetPointerIndexedvEXT(GLenum target, GLuint index, void** data) {
    getIndexedTextureCoordPointer(target, index, data, "glGetPointerIndexedvEXT");
}

extern "C" void APIENTRY glGetPointeri_vEXT(GLenum pname, GLuint index, void** params) {
    getIndexedTextureCoordPointer(pname, index, params, "glGetPointeri_vEXT");
}

extern "C" void APIENTRY glVertexArrayVertexOffsetEXT(
    GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayLegacyOffset(vaobj, buffer, GL_VERTEX_ARRAY, size, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayColorOffsetEXT(
    GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayLegacyOffset(vaobj, buffer, GL_COLOR_ARRAY, size, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayEdgeFlagOffsetEXT(
    GLuint vaobj, GLuint buffer, GLsizei stride, GLintptr offset) {
    setVertexArrayEdgeFlagOffset(vaobj, buffer, stride, offset);
}

extern "C" void APIENTRY glVertexArrayIndexOffsetEXT(
    GLuint vaobj, GLuint buffer, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayLegacyOffset(vaobj, buffer, GL_INDEX_ARRAY, 1, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayNormalOffsetEXT(
    GLuint vaobj, GLuint buffer, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayLegacyOffset(vaobj, buffer, GL_NORMAL_ARRAY, 3, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayTexCoordOffsetEXT(
    GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayTexCoordOffset(
        vaobj, buffer, GL_TEXTURE0, size, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayMultiTexCoordOffsetEXT(
    GLuint vaobj, GLuint buffer, GLenum texunit, GLint size, GLenum type,
    GLsizei stride, GLintptr offset) {
    setVertexArrayTexCoordOffset(
        vaobj, buffer, texunit, size, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayFogCoordOffsetEXT(
    GLuint vaobj, GLuint buffer, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayLegacyOffset(vaobj, buffer, GL_FOG_COORD_ARRAY, 1, type, stride, offset);
}

extern "C" void APIENTRY glVertexArraySecondaryColorOffsetEXT(
    GLuint vaobj, GLuint buffer, GLint size, GLenum type, GLsizei stride, GLintptr offset) {
    setVertexArrayLegacyOffset(
        vaobj, buffer, GL_SECONDARY_COLOR_ARRAY, size, type, stride, offset);
}

extern "C" void APIENTRY glVertexArrayVertexAttribOffsetEXT(
    GLuint vaobj, GLuint buffer, GLuint index, GLint size, GLenum type,
    GLboolean normalized, GLsizei stride, GLintptr offset) {
    setVertexArrayAttribOffset(
        vaobj, buffer, index, size, type, normalized, stride, offset,
        VertexArrayAttribPointerKind::Float);
}

extern "C" void APIENTRY glVertexArrayVertexAttribIOffsetEXT(
    GLuint vaobj, GLuint buffer, GLuint index, GLint size, GLenum type,
    GLsizei stride, GLintptr offset) {
    setVertexArrayAttribOffset(
        vaobj, buffer, index, size, type, GL_FALSE, stride, offset,
        VertexArrayAttribPointerKind::Integer);
}

extern "C" void APIENTRY glVertexArrayVertexAttribLOffsetEXT(
    GLuint vaobj, GLuint buffer, GLuint index, GLint size, GLenum type,
    GLsizei stride, GLintptr offset) {
    setVertexArrayAttribOffset(
        vaobj, buffer, index, size, type, GL_FALSE, stride, offset,
        VertexArrayAttribPointerKind::Long);
}

extern "C" void APIENTRY glEnableVertexArrayEXT(GLuint vaobj, GLenum array) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (array >= GL_TEXTURE0) {
        if (!context->clientActiveTexture(array)) {
            return;
        }
        (void)context->setLegacyClientArrayEnabled(GL_TEXTURE_COORD_ARRAY, true);
        return;
    }
    (void)context->setLegacyClientArrayEnabled(array, true);
}

extern "C" void APIENTRY glDisableVertexArrayEXT(GLuint vaobj, GLenum array) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (array >= GL_TEXTURE0) {
        if (!context->clientActiveTexture(array)) {
            return;
        }
        (void)context->setLegacyClientArrayEnabled(GL_TEXTURE_COORD_ARRAY, false);
        return;
    }
    (void)context->setLegacyClientArrayEnabled(array, false);
}

extern "C" void APIENTRY glEnableVertexArrayAttribEXT(GLuint vaobj, GLuint index) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    (void)context->enableVertexArrayAttrib(vaobj, index);
}

extern "C" void APIENTRY glDisableVertexArrayAttribEXT(GLuint vaobj, GLuint index) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    (void)context->disableVertexArrayAttrib(vaobj, index);
}

extern "C" void APIENTRY glGetVertexArrayIntegervEXT(
    GLuint vaobj, GLenum pname, GLint* param) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    (void)context->queryInteger(pname, param);
}

extern "C" void APIENTRY glGetVertexArrayIntegeri_vEXT(
    GLuint vaobj, GLuint index, GLenum pname, GLint* param) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (isTextureCoordIntegerPname(pname)) {
        if (!context->clientActiveTexture(GL_TEXTURE0 + index)) {
            return;
        }
        (void)context->queryInteger(pname, param);
        return;
    }
    (void)context->getVertexAttribInteger(index, pname, param);
}

extern "C" void APIENTRY glGetVertexArrayPointervEXT(
    GLuint vaobj, GLenum pname, void** param) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    (void)context->getPointer(pname, param);
}

extern "C" void APIENTRY glGetVertexArrayPointeri_vEXT(
    GLuint vaobj, GLuint index, GLenum pname, void** param) {
    auto* context = immediateContext();
    if (context == nullptr) {
        return;
    }
    ScopedVaoArrayBufferState restore(context);
    if (!withExtDsaVertexArray(context, vaobj)) {
        return;
    }
    if (pname == GL_TEXTURE_COORD_ARRAY_POINTER) {
        if (!context->clientActiveTexture(GL_TEXTURE0 + index)) {
            return;
        }
        (void)context->getPointer(pname, param);
        return;
    }
    (void)context->getVertexAttribPointer(index, pname, param);
}

// ── Raster pixel position / copy ─────────────────────────────────────

extern "C" void APIENTRY glRasterPos2d(GLdouble x, GLdouble y) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           0.0f,
                           1.0f);
}

extern "C" void APIENTRY glRasterPos2dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos2d(v[0], v[1]);
}

extern "C" void APIENTRY glRasterPos2f(GLfloat x, GLfloat y) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(x, y, 0.0f, 1.0f);
}

extern "C" void APIENTRY glRasterPos2fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos2f(v[0], v[1]);
}

extern "C" void APIENTRY glRasterPos2i(GLint x, GLint y) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           0.0f,
                           1.0f);
}

extern "C" void APIENTRY glRasterPos2iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos2i(v[0], v[1]);
}

extern "C" void APIENTRY glRasterPos2s(GLshort x, GLshort y) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           0.0f,
                           1.0f);
}

extern "C" void APIENTRY glRasterPos2sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos2s(v[0], v[1]);
}

extern "C" void APIENTRY glRasterPos3d(GLdouble x, GLdouble y, GLdouble z) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           static_cast<float>(z),
                           1.0f);
}

extern "C" void APIENTRY glRasterPos3dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos3d(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glRasterPos3f(GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(x, y, z, 1.0f);
}

extern "C" void APIENTRY glRasterPos3fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos3f(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glRasterPos3i(GLint x, GLint y, GLint z) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           static_cast<float>(z),
                           1.0f);
}

extern "C" void APIENTRY glRasterPos3iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos3i(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glRasterPos3s(GLshort x, GLshort y, GLshort z) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           static_cast<float>(z),
                           1.0f);
}

extern "C" void APIENTRY glRasterPos3sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos3s(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glRasterPos4d(GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           static_cast<float>(z),
                           static_cast<float>(w));
}

extern "C" void APIENTRY glRasterPos4dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos4d(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glRasterPos4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(x, y, z, w);
}

extern "C" void APIENTRY glRasterPos4fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos4f(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glRasterPos4i(GLint x, GLint y, GLint z, GLint w) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           static_cast<float>(z),
                           static_cast<float>(w));
}

extern "C" void APIENTRY glRasterPos4iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos4i(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glRasterPos4s(GLshort x, GLshort y, GLshort z, GLshort w) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setRasterPosition(static_cast<float>(x),
                           static_cast<float>(y),
                           static_cast<float>(z),
                           static_cast<float>(w));
}

extern "C" void APIENTRY glRasterPos4sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glRasterPos4s(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glWindowPos2i(GLint x, GLint y) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setWindowRasterPosition(static_cast<GLfloat>(x),
                                 static_cast<GLfloat>(y));
}

extern "C" void APIENTRY glWindowPos2iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos2i(v[0], v[1]);
}

extern "C" void APIENTRY glWindowPos2f(GLfloat x, GLfloat y) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setWindowRasterPosition(x, y);
}

extern "C" void APIENTRY glWindowPos2fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos2f(v[0], v[1]);
}

extern "C" void APIENTRY glWindowPos2d(GLdouble x, GLdouble y) {
    glWindowPos2f(static_cast<GLfloat>(x), static_cast<GLfloat>(y));
}

extern "C" void APIENTRY glWindowPos2dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos2d(v[0], v[1]);
}

extern "C" void APIENTRY glWindowPos2s(GLshort x, GLshort y) {
    glWindowPos2i(x, y);
}

extern "C" void APIENTRY glWindowPos2sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos2s(v[0], v[1]);
}

extern "C" void APIENTRY glWindowPos3f(GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setWindowRasterPosition(x, y, z);
}

extern "C" void APIENTRY glWindowPos3fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos3f(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glWindowPos3d(GLdouble x, GLdouble y, GLdouble z) {
    glWindowPos3f(static_cast<GLfloat>(x),
                  static_cast<GLfloat>(y),
                  static_cast<GLfloat>(z));
}

extern "C" void APIENTRY glWindowPos3dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos3d(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glWindowPos3i(GLint x, GLint y, GLint z) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setWindowRasterPosition(static_cast<GLfloat>(x),
                                 static_cast<GLfloat>(y),
                                 static_cast<GLfloat>(z));
}

extern "C" void APIENTRY glWindowPos3iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos3i(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glWindowPos3s(GLshort x, GLshort y, GLshort z) {
    glWindowPos3i(x, y, z);
}

extern "C" void APIENTRY glWindowPos3sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glWindowPos3s(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glCopyPixels(GLint x,
                                      GLint y,
                                      GLsizei width,
                                      GLsizei height,
                                      GLenum type) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: placed in a display list under
    // construction; in COMPILE mode the copy is made when the list is
    // called, from the framebuffer and at the raster position current
    // then.
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback(
            [x, y, width, height, type](appgl::GLContext& replayContext) {
                (void)replayContext.copyPixelsCompat(x, y, width, height, type);
            })) {
        return;
    }
    (void)ctx->copyPixelsCompat(x, y, width, height, type);
}

extern "C" void APIENTRY glClearAccum(GLfloat red,
                                      GLfloat green,
                                      GLfloat blue,
                                      GLfloat alpha) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: placed in a display list under
    // construction, as the other clear values are.
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback(
            [red, green, blue, alpha](appgl::GLContext& replayContext) {
                replayContext.setAccumClearCompat(red, green, blue, alpha);
            })) {
        return;
    }
    ctx->setAccumClearCompat(red, green, blue, alpha);
}

extern "C" void APIENTRY glAccum(GLenum op, GLfloat value) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // Placed in a display list under construction, as CopyPixels is.
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([op, value](appgl::GLContext& replayContext) {
            (void)replayContext.accumCompat(op, value);
        })) {
        return;
    }
    (void)ctx->accumCompat(op, value);
}

extern "C" void APIENTRY glDrawPixels(GLsizei width,
                                      GLsizei height,
                                      GLenum format,
                                      GLenum type,
                                      const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->drawPixelsCompat(width, height, format, type, pixels);
}

extern "C" void APIENTRY glBitmap(GLsizei width,
                                  GLsizei height,
                                  GLfloat xorig,
                                  GLfloat yorig,
                                  GLfloat xmove,
                                  GLfloat ymove,
                                  const GLubyte* bitmap) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->bitmapCompat(width, height, xorig, yorig, xmove, ymove, bitmap);
}

extern "C" void APIENTRY glPixelZoom(GLfloat xfactor, GLfloat yfactor) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setPixelZoomCompat(xfactor, yfactor);
}

// GL 4.6 compatibility section 8.4.3: the entries are taken in the
// command's type (from the bound pixel unpack buffer when there is one) and
// converted as the context's table keeps them.
extern "C" void APIENTRY glPixelMapfv(GLenum map,
                                      GLsizei mapsize,
                                      const GLfloat* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->pixelMapTypedCompat(map, mapsize, GL_FLOAT, values);
}

extern "C" void APIENTRY glPixelMapuiv(GLenum map,
                                       GLsizei mapsize,
                                       const GLuint* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->pixelMapTypedCompat(map, mapsize, GL_UNSIGNED_INT, values);
}

extern "C" void APIENTRY glPixelMapusv(GLenum map,
                                       GLsizei mapsize,
                                       const GLushort* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->pixelMapTypedCompat(map, mapsize, GL_UNSIGNED_SHORT, values);
}

// GL 4.6 compatibility section 8.4.3.1: a map's whole table, in the
// command's type, into client memory or the bound pixel pack buffer.
extern "C" void APIENTRY glGetPixelMapfv(GLenum map, GLfloat* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPixelMapCompat(map, GL_FLOAT, 0, false, values);
}

extern "C" void APIENTRY glGetPixelMapuiv(GLenum map, GLuint* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPixelMapCompat(map, GL_UNSIGNED_INT, 0, false, values);
}

extern "C" void APIENTRY glGetPixelMapusv(GLenum map, GLushort* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPixelMapCompat(map, GL_UNSIGNED_SHORT, 0, false, values);
}

extern "C" void APIENTRY glGetnPixelMapfv(GLenum map, GLsizei bufSize, GLfloat* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPixelMapCompat(map, GL_FLOAT, bufSize, true, values);
}

extern "C" void APIENTRY glGetnPixelMapuiv(GLenum map, GLsizei bufSize, GLuint* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPixelMapCompat(map, GL_UNSIGNED_INT, bufSize, true, values);
}

extern "C" void APIENTRY glGetnPixelMapusv(GLenum map, GLsizei bufSize, GLushort* values) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->getPixelMapCompat(map, GL_UNSIGNED_SHORT, bufSize, true, values);
}

extern "C" void APIENTRY glPixelTransferf(GLenum pname, GLfloat param) {
    if (!appgl::appglCompatProfileEnabled()) {
        appgl::Runtime::shared().recordFixedFunctionStub("glPixelTransferf");
        return;
    }
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: placed in a display list under
    // construction; in COMPILE mode the pixel transfer state changes when
    // the list is called.
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([pname, param](appgl::GLContext& replayContext) {
            (void)replayContext.pixelTransferCompat(pname, param);
        })) {
        return;
    }
    (void)ctx->pixelTransferCompat(pname, param);
}

extern "C" void APIENTRY glPixelTransferi(GLenum pname, GLint param) {
    if (!appgl::appglCompatProfileEnabled()) {
        appgl::Runtime::shared().recordFixedFunctionStub("glPixelTransferi");
        return;
    }
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    if (ctx->displayListCompiling() &&
        ctx->recordDisplayListCallback([pname, param](appgl::GLContext& replayContext) {
            (void)replayContext.pixelTransferCompat(pname, static_cast<GLfloat>(param));
        })) {
        return;
    }
    (void)ctx->pixelTransferCompat(pname, static_cast<GLfloat>(param));
}

extern "C" void APIENTRY glClipPlane(GLenum plane, const GLdouble* equation) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    // GL 4.6 compatibility section 21.4: placed in a display list under
    // construction with its four coefficients; in COMPILE mode the plane is
    // set, and transformed by the inverse of the model-view matrix current
    // then, when the list is called.
    if (equation != nullptr && ctx->displayListCompiling()) {
        const GLdouble values[4] = {equation[0], equation[1], equation[2], equation[3]};
        if (ctx->recordDisplayListCallback([plane, values](appgl::GLContext& replayContext) {
                replayContext.setClipPlaneCompat(plane, values);
            })) {
            return;
        }
    }
    ctx->setClipPlaneCompat(plane, equation);
}

extern "C" void APIENTRY glNormal3f(GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setNormalCompat(x, y, z);
}

extern "C" void APIENTRY glNormal3fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glNormal3f(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glNormal3d(GLdouble x, GLdouble y, GLdouble z) {
    glNormal3f(static_cast<GLfloat>(x),
               static_cast<GLfloat>(y),
               static_cast<GLfloat>(z));
}

extern "C" void APIENTRY glNormal3dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glNormal3d(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glNormal3i(GLint x, GLint y, GLint z) {
    glNormal3f(static_cast<GLfloat>(x),
               static_cast<GLfloat>(y),
               static_cast<GLfloat>(z));
}

extern "C" void APIENTRY glNormal3iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glNormal3i(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glNormal3s(GLshort x, GLshort y, GLshort z) {
    glNormal3f(static_cast<GLfloat>(x),
               static_cast<GLfloat>(y),
               static_cast<GLfloat>(z));
}

extern "C" void APIENTRY glNormal3sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glNormal3s(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glNormal3b(GLbyte x, GLbyte y, GLbyte z) {
    glNormal3f(static_cast<GLfloat>(x),
               static_cast<GLfloat>(y),
               static_cast<GLfloat>(z));
}

extern "C" void APIENTRY glNormal3bv(const GLbyte* v) {
    if (v == nullptr) {
        return;
    }
    glNormal3b(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glLightfv(GLenum light, GLenum pname, const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setLightFloatCompat(light, pname, params);
}

extern "C" void APIENTRY glLightf(GLenum light, GLenum pname, GLfloat param) {
    if (appglLightParameterValueCount(pname) > 1) {
        appglRefuseNonScalarLightingParameter(immediateContext(), "glLightf", false);
        return;
    }
    const GLfloat values[4] = {param, param, param, param};
    glLightfv(light, pname, values);
}

extern "C" void APIENTRY glLightiv(GLenum light, GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return;
    }
    // Only the values the parameter has are read: three for the spot
    // direction, four for the colours and the position, one otherwise.
    GLfloat values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const std::size_t count = appglLightParameterValueCount(pname);
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<GLfloat>(params[i]);
    }
    glLightfv(light, pname, values);
}

extern "C" void APIENTRY glLighti(GLenum light, GLenum pname, GLint param) {
    if (appglLightParameterValueCount(pname) > 1) {
        appglRefuseNonScalarLightingParameter(immediateContext(), "glLighti", false);
        return;
    }
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glLightfv(light, pname, values);
}

extern "C" void APIENTRY glTexEnvfv(GLenum target, GLenum pname, const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    const std::size_t count = appglExtDsaTexEnvElementCount(pname);
    std::vector<GLfloat> captured;
    if (params != nullptr) {
        captured.assign(params, params + count);
    }
    if (ctx->recordDisplayListCallback(
            [target, pname, captured](appgl::GLContext& replayCtx) {
                replayCtx.setTexEnvFloatCompat(
                    target, pname,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    ctx->setTexEnvFloatCompat(target, pname, params);
}

extern "C" void APIENTRY glGetTexEnvfv(GLenum target, GLenum pname, GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->getTexEnvFloatCompat(target, pname, params);
}

extern "C" void APIENTRY glGetTexEnviv(GLenum target, GLenum pname, GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->getTexEnvIntegerCompat(target, pname, params);
}

extern "C" void APIENTRY glTexEnvf(GLenum target, GLenum pname, GLfloat param) {
    const GLfloat values[4] = {param, param, param, param};
    glTexEnvfv(target, pname, values);
}

extern "C" void APIENTRY glTexEnviv(GLenum target, GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return;
    }
    if (pname != GL_TEXTURE_ENV_COLOR) {
        const GLfloat value = static_cast<GLfloat>(params[0]);
        glTexEnvfv(target, pname, &value);
        return;
    }
    const GLfloat values[4] = {
        static_cast<GLfloat>(params[0]),
        static_cast<GLfloat>(params[1]),
        static_cast<GLfloat>(params[2]),
        static_cast<GLfloat>(params[3]),
    };
    glTexEnvfv(target, pname, values);
}

extern "C" void APIENTRY glTexEnvi(GLenum target, GLenum pname, GLint param) {
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glTexEnvfv(target, pname, values);
}

extern "C" void APIENTRY glTexGenfv(GLenum coord, GLenum pname, const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    const std::size_t count = appglExtDsaTexGenElementCount(pname);
    std::vector<GLfloat> captured;
    if (params != nullptr) {
        captured.assign(params, params + count);
    }
    if (ctx->recordDisplayListCallback(
            [coord, pname, captured](appgl::GLContext& replayCtx) {
                replayCtx.setTexGenFloatCompat(
                    coord, pname,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    ctx->setTexGenFloatCompat(coord, pname, params);
}

extern "C" void APIENTRY glGetTexGenfv(GLenum coord, GLenum pname, GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->getTexGenFloatCompat(coord, pname, params);
}

extern "C" void APIENTRY glGetTexGeniv(GLenum coord, GLenum pname, GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->getTexGenIntegerCompat(coord, pname, params);
}

extern "C" void APIENTRY glGetTexGendv(GLenum coord, GLenum pname, GLdouble* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->getTexGenDoubleCompat(coord, pname, params);
}

extern "C" void APIENTRY glTexGenf(GLenum coord, GLenum pname, GLfloat param) {
    const GLfloat values[4] = {param, param, param, param};
    glTexGenfv(coord, pname, values);
}

extern "C" void APIENTRY glTexGendv(GLenum coord, GLenum pname, const GLdouble* params) {
    if (params == nullptr) {
        return;
    }
    if (pname == GL_TEXTURE_GEN_MODE) {
        const GLfloat value = static_cast<GLfloat>(params[0]);
        glTexGenfv(coord, pname, &value);
        return;
    }
    const GLfloat values[4] = {
        static_cast<GLfloat>(params[0]),
        static_cast<GLfloat>(params[1]),
        static_cast<GLfloat>(params[2]),
        static_cast<GLfloat>(params[3]),
    };
    glTexGenfv(coord, pname, values);
}

extern "C" void APIENTRY glTexGend(GLenum coord, GLenum pname, GLdouble param) {
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glTexGenfv(coord, pname, values);
}

extern "C" void APIENTRY glTexGeniv(GLenum coord, GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return;
    }
    if (pname == GL_TEXTURE_GEN_MODE) {
        const GLfloat value = static_cast<GLfloat>(params[0]);
        glTexGenfv(coord, pname, &value);
        return;
    }
    const GLfloat values[4] = {
        static_cast<GLfloat>(params[0]),
        static_cast<GLfloat>(params[1]),
        static_cast<GLfloat>(params[2]),
        static_cast<GLfloat>(params[3]),
    };
    glTexGenfv(coord, pname, values);
}

extern "C" void APIENTRY glTexGeni(GLenum coord, GLenum pname, GLint param) {
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glTexGenfv(coord, pname, values);
}

extern "C" void APIENTRY glTextureParameterfEXT(GLuint texture,
                                                GLenum target,
                                                GLenum pname,
                                                GLfloat param) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [texture, target, pname, param](appgl::GLContext& replayCtx) {
                appglWithTextureBinding(replayCtx, texture, target,
                    "glTextureParameterfEXT",
                    [&]() {
                        if (!appglExtDsaScalarTexParameterRefused(replayCtx, pname, "glTextureParameterfEXT")) {
                            (void)replayCtx.texParameterFloat(target, pname, &param);
                        }
                    });
            })) {
        return;
    }
    appglWithTextureBinding(*ctx, texture, target, "glTextureParameterfEXT",
        [&]() {
            if (!appglExtDsaScalarTexParameterRefused(*ctx, pname, "glTextureParameterfEXT")) {
                (void)ctx->texParameterFloat(target, pname, &param);
            }
        });
}

extern "C" void APIENTRY glTextureParameterfvEXT(GLuint texture,
                                                 GLenum target,
                                                 GLenum pname,
                                                 const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexParameterElementCount(pname);
    std::vector<GLfloat> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [texture, target, pname, captured](appgl::GLContext& replayCtx) {
                appglWithTextureBinding(replayCtx, texture, target,
                    "glTextureParameterfvEXT",
                    [&]() { (void)replayCtx.texParameterFloat(
                        target, pname, captured.empty() ? nullptr : captured.data()); });
            })) {
        return;
    }
    appglWithTextureBinding(*ctx, texture, target, "glTextureParameterfvEXT",
        [&]() { (void)ctx->texParameterFloat(target, pname, params); });
}

extern "C" void APIENTRY glTextureParameteriEXT(GLuint texture,
                                                GLenum target,
                                                GLenum pname,
                                                GLint param) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [texture, target, pname, param](appgl::GLContext& replayCtx) {
                appglWithTextureBinding(replayCtx, texture, target,
                    "glTextureParameteriEXT",
                    [&]() {
                        if (!appglExtDsaScalarTexParameterRefused(replayCtx, pname, "glTextureParameteriEXT")) {
                            (void)replayCtx.texParameterInteger(target, pname, &param);
                        }
                    });
            })) {
        return;
    }
    appglWithTextureBinding(*ctx, texture, target, "glTextureParameteriEXT",
        [&]() {
            if (!appglExtDsaScalarTexParameterRefused(*ctx, pname, "glTextureParameteriEXT")) {
                (void)ctx->texParameterInteger(target, pname, &param);
            }
        });
}

extern "C" void APIENTRY glTextureParameterivEXT(GLuint texture,
                                                 GLenum target,
                                                 GLenum pname,
                                                 const GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexParameterElementCount(pname);
    std::vector<GLint> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [texture, target, pname, captured](appgl::GLContext& replayCtx) {
                appglWithTextureBinding(replayCtx, texture, target,
                    "glTextureParameterivEXT",
                    [&]() { (void)replayCtx.texParameterInteger(
                        target, pname, captured.empty() ? nullptr : captured.data()); });
            })) {
        return;
    }
    appglWithTextureBinding(*ctx, texture, target, "glTextureParameterivEXT",
        [&]() { (void)ctx->texParameterInteger(target, pname, params); });
}

extern "C" void APIENTRY glTextureParameterIivEXT(GLuint texture,
                                                  GLenum target,
                                                  GLenum pname,
                                                  const GLint* params) {
    glTextureParameterivEXT(texture, target, pname, params);
}

extern "C" void APIENTRY glTextureParameterIuivEXT(GLuint texture,
                                                   GLenum target,
                                                   GLenum pname,
                                                   const GLuint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexParameterElementCount(pname);
    std::vector<GLuint> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [texture, target, pname, captured](appgl::GLContext& replayCtx) {
                appglWithTextureBinding(replayCtx, texture, target,
                    "glTextureParameterIuivEXT",
                    [&]() { (void)replayCtx.texParameterUnsignedInteger(
                        target, pname, captured.empty() ? nullptr : captured.data()); });
            })) {
        return;
    }
    appglWithTextureBinding(*ctx, texture, target, "glTextureParameterIuivEXT",
        [&]() { (void)ctx->texParameterUnsignedInteger(target, pname, params); });
}

extern "C" void APIENTRY glGetTextureParameterfvEXT(GLuint texture,
                                                    GLenum target,
                                                    GLenum pname,
                                                    GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithTextureBinding(*ctx, texture, target, "glGetTextureParameterfvEXT",
        [&]() { (void)ctx->getTexParameterFloat(target, pname, params); });
}

extern "C" void APIENTRY glGetTextureParameterivEXT(GLuint texture,
                                                    GLenum target,
                                                    GLenum pname,
                                                    GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithTextureBinding(*ctx, texture, target, "glGetTextureParameterivEXT",
        [&]() { (void)ctx->getTexParameterInteger(target, pname, params); });
}

extern "C" void APIENTRY glGetTextureParameterIivEXT(GLuint texture,
                                                     GLenum target,
                                                     GLenum pname,
                                                     GLint* params) {
    glGetTextureParameterivEXT(texture, target, pname, params);
}

extern "C" void APIENTRY glGetTextureParameterIuivEXT(GLuint texture,
                                                      GLenum target,
                                                      GLenum pname,
                                                      GLuint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithTextureBinding(*ctx, texture, target, "glGetTextureParameterIuivEXT",
        [&]() { (void)ctx->getTexParameterUnsignedInteger(target, pname, params); });
}

extern "C" void APIENTRY glTextureImage1DEXT(GLuint texture, GLenum target,
                                             GLint level, GLint internalformat,
                                             GLsizei width, GLint border,
                                             GLenum format, GLenum type,
                                             const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, 1, 1, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureImage1DEXTExecute(replayCtx, texture, target, level,
                    internalformat, width, border, format, type,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    appglTextureImage1DEXTExecute(*ctx, texture, target, level, internalformat,
                                  width, border, format, type, pixels);
}

extern "C" void APIENTRY glTextureImage2DEXT(GLuint texture, GLenum target,
                                             GLint level, GLint internalformat,
                                             GLsizei width, GLsizei height,
                                             GLint border, GLenum format,
                                             GLenum type, const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height, 1,
                                             pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureImage2DEXTExecute(replayCtx, texture, target, level,
                    internalformat, width, height, border, format, type,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    appglTextureImage2DEXTExecute(*ctx, texture, target, level, internalformat,
                                  width, height, border, format, type, pixels);
}

extern "C" void APIENTRY glTextureImage3DEXT(GLuint texture, GLenum target,
                                             GLint level, GLint internalformat,
                                             GLsizei width, GLsizei height,
                                             GLsizei depth, GLint border,
                                             GLenum format, GLenum type,
                                             const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height,
                                             depth, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureImage3DEXTExecute(replayCtx, texture, target, level,
                    internalformat, width, height, depth, border, format, type,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    appglTextureImage3DEXTExecute(*ctx, texture, target, level, internalformat,
                                  width, height, depth, border, format, type,
                                  pixels);
}

extern "C" void APIENTRY glTextureSubImage1DEXT(GLuint texture, GLenum target,
                                                GLint level, GLint xoffset,
                                                GLsizei width, GLenum format,
                                                GLenum type,
                                                const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, 1, 1, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureSubImage1DEXTExecute(replayCtx, texture, target,
                    level, xoffset, width, format, type,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    appglTextureSubImage1DEXTExecute(*ctx, texture, target, level, xoffset,
                                     width, format, type, pixels);
}

extern "C" void APIENTRY glTextureSubImage2DEXT(GLuint texture, GLenum target,
                                                GLint level, GLint xoffset,
                                                GLint yoffset, GLsizei width,
                                                GLsizei height, GLenum format,
                                                GLenum type,
                                                const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height, 1,
                                             pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureSubImage2DEXTExecute(replayCtx, texture, target,
                    level, xoffset, yoffset, width, height, format, type,
                    captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    appglTextureSubImage2DEXTExecute(*ctx, texture, target, level, xoffset,
                                     yoffset, width, height, format, type,
                                     pixels);
}

extern "C" void APIENTRY glTextureSubImage3DEXT(GLuint texture, GLenum target,
                                                GLint level, GLint xoffset,
                                                GLint yoffset, GLint zoffset,
                                                GLsizei width, GLsizei height,
                                                GLsizei depth, GLenum format,
                                                GLenum type,
                                                const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height,
                                             depth, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureSubImage3DEXTExecute(replayCtx, texture, target,
                    level, xoffset, yoffset, zoffset, width, height, depth,
                    format, type, captured.empty() ? nullptr : captured.data());
            })) {
        return;
    }
    appglTextureSubImage3DEXTExecute(*ctx, texture, target, level, xoffset,
                                     yoffset, zoffset, width, height, depth,
                                     format, type, pixels);
}

extern "C" void APIENTRY glTextureStorage1DEXT(GLuint texture, GLenum target,
                                               GLsizei levels,
                                               GLenum internalformat,
                                               GLsizei width) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureStorage1DEXTExecute(replayCtx, texture, target,
                    levels, internalformat, width);
            })) {
        return;
    }
    appglTextureStorage1DEXTExecute(*ctx, texture, target, levels,
                                    internalformat, width);
}

extern "C" void APIENTRY glTextureStorage2DEXT(GLuint texture, GLenum target,
                                               GLsizei levels,
                                               GLenum internalformat,
                                               GLsizei width,
                                               GLsizei height) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureStorage2DEXTExecute(replayCtx, texture, target,
                    levels, internalformat, width, height);
            })) {
        return;
    }
    appglTextureStorage2DEXTExecute(*ctx, texture, target, levels,
                                    internalformat, width, height);
}

extern "C" void APIENTRY glTextureStorage3DEXT(GLuint texture, GLenum target,
                                               GLsizei levels,
                                               GLenum internalformat,
                                               GLsizei width,
                                               GLsizei height,
                                               GLsizei depth) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglTextureStorage3DEXTExecute(replayCtx, texture, target,
                    levels, internalformat, width, height, depth);
            })) {
        return;
    }
    appglTextureStorage3DEXTExecute(*ctx, texture, target, levels,
                                    internalformat, width, height, depth);
}

// ARB_texture_buffer_range with EXT_direct_state_access: glTexBufferRange
// on a named texture. The texture is bound around the attachment (an unused
// name is created on first use; the previous binding is restored), so the
// range, alignment, zero-buffer and error rules are glTexBufferRange's. Like
// glTexBufferRange it executes at once, also while a display list is being
// compiled.
extern "C" void APIENTRY glTextureBufferRangeEXT(GLuint texture, GLenum target,
                                                 GLenum internalformat,
                                                 GLuint buffer,
                                                 GLintptr offset,
                                                 GLsizeiptr size) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (target != GL_TEXTURE_BUFFER) {
        ctx->pushError(GL_INVALID_ENUM, "glTextureBufferRangeEXT",
                       "target must be GL_TEXTURE_BUFFER");
        return;
    }
    appglWithTextureBinding(*ctx, texture, target, "glTextureBufferRangeEXT",
        [&]() { (void)ctx->texBufferRange(target, internalformat, buffer, offset, size); });
}

extern "C" void APIENTRY glCopyTextureImage1DEXT(GLuint texture, GLenum target,
                                                 GLint level,
                                                 GLenum internalformat,
                                                 GLint x, GLint y,
                                                 GLsizei width,
                                                 GLint border) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglCopyTextureImage1DEXTExecute(replayCtx, texture, target,
                    level, internalformat, x, y, width, border);
            })) {
        return;
    }
    appglCopyTextureImage1DEXTExecute(*ctx, texture, target, level,
                                      internalformat, x, y, width, border);
}

extern "C" void APIENTRY glCopyTextureImage2DEXT(GLuint texture, GLenum target,
                                                 GLint level,
                                                 GLenum internalformat,
                                                 GLint x, GLint y,
                                                 GLsizei width,
                                                 GLsizei height,
                                                 GLint border) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglCopyTextureImage2DEXTExecute(replayCtx, texture, target,
                    level, internalformat, x, y, width, height, border);
            })) {
        return;
    }
    appglCopyTextureImage2DEXTExecute(*ctx, texture, target, level,
                                      internalformat, x, y, width, height,
                                      border);
}

extern "C" void APIENTRY glCopyTextureSubImage1DEXT(GLuint texture,
                                                    GLenum target, GLint level,
                                                    GLint xoffset, GLint x,
                                                    GLint y, GLsizei width) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglCopyTextureSubImage1DEXTExecute(replayCtx, texture,
                    target, level, xoffset, x, y, width);
            })) {
        return;
    }
    appglCopyTextureSubImage1DEXTExecute(*ctx, texture, target, level,
                                         xoffset, x, y, width);
}

extern "C" void APIENTRY glCopyTextureSubImage2DEXT(GLuint texture,
                                                    GLenum target, GLint level,
                                                    GLint xoffset,
                                                    GLint yoffset, GLint x,
                                                    GLint y, GLsizei width,
                                                    GLsizei height) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglCopyTextureSubImage2DEXTExecute(replayCtx, texture,
                    target, level, xoffset, yoffset, x, y, width, height);
            })) {
        return;
    }
    appglCopyTextureSubImage2DEXTExecute(*ctx, texture, target, level,
                                         xoffset, yoffset, x, y, width,
                                         height);
}

extern "C" void APIENTRY glCopyTextureSubImage3DEXT(GLuint texture,
                                                    GLenum target, GLint level,
                                                    GLint xoffset,
                                                    GLint yoffset,
                                                    GLint zoffset, GLint x,
                                                    GLint y, GLsizei width,
                                                    GLsizei height) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglCopyTextureSubImage3DEXTExecute(replayCtx, texture,
                    target, level, xoffset, yoffset, zoffset, x, y, width,
                    height);
            })) {
        return;
    }
    appglCopyTextureSubImage3DEXTExecute(*ctx, texture, target, level,
                                         xoffset, yoffset, zoffset, x, y,
                                         width, height);
}

extern "C" void APIENTRY glGetTextureImageEXT(GLuint texture, GLenum target,
                                              GLint level, GLenum format,
                                              GLenum type, void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    (void)ctx->getTextureImage(texture, level, format, type, 0, pixels, target);
}

extern "C" void APIENTRY glGetTextureLevelParameterfvEXT(GLuint texture,
                                                         GLenum target,
                                                         GLint level,
                                                         GLenum pname,
                                                         GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    GLint value = 0;
    if (ctx->getTextureLevelParameteriv(texture, level, pname, &value,
                                        target) &&
        params != nullptr) {
        params[0] = static_cast<GLfloat>(value);
    }
}

extern "C" void APIENTRY glGetTextureLevelParameterivEXT(GLuint texture,
                                                         GLenum target,
                                                         GLint level,
                                                         GLenum pname,
                                                         GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    (void)ctx->getTextureLevelParameteriv(texture, level, pname, params,
                                          target);
}

extern "C" void APIENTRY glBindMultiTextureEXT(GLenum texunit,
                                               GLenum target,
                                               GLuint texture) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.bindTexture(
                        appglExtDsaBindingTarget(target), texture);
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->bindTexture(appglExtDsaBindingTarget(target), texture);
    });
}

extern "C" void APIENTRY glMultiTexEnvfvEXT(GLenum texunit,
                                            GLenum target,
                                            GLenum pname,
                                            const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexEnvElementCount(pname);
    std::vector<GLfloat> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [texunit, target, pname, captured](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    replayCtx.setTexEnvFloatCompat(
                        target, pname,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        ctx->setTexEnvFloatCompat(target, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexEnvfEXT(GLenum texunit,
                                           GLenum target,
                                           GLenum pname,
                                           GLfloat param) {
    const GLfloat values[4] = {param, param, param, param};
    glMultiTexEnvfvEXT(texunit, target, pname, values);
}

extern "C" void APIENTRY glMultiTexEnvivEXT(GLenum texunit,
                                            GLenum target,
                                            GLenum pname,
                                            const GLint* params) {
    if (params == nullptr) return;
    const std::size_t count = appglExtDsaTexEnvElementCount(pname);
    GLfloat values[4] = {};
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<GLfloat>(params[i]);
    }
    glMultiTexEnvfvEXT(texunit, target, pname, values);
}

extern "C" void APIENTRY glMultiTexEnviEXT(GLenum texunit,
                                           GLenum target,
                                           GLenum pname,
                                           GLint param) {
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glMultiTexEnvfvEXT(texunit, target, pname, values);
}

extern "C" void APIENTRY glGetMultiTexEnvfvEXT(GLenum texunit,
                                               GLenum target,
                                               GLenum pname,
                                               GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexEnvFloatCompat(target, pname, params);
    });
}

extern "C" void APIENTRY glGetMultiTexEnvivEXT(GLenum texunit,
                                               GLenum target,
                                               GLenum pname,
                                               GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexEnvIntegerCompat(target, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexGenfvEXT(GLenum texunit,
                                            GLenum coord,
                                            GLenum pname,
                                            const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexGenElementCount(pname);
    std::vector<GLfloat> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [texunit, coord, pname, captured](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    replayCtx.setTexGenFloatCompat(
                        coord, pname,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        ctx->setTexGenFloatCompat(coord, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexGenfEXT(GLenum texunit,
                                           GLenum coord,
                                           GLenum pname,
                                           GLfloat param) {
    const GLfloat values[4] = {param, param, param, param};
    glMultiTexGenfvEXT(texunit, coord, pname, values);
}

extern "C" void APIENTRY glMultiTexGendvEXT(GLenum texunit,
                                            GLenum coord,
                                            GLenum pname,
                                            const GLdouble* params) {
    if (params == nullptr) return;
    const std::size_t count = appglExtDsaTexGenElementCount(pname);
    GLfloat values[4] = {};
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<GLfloat>(params[i]);
    }
    glMultiTexGenfvEXT(texunit, coord, pname, values);
}

extern "C" void APIENTRY glMultiTexGendEXT(GLenum texunit,
                                           GLenum coord,
                                           GLenum pname,
                                           GLdouble param) {
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glMultiTexGenfvEXT(texunit, coord, pname, values);
}

extern "C" void APIENTRY glMultiTexGenivEXT(GLenum texunit,
                                            GLenum coord,
                                            GLenum pname,
                                            const GLint* params) {
    if (params == nullptr) return;
    const std::size_t count = appglExtDsaTexGenElementCount(pname);
    GLfloat values[4] = {};
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<GLfloat>(params[i]);
    }
    glMultiTexGenfvEXT(texunit, coord, pname, values);
}

extern "C" void APIENTRY glMultiTexGeniEXT(GLenum texunit,
                                           GLenum coord,
                                           GLenum pname,
                                           GLint param) {
    const GLfloat values[4] = {
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
        static_cast<GLfloat>(param),
    };
    glMultiTexGenfvEXT(texunit, coord, pname, values);
}

extern "C" void APIENTRY glGetMultiTexGenfvEXT(GLenum texunit,
                                               GLenum coord,
                                               GLenum pname,
                                               GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexGenFloatCompat(coord, pname, params);
    });
}

extern "C" void APIENTRY glGetMultiTexGenivEXT(GLenum texunit,
                                               GLenum coord,
                                               GLenum pname,
                                               GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexGenIntegerCompat(coord, pname, params);
    });
}

extern "C" void APIENTRY glGetMultiTexGendvEXT(GLenum texunit,
                                               GLenum coord,
                                               GLenum pname,
                                               GLdouble* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexGenDoubleCompat(coord, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexCoordPointerEXT(GLenum texunit,
                                                   GLint size,
                                                   GLenum type,
                                                   GLsizei stride,
                                                   const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    ScopedClientActiveTextureUnitRestore client(ctx, texunit);
    if (client.valid()) {
        (void)ctx->setLegacyClientArrayPointer(
            GL_TEXTURE_COORD_ARRAY, size, type, stride, pointer);
    }
}

extern "C" void APIENTRY glMultiTexParameterfEXT(GLenum texunit,
                                                 GLenum target,
                                                 GLenum pname,
                                                 GLfloat param) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    if (!appglExtDsaScalarTexParameterRefused(replayCtx, pname, "glMultiTexParameterfEXT")) {
                        (void)replayCtx.texParameterFloat(target, pname, &param);
                    }
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        if (!appglExtDsaScalarTexParameterRefused(*ctx, pname, "glMultiTexParameterfEXT")) {
            (void)ctx->texParameterFloat(target, pname, &param);
        }
    });
}

extern "C" void APIENTRY glMultiTexParameterfvEXT(GLenum texunit,
                                                  GLenum target,
                                                  GLenum pname,
                                                  const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexParameterElementCount(pname);
    std::vector<GLfloat> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texParameterFloat(
                        target, pname,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texParameterFloat(target, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexParameteriEXT(GLenum texunit,
                                                 GLenum target,
                                                 GLenum pname,
                                                 GLint param) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    if (!appglExtDsaScalarTexParameterRefused(replayCtx, pname, "glMultiTexParameteriEXT")) {
                        (void)replayCtx.texParameterInteger(target, pname, &param);
                    }
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        if (!appglExtDsaScalarTexParameterRefused(*ctx, pname, "glMultiTexParameteriEXT")) {
            (void)ctx->texParameterInteger(target, pname, &param);
        }
    });
}

extern "C" void APIENTRY glMultiTexParameterivEXT(GLenum texunit,
                                                  GLenum target,
                                                  GLenum pname,
                                                  const GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexParameterElementCount(pname);
    std::vector<GLint> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texParameterInteger(
                        target, pname,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texParameterInteger(target, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexParameterIivEXT(GLenum texunit,
                                                   GLenum target,
                                                   GLenum pname,
                                                   const GLint* params) {
    glMultiTexParameterivEXT(texunit, target, pname, params);
}

extern "C" void APIENTRY glMultiTexParameterIuivEXT(GLenum texunit,
                                                    GLenum target,
                                                    GLenum pname,
                                                    const GLuint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    const std::size_t count = appglExtDsaTexParameterElementCount(pname);
    std::vector<GLuint> captured;
    if (params != nullptr) captured.assign(params, params + count);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texParameterUnsignedInteger(
                        target, pname,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texParameterUnsignedInteger(target, pname, params);
    });
}

extern "C" void APIENTRY glGetMultiTexParameterfvEXT(GLenum texunit,
                                                     GLenum target,
                                                     GLenum pname,
                                                     GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexParameterFloat(target, pname, params);
    });
}

extern "C" void APIENTRY glGetMultiTexParameterivEXT(GLenum texunit,
                                                     GLenum target,
                                                     GLenum pname,
                                                     GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexParameterInteger(target, pname, params);
    });
}

extern "C" void APIENTRY glGetMultiTexParameterIivEXT(GLenum texunit,
                                                      GLenum target,
                                                      GLenum pname,
                                                      GLint* params) {
    glGetMultiTexParameterivEXT(texunit, target, pname, params);
}

extern "C" void APIENTRY glGetMultiTexParameterIuivEXT(GLenum texunit,
                                                       GLenum target,
                                                       GLenum pname,
                                                       GLuint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->getTexParameterUnsignedInteger(target, pname, params);
    });
}

extern "C" void APIENTRY glMultiTexImage1DEXT(GLenum texunit, GLenum target,
                                              GLint level,
                                              GLint internalformat,
                                              GLsizei width, GLint border,
                                              GLenum format, GLenum type,
                                              const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, 1, 1, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texImage(target, level, internalformat,
                        width, 1, 1, border, format, type,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texImage(target, level, internalformat, width, 1, 1,
                            border, format, type, pixels);
    });
}

extern "C" void APIENTRY glMultiTexImage2DEXT(GLenum texunit, GLenum target,
                                              GLint level,
                                              GLint internalformat,
                                              GLsizei width, GLsizei height,
                                              GLint border, GLenum format,
                                              GLenum type,
                                              const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height, 1,
                                             pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texImage(target, level, internalformat,
                        width, height, 1, border, format, type,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texImage(target, level, internalformat, width, height, 1,
                            border, format, type, pixels);
    });
}

extern "C" void APIENTRY glMultiTexImage3DEXT(GLenum texunit, GLenum target,
                                              GLint level,
                                              GLint internalformat,
                                              GLsizei width, GLsizei height,
                                              GLsizei depth, GLint border,
                                              GLenum format, GLenum type,
                                              const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height,
                                             depth, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texImage(target, level, internalformat,
                        width, height, depth, border, format, type,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texImage(target, level, internalformat, width, height,
                            depth, border, format, type, pixels);
    });
}

extern "C" void APIENTRY glMultiTexSubImage1DEXT(GLenum texunit,
                                                 GLenum target, GLint level,
                                                 GLint xoffset,
                                                 GLsizei width,
                                                 GLenum format, GLenum type,
                                                 const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, 1, 1, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texSubImage(target, level, xoffset, 0, 0,
                        width, 1, 1, format, type,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texSubImage(target, level, xoffset, 0, 0, width, 1, 1,
                               format, type, pixels);
    });
}

extern "C" void APIENTRY glMultiTexSubImage2DEXT(GLenum texunit,
                                                 GLenum target, GLint level,
                                                 GLint xoffset,
                                                 GLint yoffset,
                                                 GLsizei width,
                                                 GLsizei height,
                                                 GLenum format, GLenum type,
                                                 const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height, 1,
                                             pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texSubImage(target, level, xoffset,
                        yoffset, 0, width, height, 1, format, type,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texSubImage(target, level, xoffset, yoffset, 0, width,
                               height, 1, format, type, pixels);
    });
}

extern "C" void APIENTRY glMultiTexSubImage3DEXT(GLenum texunit,
                                                 GLenum target, GLint level,
                                                 GLint xoffset,
                                                 GLint yoffset,
                                                 GLint zoffset,
                                                 GLsizei width,
                                                 GLsizei height,
                                                 GLsizei depth,
                                                 GLenum format, GLenum type,
                                                 const void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto captured = appglExtDsaCapturePixels(format, type, width, height,
                                             depth, pixels);
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.texSubImage(target, level, xoffset,
                        yoffset, zoffset, width, height, depth, format, type,
                        captured.empty() ? nullptr : captured.data());
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->texSubImage(target, level, xoffset, yoffset, zoffset,
                               width, height, depth, format, type, pixels);
    });
}

extern "C" void APIENTRY glCopyMultiTexImage1DEXT(GLenum texunit,
                                                  GLenum target, GLint level,
                                                  GLenum internalformat,
                                                  GLint x, GLint y,
                                                  GLsizei width,
                                                  GLint border) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.copyTexImage1D(target, level,
                        internalformat, x, y, width, border);
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->copyTexImage1D(target, level, internalformat, x, y, width,
                                  border);
    });
}

extern "C" void APIENTRY glCopyMultiTexImage2DEXT(GLenum texunit,
                                                  GLenum target, GLint level,
                                                  GLenum internalformat,
                                                  GLint x, GLint y,
                                                  GLsizei width,
                                                  GLsizei height,
                                                  GLint border) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.copyTexImage2D(target, level,
                        internalformat, x, y, width, height, border);
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->copyTexImage2D(target, level, internalformat, x, y, width,
                                  height, border);
    });
}

extern "C" void APIENTRY glCopyMultiTexSubImage1DEXT(GLenum texunit,
                                                     GLenum target,
                                                     GLint level,
                                                     GLint xoffset,
                                                     GLint x, GLint y,
                                                     GLsizei width) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.copyTexSubImage1D(target, level, xoffset,
                                                      x, y, width);
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->copyTexSubImage1D(target, level, xoffset, x, y, width);
    });
}

extern "C" void APIENTRY glCopyMultiTexSubImage2DEXT(GLenum texunit,
                                                     GLenum target,
                                                     GLint level,
                                                     GLint xoffset,
                                                     GLint yoffset,
                                                     GLint x, GLint y,
                                                     GLsizei width,
                                                     GLsizei height) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.copyTexSubImage2D(target, level, xoffset,
                        yoffset, x, y, width, height);
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->copyTexSubImage2D(target, level, xoffset, yoffset, x, y,
                                     width, height);
    });
}

extern "C" void APIENTRY glCopyMultiTexSubImage3DEXT(GLenum texunit,
                                                     GLenum target,
                                                     GLint level,
                                                     GLint xoffset,
                                                     GLint yoffset,
                                                     GLint zoffset,
                                                     GLint x, GLint y,
                                                     GLsizei width,
                                                     GLsizei height) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    if (ctx->recordDisplayListCallback(
            [=](appgl::GLContext& replayCtx) {
                appglWithActiveTexture(replayCtx, texunit, [&]() {
                    (void)replayCtx.copyTexSubImage3D(target, level, xoffset,
                        yoffset, zoffset, x, y, width, height);
                });
            })) {
        return;
    }
    appglWithActiveTexture(*ctx, texunit, [&]() {
        (void)ctx->copyTexSubImage3D(target, level, xoffset, yoffset, zoffset,
                                     x, y, width, height);
    });
}

extern "C" void APIENTRY glGetMultiTexImageEXT(GLenum texunit,
                                               GLenum target,
                                               GLint level,
                                               GLenum format,
                                               GLenum type,
                                               void* pixels) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        const GLuint texture =
            ctx->state().boundTexture(appglExtDsaBindingTarget(target));
        (void)ctx->getTextureImage(texture, level, format, type, 0, pixels,
                                   target);
    });
}

extern "C" void APIENTRY glGetMultiTexLevelParameterfvEXT(GLenum texunit,
                                                          GLenum target,
                                                          GLint level,
                                                          GLenum pname,
                                                          GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        const GLuint texture =
            ctx->state().boundTexture(appglExtDsaBindingTarget(target));
        GLint value = 0;
        if (ctx->getTextureLevelParameteriv(texture, level, pname, &value,
                                            target) &&
            params != nullptr) {
            params[0] = static_cast<GLfloat>(value);
        }
    });
}

extern "C" void APIENTRY glGetMultiTexLevelParameterivEXT(GLenum texunit,
                                                          GLenum target,
                                                          GLint level,
                                                          GLenum pname,
                                                          GLint* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        const GLuint texture =
            ctx->state().boundTexture(appglExtDsaBindingTarget(target));
        (void)ctx->getTextureLevelParameteriv(texture, level, pname, params,
                                              target);
    });
}

// ── EXT_direct_state_access: compressed texture images ──────────────
//
// The extension's compressed commands are CompressedTexImage*,
// CompressedTexSubImage* and GetCompressedTexImage applied to a texture
// other than the one bound to the active texture unit:
//  * the Texture forms act on the texture object named by `texture`, bound
//    to the binding point of `target` for the call. An unused name becomes
//    a texture of that target; a name whose texture has another target is
//    INVALID_OPERATION. A proxy target goes with texture zero only, since a
//    named texture never has a proxy target. The extension reads texture
//    zero with any other target as that target's default texture; here,
//    as in the other Texture commands of this file, it is refused.
//  * the MultiTex forms are ActiveTexture(texunit), the command, and
//    ActiveTexture(saved).
// The binding or the active unit a call changed is put back, also when the
// command fails, and the formats, targets, pixel-store modes and errors are
// those of the core command each form calls. The image commands are
// compiled into display lists with their bytes copied at compile time
// (GL 4.6 compatibility profile, section 21.4); the two queries execute
// immediately, as every Get command does.
namespace {

// The bytes a display list keeps for a compressed image command. Without a
// pixel unpack buffer the list keeps a copy of the imageSize bytes at
// `data`. With one, `data` is an offset into it and the list keeps the
// offset, which the execution reads from the pixel unpack buffer bound
// then (the letter reads the buffer at compile time).
struct ExtDsaCompressedBytes {
    std::vector<std::uint8_t> copy;
    const void* offset = nullptr;
    bool copied = false;
};

ExtDsaCompressedBytes appglExtDsaCaptureCompressed(appgl::GLContext& context,
                                                   GLsizei imageSize,
                                                   const void* data) {
    ExtDsaCompressedBytes bytes;
    if (context.state().boundBuffer(GL_PIXEL_UNPACK_BUFFER) != 0) {
        bytes.offset = data;
        return bytes;
    }
    bytes.copied = true;
    if (data != nullptr && imageSize > 0) {
        const auto* first = static_cast<const std::uint8_t*>(data);
        bytes.copy.assign(first, first + imageSize);
    }
    return bytes;
}

// Runs a recorded compressed command. Copied bytes are client memory to the
// command, whichever pixel unpack buffer is bound when the list runs.
template <typename Fn>
void appglExtDsaReplayCompressed(appgl::GLContext& context,
                                 const ExtDsaCompressedBytes& bytes,
                                 Fn&& fn) {
    if (!bytes.copied) {
        fn(bytes.offset);
        return;
    }
    const GLuint unpackBuffer =
        context.state().boundBuffer(GL_PIXEL_UNPACK_BUFFER);
    if (unpackBuffer != 0) {
        (void)context.bindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    }
    fn(bytes.copy.empty() ? nullptr
                          : static_cast<const void*>(bytes.copy.data()));
    if (unpackBuffer != 0) {
        (void)context.bindBuffer(GL_PIXEL_UNPACK_BUFFER, unpackBuffer);
    }
}

// Records a compressed image command in the display list being compiled.
// True when the list only records it (COMPILE); otherwise the caller runs
// it now (no list is being compiled, or COMPILE_AND_EXECUTE).
template <typename Run>
bool appglExtDsaRecordCompressed(appgl::GLContext& context,
                                 GLsizei imageSize,
                                 const void* data,
                                 Run run) {
    ExtDsaCompressedBytes bytes =
        appglExtDsaCaptureCompressed(context, imageSize, data);
    return context.recordDisplayListCallback(
        [bytes = std::move(bytes), run](appgl::GLContext& replayContext) {
            appglExtDsaReplayCompressed(
                replayContext, bytes, [&](const void* replayData) {
                    run(replayContext, replayData);
                });
        });
}

// Runs `fn` with `texture` bound to the binding point of `target` on the
// active unit, and the previous binding put back after it. A proxy target,
// where the command takes one, binds nothing and needs texture zero.
template <typename Fn>
void appglExtDsaWithCompressedTexture(appgl::GLContext& context,
                                      GLuint texture,
                                      GLenum target,
                                      bool proxyTargetAllowed,
                                      const char* functionName,
                                      Fn&& fn) {
    if (proxyTargetAllowed && appglExtDsaIsProxyTextureTarget(target)) {
        if (texture != 0) {
            context.pushError(GL_INVALID_OPERATION, functionName,
                              "proxy target requires texture name 0");
            return;
        }
        fn();
        return;
    }
    ScopedTextureBindingRestore binding(&context, target, texture,
                                        functionName);
    if (!binding.valid()) {
        return;
    }
    fn();
}

}  // namespace

extern "C" void APIENTRY glCompressedTextureImage1DEXT(GLuint texture,
                                                       GLenum target,
                                                       GLint level,
                                                       GLenum internalformat,
                                                       GLsizei width,
                                                       GLint border,
                                                       GLsizei imageSize,
                                                       const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglExtDsaWithCompressedTexture(
            context, texture, target, true, "glCompressedTextureImage1DEXT",
            [&]() {
                ::glCompressedTexImage1D(target, level, internalformat, width,
                                         border, imageSize, data);
            });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedTextureImage2DEXT(GLuint texture,
                                                       GLenum target,
                                                       GLint level,
                                                       GLenum internalformat,
                                                       GLsizei width,
                                                       GLsizei height,
                                                       GLint border,
                                                       GLsizei imageSize,
                                                       const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglExtDsaWithCompressedTexture(
            context, texture, target, true, "glCompressedTextureImage2DEXT",
            [&]() {
                ::glCompressedTexImage2D(target, level, internalformat, width,
                                         height, border, imageSize, data);
            });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedTextureImage3DEXT(GLuint texture,
                                                       GLenum target,
                                                       GLint level,
                                                       GLenum internalformat,
                                                       GLsizei width,
                                                       GLsizei height,
                                                       GLsizei depth,
                                                       GLint border,
                                                       GLsizei imageSize,
                                                       const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglExtDsaWithCompressedTexture(
            context, texture, target, true, "glCompressedTextureImage3DEXT",
            [&]() {
                ::glCompressedTexImage3D(target, level, internalformat, width,
                                         height, depth, border, imageSize,
                                         data);
            });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedTextureSubImage1DEXT(GLuint texture,
                                                          GLenum target,
                                                          GLint level,
                                                          GLint xoffset,
                                                          GLsizei width,
                                                          GLenum format,
                                                          GLsizei imageSize,
                                                          const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglExtDsaWithCompressedTexture(
            context, texture, target, false,
            "glCompressedTextureSubImage1DEXT", [&]() {
                ::glCompressedTexSubImage1D(target, level, xoffset, width,
                                            format, imageSize, data);
            });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedTextureSubImage2DEXT(GLuint texture,
                                                          GLenum target,
                                                          GLint level,
                                                          GLint xoffset,
                                                          GLint yoffset,
                                                          GLsizei width,
                                                          GLsizei height,
                                                          GLenum format,
                                                          GLsizei imageSize,
                                                          const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglExtDsaWithCompressedTexture(
            context, texture, target, false,
            "glCompressedTextureSubImage2DEXT", [&]() {
                ::glCompressedTexSubImage2D(target, level, xoffset, yoffset,
                                            width, height, format, imageSize,
                                            data);
            });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedTextureSubImage3DEXT(GLuint texture,
                                                          GLenum target,
                                                          GLint level,
                                                          GLint xoffset,
                                                          GLint yoffset,
                                                          GLint zoffset,
                                                          GLsizei width,
                                                          GLsizei height,
                                                          GLsizei depth,
                                                          GLenum format,
                                                          GLsizei imageSize,
                                                          const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglExtDsaWithCompressedTexture(
            context, texture, target, false,
            "glCompressedTextureSubImage3DEXT", [&]() {
                ::glCompressedTexSubImage3D(target, level, xoffset, yoffset,
                                            zoffset, width, height, depth,
                                            format, imageSize, data);
            });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glGetCompressedTextureImageEXT(GLuint texture,
                                                        GLenum target,
                                                        GLint lod,
                                                        void* img) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglExtDsaWithCompressedTexture(
        *ctx, texture, target, false, "glGetCompressedTextureImageEXT",
        [&]() { ::glGetCompressedTexImage(target, lod, img); });
}

extern "C" void APIENTRY glCompressedMultiTexImage1DEXT(GLenum texunit,
                                                        GLenum target,
                                                        GLint level,
                                                        GLenum internalformat,
                                                        GLsizei width,
                                                        GLint border,
                                                        GLsizei imageSize,
                                                        const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglWithActiveTexture(context, texunit, [&]() {
            ::glCompressedTexImage1D(target, level, internalformat, width,
                                     border, imageSize, data);
        });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedMultiTexImage2DEXT(GLenum texunit,
                                                        GLenum target,
                                                        GLint level,
                                                        GLenum internalformat,
                                                        GLsizei width,
                                                        GLsizei height,
                                                        GLint border,
                                                        GLsizei imageSize,
                                                        const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglWithActiveTexture(context, texunit, [&]() {
            ::glCompressedTexImage2D(target, level, internalformat, width,
                                     height, border, imageSize, data);
        });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedMultiTexImage3DEXT(GLenum texunit,
                                                        GLenum target,
                                                        GLint level,
                                                        GLenum internalformat,
                                                        GLsizei width,
                                                        GLsizei height,
                                                        GLsizei depth,
                                                        GLint border,
                                                        GLsizei imageSize,
                                                        const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglWithActiveTexture(context, texunit, [&]() {
            ::glCompressedTexImage3D(target, level, internalformat, width,
                                     height, depth, border, imageSize, data);
        });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedMultiTexSubImage1DEXT(GLenum texunit,
                                                           GLenum target,
                                                           GLint level,
                                                           GLint xoffset,
                                                           GLsizei width,
                                                           GLenum format,
                                                           GLsizei imageSize,
                                                           const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglWithActiveTexture(context, texunit, [&]() {
            ::glCompressedTexSubImage1D(target, level, xoffset, width, format,
                                        imageSize, data);
        });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedMultiTexSubImage2DEXT(GLenum texunit,
                                                           GLenum target,
                                                           GLint level,
                                                           GLint xoffset,
                                                           GLint yoffset,
                                                           GLsizei width,
                                                           GLsizei height,
                                                           GLenum format,
                                                           GLsizei imageSize,
                                                           const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglWithActiveTexture(context, texunit, [&]() {
            ::glCompressedTexSubImage2D(target, level, xoffset, yoffset, width,
                                        height, format, imageSize, data);
        });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glCompressedMultiTexSubImage3DEXT(GLenum texunit,
                                                           GLenum target,
                                                           GLint level,
                                                           GLint xoffset,
                                                           GLint yoffset,
                                                           GLint zoffset,
                                                           GLsizei width,
                                                           GLsizei height,
                                                           GLsizei depth,
                                                           GLenum format,
                                                           GLsizei imageSize,
                                                           const void* bits) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    auto run = [=](appgl::GLContext& context, const void* data) {
        appglWithActiveTexture(context, texunit, [&]() {
            ::glCompressedTexSubImage3D(target, level, xoffset, yoffset,
                                        zoffset, width, height, depth, format,
                                        imageSize, data);
        });
    };
    if (appglExtDsaRecordCompressed(*ctx, imageSize, bits, run)) return;
    run(*ctx, bits);
}

extern "C" void APIENTRY glGetCompressedMultiTexImageEXT(GLenum texunit,
                                                         GLenum target,
                                                         GLint lod,
                                                         void* img) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) return;
    appglWithActiveTexture(*ctx, texunit, [&]() {
        ::glGetCompressedTexImage(target, lod, img);
    });
}

// ── glVertex* ────────────────────────────────────────────────────────

extern "C" void APIENTRY glVertex2d(GLdouble x, GLdouble y) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         0.0f,
                         1.0f);
}

extern "C" void APIENTRY glVertex2dv(const GLdouble* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         0.0f,
                         1.0f);
}

extern "C" void APIENTRY glVertex2f(GLfloat x, GLfloat y) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(x, y, 0.0f, 1.0f);
}

extern "C" void APIENTRY glVertex2fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(v[0], v[1], 0.0f, 1.0f);
}

extern "C" void APIENTRY glVertex2i(GLint x, GLint y) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         0.0f,
                         1.0f);
}

extern "C" void APIENTRY glVertex2iv(const GLint* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         0.0f,
                         1.0f);
}

extern "C" void APIENTRY glVertex2s(GLshort x, GLshort y) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         0.0f,
                         1.0f);
}

extern "C" void APIENTRY glVertex2sv(const GLshort* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         0.0f,
                         1.0f);
}

extern "C" void APIENTRY glVertex3d(GLdouble x, GLdouble y, GLdouble z) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         static_cast<float>(z),
                         1.0f);
}

extern "C" void APIENTRY glVertex3dv(const GLdouble* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         static_cast<float>(v[2]),
                         1.0f);
}

extern "C" void APIENTRY glVertex3f(GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(x, y, z, 1.0f);
}

extern "C" void APIENTRY glVertex3fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(v[0], v[1], v[2], 1.0f);
}

extern "C" void APIENTRY glVertex3i(GLint x, GLint y, GLint z) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         static_cast<float>(z),
                         1.0f);
}

extern "C" void APIENTRY glVertex3iv(const GLint* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         static_cast<float>(v[2]),
                         1.0f);
}

extern "C" void APIENTRY glVertex3s(GLshort x, GLshort y, GLshort z) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         static_cast<float>(z),
                         1.0f);
}

extern "C" void APIENTRY glVertex3sv(const GLshort* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         static_cast<float>(v[2]),
                         1.0f);
}

extern "C" void APIENTRY glVertex4d(GLdouble x, GLdouble y, GLdouble z, GLdouble w) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         static_cast<float>(z),
                         static_cast<float>(w));
}

extern "C" void APIENTRY glVertex4dv(const GLdouble* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         static_cast<float>(v[2]),
                         static_cast<float>(v[3]));
}

extern "C" void APIENTRY glVertex4f(GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(x, y, z, w);
}

extern "C" void APIENTRY glVertex4fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glVertex4i(GLint x, GLint y, GLint z, GLint w) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         static_cast<float>(z),
                         static_cast<float>(w));
}

extern "C" void APIENTRY glVertex4iv(const GLint* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         static_cast<float>(v[2]),
                         static_cast<float>(v[3]));
}

extern "C" void APIENTRY glVertex4s(GLshort x, GLshort y, GLshort z, GLshort w) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(x),
                         static_cast<float>(y),
                         static_cast<float>(z),
                         static_cast<float>(w));
}

extern "C" void APIENTRY glVertex4sv(const GLshort* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateVertex(static_cast<float>(v[0]),
                         static_cast<float>(v[1]),
                         static_cast<float>(v[2]),
                         static_cast<float>(v[3]));
}

// ── glColor* ─────────────────────────────────────────────────────────

extern "C" void APIENTRY glColor3f(GLfloat r, GLfloat g, GLfloat b) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateColor(r, g, b, 1.0f);
}

extern "C" void APIENTRY glColor3fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateColor(v[0], v[1], v[2], 1.0f);
}

// GL 4.6 compatibility section 10.7.4: ArrayElement transfers element i
// of the enabled arrays (GLContext::arrayElementCompat).
extern "C" void APIENTRY glArrayElement(GLint i) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->arrayElementCompat(i);
}

extern "C" void APIENTRY glEdgeFlag(GLboolean flag) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateEdgeFlag(flag != GL_FALSE);
}

extern "C" void APIENTRY glEdgeFlagv(const GLboolean* flag) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || flag == nullptr) {
        return;
    }
    ctx->immediateEdgeFlag(*flag != GL_FALSE);
}

extern "C" void APIENTRY glEdgeFlagPointer(GLsizei stride, const void* pointer) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    (void)ctx->setLegacyEdgeFlagPointer(stride, pointer);
}

extern "C" void APIENTRY glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateColor(r, g, b, a);
}

extern "C" void APIENTRY glColor4fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateColor(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glSecondaryColor3f(GLfloat red, GLfloat green, GLfloat blue) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setSecondaryColorCompat(red, green, blue);
}

extern "C" void APIENTRY glSecondaryColor3fv(const GLfloat* v) {
    if (v == nullptr) {
        return;
    }
    glSecondaryColor3f(v[0], v[1], v[2]);
}

// glColor3ub / glColor4ub — 0..255 byte channels, normalized to 0..1.
// The 1/255 constant is computed at compile time.
extern "C" void APIENTRY glColor3ub(GLubyte r, GLubyte g, GLubyte b) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    constexpr float kInv = 1.0f / 255.0f;
    ctx->immediateColor(r * kInv, g * kInv, b * kInv, 1.0f);
}

extern "C" void APIENTRY glColor3ubv(const GLubyte* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    constexpr float kInv = 1.0f / 255.0f;
    ctx->immediateColor(v[0] * kInv, v[1] * kInv, v[2] * kInv, 1.0f);
}

extern "C" void APIENTRY glColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    constexpr float kInv = 1.0f / 255.0f;
    ctx->immediateColor(r * kInv, g * kInv, b * kInv, a * kInv);
}

extern "C" void APIENTRY glColor4ubv(const GLubyte* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    constexpr float kInv = 1.0f / 255.0f;
    ctx->immediateColor(v[0] * kInv, v[1] * kInv, v[2] * kInv, v[3] * kInv);
}

// The Color commands with the other component types. GL 4.6 compatibility
// section 12.2: R, G, B and A given to the unsigned and signed integer
// versions of Color are converted to floating-point with equations 2.1 and
// 2.2 (section 2.3.5.1): c / (2^b - 1) for an unsigned b-bit value and
// max(c / (2^(b-1) - 1), -1) for a signed one. The double versions take
// their values as given and the three-component versions set A to 1
// (section 10.2). Each one sets the current color through glColor4f's path,
// so capture between Begin and End, display-list compilation and the color
// material follow it as they follow glColor4f.
namespace {

float appglColorUnsignedComponent(double value, double maxValue) {
    return static_cast<float>(value / maxValue);
}

float appglColorSignedComponent(double value, double maxPositive) {
    const double normalized = value / maxPositive;
    return static_cast<float>(normalized < -1.0 ? -1.0 : normalized);
}

void appglSetCurrentColor(float r, float g, float b, float a) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateColor(r, g, b, a);
}

constexpr double kColorByteMax = 127.0;
constexpr double kColorShortMax = 32767.0;
constexpr double kColorIntMax = 2147483647.0;
constexpr double kColorUShortMax = 65535.0;
constexpr double kColorUIntMax = 4294967295.0;

}  // namespace

extern "C" void APIENTRY glColor3b(GLbyte red, GLbyte green, GLbyte blue) {
    appglSetCurrentColor(appglColorSignedComponent(red, kColorByteMax),
                         appglColorSignedComponent(green, kColorByteMax),
                         appglColorSignedComponent(blue, kColorByteMax),
                         1.0f);
}

extern "C" void APIENTRY glColor3bv(const GLbyte* v) {
    if (v == nullptr) {
        return;
    }
    glColor3b(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glColor3d(GLdouble red, GLdouble green, GLdouble blue) {
    appglSetCurrentColor(static_cast<float>(red),
                         static_cast<float>(green),
                         static_cast<float>(blue),
                         1.0f);
}

extern "C" void APIENTRY glColor3dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glColor3d(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glColor3i(GLint red, GLint green, GLint blue) {
    appglSetCurrentColor(appglColorSignedComponent(red, kColorIntMax),
                         appglColorSignedComponent(green, kColorIntMax),
                         appglColorSignedComponent(blue, kColorIntMax),
                         1.0f);
}

extern "C" void APIENTRY glColor3iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glColor3i(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glColor3s(GLshort red, GLshort green, GLshort blue) {
    appglSetCurrentColor(appglColorSignedComponent(red, kColorShortMax),
                         appglColorSignedComponent(green, kColorShortMax),
                         appglColorSignedComponent(blue, kColorShortMax),
                         1.0f);
}

extern "C" void APIENTRY glColor3sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glColor3s(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glColor3ui(GLuint red, GLuint green, GLuint blue) {
    appglSetCurrentColor(appglColorUnsignedComponent(red, kColorUIntMax),
                         appglColorUnsignedComponent(green, kColorUIntMax),
                         appglColorUnsignedComponent(blue, kColorUIntMax),
                         1.0f);
}

extern "C" void APIENTRY glColor3uiv(const GLuint* v) {
    if (v == nullptr) {
        return;
    }
    glColor3ui(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glColor3us(GLushort red, GLushort green, GLushort blue) {
    appglSetCurrentColor(appglColorUnsignedComponent(red, kColorUShortMax),
                         appglColorUnsignedComponent(green, kColorUShortMax),
                         appglColorUnsignedComponent(blue, kColorUShortMax),
                         1.0f);
}

extern "C" void APIENTRY glColor3usv(const GLushort* v) {
    if (v == nullptr) {
        return;
    }
    glColor3us(v[0], v[1], v[2]);
}

extern "C" void APIENTRY glColor4b(GLbyte red, GLbyte green, GLbyte blue, GLbyte alpha) {
    appglSetCurrentColor(appglColorSignedComponent(red, kColorByteMax),
                         appglColorSignedComponent(green, kColorByteMax),
                         appglColorSignedComponent(blue, kColorByteMax),
                         appglColorSignedComponent(alpha, kColorByteMax));
}

extern "C" void APIENTRY glColor4bv(const GLbyte* v) {
    if (v == nullptr) {
        return;
    }
    glColor4b(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glColor4d(GLdouble red, GLdouble green, GLdouble blue, GLdouble alpha) {
    appglSetCurrentColor(static_cast<float>(red),
                         static_cast<float>(green),
                         static_cast<float>(blue),
                         static_cast<float>(alpha));
}

extern "C" void APIENTRY glColor4dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    glColor4d(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glColor4i(GLint red, GLint green, GLint blue, GLint alpha) {
    appglSetCurrentColor(appglColorSignedComponent(red, kColorIntMax),
                         appglColorSignedComponent(green, kColorIntMax),
                         appglColorSignedComponent(blue, kColorIntMax),
                         appglColorSignedComponent(alpha, kColorIntMax));
}

extern "C" void APIENTRY glColor4iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    glColor4i(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glColor4s(GLshort red, GLshort green, GLshort blue, GLshort alpha) {
    appglSetCurrentColor(appglColorSignedComponent(red, kColorShortMax),
                         appglColorSignedComponent(green, kColorShortMax),
                         appglColorSignedComponent(blue, kColorShortMax),
                         appglColorSignedComponent(alpha, kColorShortMax));
}

extern "C" void APIENTRY glColor4sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    glColor4s(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glColor4ui(GLuint red, GLuint green, GLuint blue, GLuint alpha) {
    appglSetCurrentColor(appglColorUnsignedComponent(red, kColorUIntMax),
                         appglColorUnsignedComponent(green, kColorUIntMax),
                         appglColorUnsignedComponent(blue, kColorUIntMax),
                         appglColorUnsignedComponent(alpha, kColorUIntMax));
}

extern "C" void APIENTRY glColor4uiv(const GLuint* v) {
    if (v == nullptr) {
        return;
    }
    glColor4ui(v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glColor4us(GLushort red, GLushort green, GLushort blue, GLushort alpha) {
    appglSetCurrentColor(appglColorUnsignedComponent(red, kColorUShortMax),
                         appglColorUnsignedComponent(green, kColorUShortMax),
                         appglColorUnsignedComponent(blue, kColorUShortMax),
                         appglColorUnsignedComponent(alpha, kColorUShortMax));
}

extern "C" void APIENTRY glColor4usv(const GLushort* v) {
    if (v == nullptr) {
        return;
    }
    glColor4us(v[0], v[1], v[2], v[3]);
}

// ── glTexCoord* (single-unit convenience — routes to unit 0) ─────────

extern "C" void APIENTRY glTexCoord1f(GLfloat s) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, s, 0.0f, 0.0f, 1.0f);
}

extern "C" void APIENTRY glTexCoord1fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, v[0], 0.0f, 0.0f, 1.0f);
}

extern "C" void APIENTRY glTexCoord2f(GLfloat s, GLfloat t) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, s, t, 0.0f, 1.0f);
}

extern "C" void APIENTRY glTexCoord2fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, v[0], v[1], 0.0f, 1.0f);
}

extern "C" void APIENTRY glTexCoord3f(GLfloat s, GLfloat t, GLfloat r) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, s, t, r, 1.0f);
}

extern "C" void APIENTRY glTexCoord3fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, v[0], v[1], v[2], 1.0f);
}

extern "C" void APIENTRY glTexCoord4f(GLfloat s, GLfloat t, GLfloat r, GLfloat q) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, s, t, r, q);
}

extern "C" void APIENTRY glTexCoord4fv(const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(0u, v[0], v[1], v[2], v[3]);
}

// ── glMultiTexCoord* (explicit-unit form) ────────────────────────────

namespace {

// GL_TEXTURE0..GL_TEXTURE31 → 0..31. Values outside that range are
// silently dropped — the capture state only tracks unit 0 anyway, so
// anything else is already a no-op; we still validate the enum to
// keep diagnostic logs clean.
unsigned int multiTextureUnitIndex(GLenum target) {
    if (target < GL_TEXTURE0 || target > GL_TEXTURE0 + 31u) {
        return 32u;  // sentinel → GLContext::immediateTexCoord ignores non-zero
    }
    return static_cast<unsigned int>(target - GL_TEXTURE0);
}

}  // namespace

extern "C" void APIENTRY glMultiTexCoord1f(GLenum target, GLfloat s) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), s, 0.0f, 0.0f, 1.0f);
}

extern "C" void APIENTRY glMultiTexCoord1fv(GLenum target, const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), v[0], 0.0f, 0.0f, 1.0f);
}

extern "C" void APIENTRY glMultiTexCoord2f(GLenum target, GLfloat s, GLfloat t) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), s, t, 0.0f, 1.0f);
}

extern "C" void APIENTRY glMultiTexCoord2fv(GLenum target, const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), v[0], v[1], 0.0f, 1.0f);
}

extern "C" void APIENTRY glMultiTexCoord3f(GLenum target, GLfloat s, GLfloat t, GLfloat r) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), s, t, r, 1.0f);
}

extern "C" void APIENTRY glMultiTexCoord3fv(GLenum target, const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], 1.0f);
}

extern "C" void APIENTRY glMultiTexCoord4f(GLenum target, GLfloat s, GLfloat t, GLfloat r, GLfloat q) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), s, t, r, q);
}

extern "C" void APIENTRY glMultiTexCoord4fv(GLenum target, const GLfloat* v) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr || v == nullptr) {
        return;
    }
    ctx->immediateTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], v[3]);
}

// The TexCoord and MultiTexCoord commands with short, int and double
// components (GL 4.6 compatibility section 10.2.2) set the current texture
// coordinates as the float forms above do: the *1* forms set t and r to 0
// and q to 1, the *2* forms r to 0 and q to 1, the *3* forms q to 1.
// Texture coordinates are not normalized: integer values are converted to
// floating point directly (table 10.4 gives TexCoordPointer's integer
// handling as "cast", and section 10.7.4 transfers an array element with
// the MultiTexCoord command of the array's type); double values are taken
// as given. Each one sets the coordinates through the float path, so
// capture between Begin and End and display-list compilation follow it as
// they follow glMultiTexCoord4f.
namespace {

void appglSetCurrentTexCoord(unsigned int unit, double s, double t, double r,
                             double q) {
    auto* ctx = vertexCommandContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->immediateTexCoord(unit, static_cast<float>(s), static_cast<float>(t),
                           static_cast<float>(r), static_cast<float>(q));
}

}  // namespace

extern "C" void APIENTRY glTexCoord1d(GLdouble s) {
    appglSetCurrentTexCoord(0u, s, 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord1dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord1i(GLint s) {
    appglSetCurrentTexCoord(0u, s, 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord1iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord1s(GLshort s) {
    appglSetCurrentTexCoord(0u, s, 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord1sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord2d(GLdouble s, GLdouble t) {
    appglSetCurrentTexCoord(0u, s, t, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord2dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord2i(GLint s, GLint t) {
    appglSetCurrentTexCoord(0u, s, t, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord2iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord2s(GLshort s, GLshort t) {
    appglSetCurrentTexCoord(0u, s, t, 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord2sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], 0.0, 1.0);
}

extern "C" void APIENTRY glTexCoord3d(GLdouble s, GLdouble t, GLdouble r) {
    appglSetCurrentTexCoord(0u, s, t, r, 1.0);
}

extern "C" void APIENTRY glTexCoord3dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], v[2], 1.0);
}

extern "C" void APIENTRY glTexCoord3i(GLint s, GLint t, GLint r) {
    appglSetCurrentTexCoord(0u, s, t, r, 1.0);
}

extern "C" void APIENTRY glTexCoord3iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], v[2], 1.0);
}

extern "C" void APIENTRY glTexCoord3s(GLshort s, GLshort t, GLshort r) {
    appglSetCurrentTexCoord(0u, s, t, r, 1.0);
}

extern "C" void APIENTRY glTexCoord3sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], v[2], 1.0);
}

extern "C" void APIENTRY glTexCoord4d(GLdouble s, GLdouble t, GLdouble r, GLdouble q) {
    appglSetCurrentTexCoord(0u, s, t, r, q);
}

extern "C" void APIENTRY glTexCoord4dv(const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glTexCoord4i(GLint s, GLint t, GLint r, GLint q) {
    appglSetCurrentTexCoord(0u, s, t, r, q);
}

extern "C" void APIENTRY glTexCoord4iv(const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glTexCoord4s(GLshort s, GLshort t, GLshort r, GLshort q) {
    appglSetCurrentTexCoord(0u, s, t, r, q);
}

extern "C" void APIENTRY glTexCoord4sv(const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(0u, v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glMultiTexCoord1d(GLenum target, GLdouble s) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord1dv(GLenum target, const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord1i(GLenum target, GLint s) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord1iv(GLenum target, const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord1s(GLenum target, GLshort s) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord1sv(GLenum target, const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], 0.0, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord2d(GLenum target, GLdouble s, GLdouble t) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord2dv(GLenum target, const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord2i(GLenum target, GLint s, GLint t) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord2iv(GLenum target, const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord2s(GLenum target, GLshort s, GLshort t) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord2sv(GLenum target, const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], 0.0, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord3d(GLenum target, GLdouble s, GLdouble t, GLdouble r) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, r, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord3dv(GLenum target, const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], 1.0);
}

extern "C" void APIENTRY glMultiTexCoord3i(GLenum target, GLint s, GLint t, GLint r) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, r, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord3iv(GLenum target, const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], 1.0);
}

extern "C" void APIENTRY glMultiTexCoord3s(GLenum target, GLshort s, GLshort t, GLshort r) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, r, 1.0);
}

extern "C" void APIENTRY glMultiTexCoord3sv(GLenum target, const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], 1.0);
}

extern "C" void APIENTRY glMultiTexCoord4d(GLenum target, GLdouble s, GLdouble t, GLdouble r, GLdouble q) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, r, q);
}

extern "C" void APIENTRY glMultiTexCoord4dv(GLenum target, const GLdouble* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glMultiTexCoord4i(GLenum target, GLint s, GLint t, GLint r, GLint q) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, r, q);
}

extern "C" void APIENTRY glMultiTexCoord4iv(GLenum target, const GLint* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], v[3]);
}

extern "C" void APIENTRY glMultiTexCoord4s(GLenum target, GLshort s, GLshort t, GLshort r, GLshort q) {
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), s, t, r, q);
}

extern "C" void APIENTRY glMultiTexCoord4sv(GLenum target, const GLshort* v) {
    if (v == nullptr) {
        return;
    }
    appglSetCurrentTexCoord(multiTextureUnitIndex(target), v[0], v[1], v[2], v[3]);
}

// ── Packed 2_10_10_10_REV immediates ─────────────────────────────────
//
// ARB_vertex_type_2_10_10_10_rev, compatibility profile: VertexP*,
// TexCoordP*, MultiTexCoordP*, NormalP3ui, ColorP* and SecondaryColorP3ui
// unpack one GL_INT_2_10_10_10_REV or GL_UNSIGNED_INT_2_10_10_10_REV word
// (x in bits 0-9, y in 10-19, z in 20-29, w in 30-31) and then behave as the
// float command of the same arity above, so capture inside glBegin/glEnd,
// display-list compilation and the current values follow that command.
// Vertex and texture coordinates take the components as integers; normals
// and colours as normalized fixed-point. The *uiv forms read the word
// through the pointer. Any other type is INVALID_ENUM and changes nothing.

namespace {

bool appglUnpackPackedImmediate(const char* functionName,
                                GLenum type,
                                const GLuint* packed,
                                bool normalized,
                                GLfloat out[4]) {
    if (type != GL_INT_2_10_10_10_REV &&
        type != GL_UNSIGNED_INT_2_10_10_10_REV) {
        if (auto* ctx = vertexCommandContext()) {
            ctx->pushError(GL_INVALID_ENUM, functionName,
                           "type must be GL_INT_2_10_10_10_REV or GL_UNSIGNED_INT_2_10_10_10_REV");
        }
        return false;
    }
    if (packed == nullptr) {
        return false;
    }
    appgl::GLContext::unpackPacked2101010(type, *packed, normalized, out);
    return true;
}

}  // namespace

extern "C" void APIENTRY glVertexP2ui(GLenum type, GLuint value) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glVertexP2ui", type, &value, false, v)) {
        glVertex2f(v[0], v[1]);
    }
}

extern "C" void APIENTRY glVertexP2uiv(GLenum type, const GLuint* value) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glVertexP2uiv", type, value, false, v)) {
        glVertex2f(v[0], v[1]);
    }
}

extern "C" void APIENTRY glVertexP3ui(GLenum type, GLuint value) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glVertexP3ui", type, &value, false, v)) {
        glVertex3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glVertexP3uiv(GLenum type, const GLuint* value) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glVertexP3uiv", type, value, false, v)) {
        glVertex3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glVertexP4ui(GLenum type, GLuint value) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glVertexP4ui", type, &value, false, v)) {
        glVertex4f(v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glVertexP4uiv(GLenum type, const GLuint* value) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glVertexP4uiv", type, value, false, v)) {
        glVertex4f(v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glTexCoordP1ui(GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP1ui", type, &coords, false, v)) {
        glTexCoord1f(v[0]);
    }
}

extern "C" void APIENTRY glTexCoordP1uiv(GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP1uiv", type, coords, false, v)) {
        glTexCoord1f(v[0]);
    }
}

extern "C" void APIENTRY glTexCoordP2ui(GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP2ui", type, &coords, false, v)) {
        glTexCoord2f(v[0], v[1]);
    }
}

extern "C" void APIENTRY glTexCoordP2uiv(GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP2uiv", type, coords, false, v)) {
        glTexCoord2f(v[0], v[1]);
    }
}

extern "C" void APIENTRY glTexCoordP3ui(GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP3ui", type, &coords, false, v)) {
        glTexCoord3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glTexCoordP3uiv(GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP3uiv", type, coords, false, v)) {
        glTexCoord3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glTexCoordP4ui(GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP4ui", type, &coords, false, v)) {
        glTexCoord4f(v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glTexCoordP4uiv(GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glTexCoordP4uiv", type, coords, false, v)) {
        glTexCoord4f(v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP1ui(GLenum texture, GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP1ui", type, &coords, false, v)) {
        glMultiTexCoord1f(texture, v[0]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP1uiv(GLenum texture, GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP1uiv", type, coords, false, v)) {
        glMultiTexCoord1f(texture, v[0]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP2ui(GLenum texture, GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP2ui", type, &coords, false, v)) {
        glMultiTexCoord2f(texture, v[0], v[1]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP2uiv(GLenum texture, GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP2uiv", type, coords, false, v)) {
        glMultiTexCoord2f(texture, v[0], v[1]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP3ui(GLenum texture, GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP3ui", type, &coords, false, v)) {
        glMultiTexCoord3f(texture, v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP3uiv(GLenum texture, GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP3uiv", type, coords, false, v)) {
        glMultiTexCoord3f(texture, v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP4ui(GLenum texture, GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP4ui", type, &coords, false, v)) {
        glMultiTexCoord4f(texture, v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glMultiTexCoordP4uiv(GLenum texture, GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glMultiTexCoordP4uiv", type, coords, false, v)) {
        glMultiTexCoord4f(texture, v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glNormalP3ui(GLenum type, GLuint coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glNormalP3ui", type, &coords, true, v)) {
        glNormal3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glNormalP3uiv(GLenum type, const GLuint* coords) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glNormalP3uiv", type, coords, true, v)) {
        glNormal3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glColorP3ui(GLenum type, GLuint color) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glColorP3ui", type, &color, true, v)) {
        glColor3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glColorP3uiv(GLenum type, const GLuint* color) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glColorP3uiv", type, color, true, v)) {
        glColor3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glColorP4ui(GLenum type, GLuint color) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glColorP4ui", type, &color, true, v)) {
        glColor4f(v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glColorP4uiv(GLenum type, const GLuint* color) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glColorP4uiv", type, color, true, v)) {
        glColor4f(v[0], v[1], v[2], v[3]);
    }
}

extern "C" void APIENTRY glSecondaryColorP3ui(GLenum type, GLuint color) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glSecondaryColorP3ui", type, &color, true, v)) {
        glSecondaryColor3f(v[0], v[1], v[2]);
    }
}

extern "C" void APIENTRY glSecondaryColorP3uiv(GLenum type, const GLuint* color) {
    GLfloat v[4];
    if (appglUnpackPackedImmediate("glSecondaryColorP3uiv", type, color, true, v)) {
        glSecondaryColor3f(v[0], v[1], v[2]);
    }
}

// --- GL_NV_half_float ---------------------------------------------
//
// The half-precision immediate commands (NV_half_float section 2.7): each
// converts its arguments with the extension's half encoding (section 2.3:
// sign, five exponent bits, ten mantissa bits; zero and the subnormals for
// exponent 0, infinity and NaN for exponent 31) and calls the
// single-precision command, which sets the current value, or the vertex
// inside glBegin / glEnd, or is compiled into the display list under
// construction. The vertex attribute forms set the generic attributes; the
// vertex weight pair is not exported.

extern "C" void APIENTRY glFogCoordf(GLfloat coord);

static float appglHalfToFloat(GLhalfNV value) {
    const unsigned exponent = (value >> 10) & 0x1Fu;
    const unsigned mantissa = value & 0x3FFu;
    float magnitude;
    if (exponent == 0) {
        magnitude = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 31) {
        magnitude = mantissa == 0 ? INFINITY : NAN;
    } else {
        magnitude = std::ldexp(static_cast<float>(mantissa | 0x400u),
                               static_cast<int>(exponent) - 25);
    }
    return (value & 0x8000u) != 0 ? -magnitude : magnitude;
}

extern "C" void APIENTRY glVertex2hNV(GLhalfNV x, GLhalfNV y) {
    glVertex2f(appglHalfToFloat(x), appglHalfToFloat(y));
}

extern "C" void APIENTRY glVertex2hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertex2f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]));
}

extern "C" void APIENTRY glVertex3hNV(GLhalfNV x, GLhalfNV y, GLhalfNV z) {
    glVertex3f(appglHalfToFloat(x), appglHalfToFloat(y), appglHalfToFloat(z));
}

extern "C" void APIENTRY glVertex3hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertex3f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glVertex4hNV(GLhalfNV x, GLhalfNV y, GLhalfNV z, GLhalfNV w) {
    glVertex4f(appglHalfToFloat(x), appglHalfToFloat(y), appglHalfToFloat(z), appglHalfToFloat(w));
}

extern "C" void APIENTRY glVertex4hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertex4f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]), appglHalfToFloat(v[3]));
}

extern "C" void APIENTRY glNormal3hNV(GLhalfNV nx, GLhalfNV ny, GLhalfNV nz) {
    glNormal3f(appglHalfToFloat(nx), appglHalfToFloat(ny), appglHalfToFloat(nz));
}

extern "C" void APIENTRY glNormal3hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glNormal3f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glColor3hNV(GLhalfNV red, GLhalfNV green, GLhalfNV blue) {
    glColor3f(appglHalfToFloat(red), appglHalfToFloat(green), appglHalfToFloat(blue));
}

extern "C" void APIENTRY glColor3hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glColor3f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glColor4hNV(GLhalfNV red, GLhalfNV green, GLhalfNV blue, GLhalfNV alpha) {
    glColor4f(appglHalfToFloat(red), appglHalfToFloat(green), appglHalfToFloat(blue), appglHalfToFloat(alpha));
}

extern "C" void APIENTRY glColor4hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glColor4f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]), appglHalfToFloat(v[3]));
}

extern "C" void APIENTRY glTexCoord1hNV(GLhalfNV s) {
    glTexCoord1f(appglHalfToFloat(s));
}

extern "C" void APIENTRY glTexCoord1hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glTexCoord1f(appglHalfToFloat(v[0]));
}

extern "C" void APIENTRY glTexCoord2hNV(GLhalfNV s, GLhalfNV t) {
    glTexCoord2f(appglHalfToFloat(s), appglHalfToFloat(t));
}

extern "C" void APIENTRY glTexCoord2hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glTexCoord2f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]));
}

extern "C" void APIENTRY glTexCoord3hNV(GLhalfNV s, GLhalfNV t, GLhalfNV r) {
    glTexCoord3f(appglHalfToFloat(s), appglHalfToFloat(t), appglHalfToFloat(r));
}

extern "C" void APIENTRY glTexCoord3hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glTexCoord3f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glTexCoord4hNV(GLhalfNV s, GLhalfNV t, GLhalfNV r, GLhalfNV q) {
    glTexCoord4f(appglHalfToFloat(s), appglHalfToFloat(t), appglHalfToFloat(r), appglHalfToFloat(q));
}

extern "C" void APIENTRY glTexCoord4hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glTexCoord4f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]), appglHalfToFloat(v[3]));
}

extern "C" void APIENTRY glMultiTexCoord1hNV(GLenum target, GLhalfNV s) {
    glMultiTexCoord1f(target, appglHalfToFloat(s));
}

extern "C" void APIENTRY glMultiTexCoord1hvNV(GLenum target, const GLhalfNV *v) {
    if (v == nullptr) return;
    glMultiTexCoord1f(target, appglHalfToFloat(v[0]));
}

extern "C" void APIENTRY glMultiTexCoord2hNV(GLenum target, GLhalfNV s, GLhalfNV t) {
    glMultiTexCoord2f(target, appglHalfToFloat(s), appglHalfToFloat(t));
}

extern "C" void APIENTRY glMultiTexCoord2hvNV(GLenum target, const GLhalfNV *v) {
    if (v == nullptr) return;
    glMultiTexCoord2f(target, appglHalfToFloat(v[0]), appglHalfToFloat(v[1]));
}

extern "C" void APIENTRY glMultiTexCoord3hNV(GLenum target, GLhalfNV s, GLhalfNV t, GLhalfNV r) {
    glMultiTexCoord3f(target, appglHalfToFloat(s), appglHalfToFloat(t), appglHalfToFloat(r));
}

extern "C" void APIENTRY glMultiTexCoord3hvNV(GLenum target, const GLhalfNV *v) {
    if (v == nullptr) return;
    glMultiTexCoord3f(target, appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glMultiTexCoord4hNV(GLenum target, GLhalfNV s, GLhalfNV t, GLhalfNV r, GLhalfNV q) {
    glMultiTexCoord4f(target, appglHalfToFloat(s), appglHalfToFloat(t), appglHalfToFloat(r), appglHalfToFloat(q));
}

extern "C" void APIENTRY glMultiTexCoord4hvNV(GLenum target, const GLhalfNV *v) {
    if (v == nullptr) return;
    glMultiTexCoord4f(target, appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]), appglHalfToFloat(v[3]));
}

extern "C" void APIENTRY glFogCoordhNV(GLhalfNV fog) {
    glFogCoordf(appglHalfToFloat(fog));
}

extern "C" void APIENTRY glFogCoordhvNV(const GLhalfNV *fog) {
    if (fog == nullptr) return;
    glFogCoordf(appglHalfToFloat(fog[0]));
}

extern "C" void APIENTRY glSecondaryColor3hNV(GLhalfNV red, GLhalfNV green, GLhalfNV blue) {
    glSecondaryColor3f(appglHalfToFloat(red), appglHalfToFloat(green), appglHalfToFloat(blue));
}

extern "C" void APIENTRY glSecondaryColor3hvNV(const GLhalfNV *v) {
    if (v == nullptr) return;
    glSecondaryColor3f(appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glVertexAttrib1hNV(GLuint index, GLhalfNV x) {
    glVertexAttrib1f(index, appglHalfToFloat(x));
}

extern "C" void APIENTRY glVertexAttrib1hvNV(GLuint index, const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertexAttrib1f(index, appglHalfToFloat(v[0]));
}

extern "C" void APIENTRY glVertexAttrib2hNV(GLuint index, GLhalfNV x, GLhalfNV y) {
    glVertexAttrib2f(index, appglHalfToFloat(x), appglHalfToFloat(y));
}

extern "C" void APIENTRY glVertexAttrib2hvNV(GLuint index, const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertexAttrib2f(index, appglHalfToFloat(v[0]), appglHalfToFloat(v[1]));
}

extern "C" void APIENTRY glVertexAttrib3hNV(GLuint index, GLhalfNV x, GLhalfNV y, GLhalfNV z) {
    glVertexAttrib3f(index, appglHalfToFloat(x), appglHalfToFloat(y), appglHalfToFloat(z));
}

extern "C" void APIENTRY glVertexAttrib3hvNV(GLuint index, const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertexAttrib3f(index, appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]));
}

extern "C" void APIENTRY glVertexAttrib4hNV(GLuint index, GLhalfNV x, GLhalfNV y, GLhalfNV z, GLhalfNV w) {
    glVertexAttrib4f(index, appglHalfToFloat(x), appglHalfToFloat(y), appglHalfToFloat(z), appglHalfToFloat(w));
}

extern "C" void APIENTRY glVertexAttrib4hvNV(GLuint index, const GLhalfNV *v) {
    if (v == nullptr) return;
    glVertexAttrib4f(index, appglHalfToFloat(v[0]), appglHalfToFloat(v[1]), appglHalfToFloat(v[2]), appglHalfToFloat(v[3]));
}

extern "C" void APIENTRY glVertexAttribs1hvNV(GLuint index, GLsizei n, const GLhalfNV *v) {
    if (v == nullptr || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) {
        const GLhalfNV* e = v + static_cast<std::size_t>(i) * 1u;
        glVertexAttrib1f(index + static_cast<GLuint>(i), appglHalfToFloat(e[0]));
    }
}

extern "C" void APIENTRY glVertexAttribs2hvNV(GLuint index, GLsizei n, const GLhalfNV *v) {
    if (v == nullptr || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) {
        const GLhalfNV* e = v + static_cast<std::size_t>(i) * 2u;
        glVertexAttrib2f(index + static_cast<GLuint>(i), appglHalfToFloat(e[0]), appglHalfToFloat(e[1]));
    }
}

extern "C" void APIENTRY glVertexAttribs3hvNV(GLuint index, GLsizei n, const GLhalfNV *v) {
    if (v == nullptr || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) {
        const GLhalfNV* e = v + static_cast<std::size_t>(i) * 3u;
        glVertexAttrib3f(index + static_cast<GLuint>(i), appglHalfToFloat(e[0]), appglHalfToFloat(e[1]), appglHalfToFloat(e[2]));
    }
}

extern "C" void APIENTRY glVertexAttribs4hvNV(GLuint index, GLsizei n, const GLhalfNV *v) {
    if (v == nullptr || n <= 0) return;
    for (GLsizei i = 0; i < n; ++i) {
        const GLhalfNV* e = v + static_cast<std::size_t>(i) * 4u;
        glVertexAttrib4f(index + static_cast<GLuint>(i), appglHalfToFloat(e[0]), appglHalfToFloat(e[1]), appglHalfToFloat(e[2]), appglHalfToFloat(e[3]));
    }
}

// ── glLightModel* ────────────────────────────────────────────────────

extern "C" void APIENTRY glLightModelfv(GLenum pname, const GLfloat* params) {
    auto* ctx = immediateContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->setLightModelFloatCompat(pname, params);
}

extern "C" void APIENTRY glLightModelf(GLenum pname, GLfloat param) {
    if (appglLightModelParameterValueCount(pname) > 1) {
        appglRefuseNonScalarLightingParameter(immediateContext(), "glLightModelf", false);
        return;
    }
    const GLfloat values[4] = {param, param, param, param};
    glLightModelfv(pname, values);
}

extern "C" void APIENTRY glLightModeliv(GLenum pname, const GLint* params) {
    if (params == nullptr) {
        return;
    }
    // Only the values the parameter has are read: four for the ambient
    // colour, one otherwise.
    GLfloat values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const std::size_t count = appglLightModelParameterValueCount(pname);
    for (std::size_t i = 0; i < count; ++i) {
        values[i] = static_cast<GLfloat>(params[i]);
    }
    glLightModelfv(pname, values);
}

extern "C" void APIENTRY glLightModeli(GLenum pname, GLint param) {
    if (appglLightModelParameterValueCount(pname) > 1) {
        appglRefuseNonScalarLightingParameter(immediateContext(), "glLightModeli", false);
        return;
    }
    // Four copies of the one value, as glLightModelf gives them: the vector
    // command never reads past it.
    const GLfloat value = static_cast<GLfloat>(param);
    const GLfloat values[4] = {value, value, value, value};
    glLightModelfv(pname, values);
}
