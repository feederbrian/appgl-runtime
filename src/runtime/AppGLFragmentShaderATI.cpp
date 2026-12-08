// GL_ATI_fragment_shader: the extension's fourteen commands (its New
// Procedures and Functions), in a context of the compatibility profile.
//
// GenFragmentShadersATI, BindFragmentShaderATI and DeleteFragmentShaderATI
// manage the shader objects; BeginFragmentShaderATI and EndFragmentShaderATI
// enclose a shader's definition of PassTexCoordATI, SampleMapATI,
// ColorFragmentOp[1..3]ATI and AlphaFragmentOp[1..3]ATI instructions; and
// SetFragmentShaderConstantATI sets a constant of the context, or inside a
// definition of the shader. BindFragmentShaderATI and
// SetFragmentShaderConstantATI are placed in a display list under
// construction; the others are executed at once (the extension's additions to
// section 5.4 of OpenGL 1.2.1). None of them is allowed between Begin and End
// (the entry points refuse them there).
//
// While extensions::atiFragmentShaderAvailable() is false (its flag is off,
// or the context is of the core profile) appglGetProcAddress resolves none of
// the commands, and each returns at once if called through its exported
// symbol (GenFragmentShadersATI returning 0).

#include "AppGLRuntime.h"

#include <array>

#include "../context/GLContext.h"
#include "../extensions/ExtensionAdvertising.h"

namespace appgl::impl {
namespace {

GLContext* fragmentShaderContext() {
    if (!extensions::atiFragmentShaderAvailable()) {
        return nullptr;
    }
    return Runtime::shared().currentContext();
}

void fragmentOperation(bool alpha, int count, GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod,
                       const std::array<GLuint, 9>& arguments) {
    GLContext* context = fragmentShaderContext();
    if (context == nullptr) {
        return;
    }
    context->fragmentOperationAti(alpha, count, op, dst, dstMask, dstMod, arguments.data());
}

}  // namespace

GLuint APIENTRY glGenFragmentShadersATI(GLuint range) {
    GLContext* context = fragmentShaderContext();
    return context != nullptr ? context->genFragmentShadersAti(range) : 0;
}

void APIENTRY glBindFragmentShaderATI(GLuint id) {
    GLContext* context = fragmentShaderContext();
    if (context == nullptr) {
        return;
    }
    if (context->recordDisplayListCallback(
            [id](GLContext& replayContext) { replayContext.bindFragmentShaderAti(id); })) {
        return;
    }
    context->bindFragmentShaderAti(id);
}

void APIENTRY glDeleteFragmentShaderATI(GLuint id) {
    if (GLContext* context = fragmentShaderContext()) {
        context->deleteFragmentShaderAti(id);
    }
}

void APIENTRY glBeginFragmentShaderATI() {
    if (GLContext* context = fragmentShaderContext()) {
        context->beginFragmentShaderAti();
    }
}

void APIENTRY glEndFragmentShaderATI() {
    if (GLContext* context = fragmentShaderContext()) {
        context->endFragmentShaderAti();
    }
}

void APIENTRY glPassTexCoordATI(GLuint dst, GLuint coord, GLenum swizzle) {
    if (GLContext* context = fragmentShaderContext()) {
        context->passTexCoordAti(dst, coord, swizzle);
    }
}

void APIENTRY glSampleMapATI(GLuint dst, GLuint interp, GLenum swizzle) {
    if (GLContext* context = fragmentShaderContext()) {
        context->sampleMapAti(dst, interp, swizzle);
    }
}

void APIENTRY glColorFragmentOp1ATI(GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod, GLuint arg1, GLuint arg1Rep,
                                    GLuint arg1Mod) {
    fragmentOperation(false, 1, op, dst, dstMask, dstMod, {arg1, arg1Rep, arg1Mod});
}

void APIENTRY glColorFragmentOp2ATI(GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod, GLuint arg1, GLuint arg1Rep,
                                    GLuint arg1Mod, GLuint arg2, GLuint arg2Rep, GLuint arg2Mod) {
    fragmentOperation(false, 2, op, dst, dstMask, dstMod, {arg1, arg1Rep, arg1Mod, arg2, arg2Rep, arg2Mod});
}

void APIENTRY glColorFragmentOp3ATI(GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod, GLuint arg1, GLuint arg1Rep,
                                    GLuint arg1Mod, GLuint arg2, GLuint arg2Rep, GLuint arg2Mod, GLuint arg3,
                                    GLuint arg3Rep, GLuint arg3Mod) {
    fragmentOperation(false, 3, op, dst, dstMask, dstMod,
                      {arg1, arg1Rep, arg1Mod, arg2, arg2Rep, arg2Mod, arg3, arg3Rep, arg3Mod});
}

void APIENTRY glAlphaFragmentOp1ATI(GLenum op, GLuint dst, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod) {
    fragmentOperation(true, 1, op, dst, 0, dstMod, {arg1, arg1Rep, arg1Mod});
}

void APIENTRY glAlphaFragmentOp2ATI(GLenum op, GLuint dst, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod,
                                    GLuint arg2, GLuint arg2Rep, GLuint arg2Mod) {
    fragmentOperation(true, 2, op, dst, 0, dstMod, {arg1, arg1Rep, arg1Mod, arg2, arg2Rep, arg2Mod});
}

void APIENTRY glAlphaFragmentOp3ATI(GLenum op, GLuint dst, GLuint dstMod, GLuint arg1, GLuint arg1Rep, GLuint arg1Mod,
                                    GLuint arg2, GLuint arg2Rep, GLuint arg2Mod, GLuint arg3, GLuint arg3Rep,
                                    GLuint arg3Mod) {
    fragmentOperation(true, 3, op, dst, 0, dstMod,
                      {arg1, arg1Rep, arg1Mod, arg2, arg2Rep, arg2Mod, arg3, arg3Rep, arg3Mod});
}

void APIENTRY glSetFragmentShaderConstantATI(GLuint dst, const GLfloat* value) {
    GLContext* context = fragmentShaderContext();
    if (context == nullptr) {
        return;
    }
    // A display list keeps the four values the command was given.
    std::array<GLfloat, 4> values = {0.0f, 0.0f, 0.0f, 0.0f};
    const bool hasValue = value != nullptr;
    if (hasValue) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = value[i];
        }
    }
    if (context->recordDisplayListCallback([dst, values, hasValue](GLContext& replayContext) {
            replayContext.setFragmentShaderConstantAti(dst, hasValue ? values.data() : nullptr);
        })) {
        return;
    }
    context->setFragmentShaderConstantAti(dst, hasValue ? values.data() : nullptr);
}

}  // namespace appgl::impl
