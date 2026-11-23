// GL_ATI_envmap_bumpmap: TexBumpParameter{i,f}vATI and
// GetTexBumpParameter{i,f}vATI (the extension's New Procedures and
// Functions), in a context of the compatibility profile.
//
// TexBumpParameter sets the rotation applied to each (du, dv) texel of the
// active unit's bump map, BUMP_ROT_MATRIX_ATI, four values:
//     du' = du * Rot[00] + dv * Rot[01]
//     dv' = du * Rot[10] + dv * Rot[11]
// in the order Rot[00], Rot[01], Rot[10], Rot[11]. It is executed at once
// and placed in a display list under construction, as the texture
// environment commands are. GetTexBumpParameter returns the rotation, its
// size BUMP_ROT_MATRIX_SIZE_ATI (4), the number of units that take a bump
// map BUMP_NUM_TEX_UNITS_ATI and those units BUMP_TEX_UNITS_ATI (TEXTURE0
// and TEXTURE1); it is never placed in a display list. Another name is
// INVALID_ENUM (the extension's Errors section).
//
// The extension does not say how the integer forms convert the rotation's
// values. TexBumpParameterivATI takes each integer as the value it is (GL
// 4.6 core section 2.2.1: an integer becomes floating-point state with or
// without normalization as the command describes, and the extension
// describes none), and GetTexBumpParameterivATI returns each value rounded
// to the nearest integer (section 2.2.2).
//
// While extensions::atiEnvmapBumpmapAvailable() is false (its flag is off,
// or the context is of the core profile) appglGetProcAddress resolves none
// of the commands, and each returns at once if called through its exported
// symbol.

#include "AppGLRuntime.h"

#include <array>
#include <cmath>

#include "../context/GLContext.h"
#include "../extensions/ExtensionAdvertising.h"

namespace appgl::impl {
namespace {

GLContext* bumpMapContext() {
    if (!extensions::atiEnvmapBumpmapAvailable()) {
        return nullptr;
    }
    return Runtime::shared().currentContext();
}

void setBumpParameter(GLContext* context, GLenum pname,
                      const std::array<GLfloat, 4>& values) {
    if (context->recordDisplayListCallback(
            [pname, values](GLContext& replayContext) {
                replayContext.setTexBumpParameterCompat(pname, values.data());
            })) {
        return;
    }
    context->setTexBumpParameterCompat(pname, values.data());
}

}  // namespace

void APIENTRY glTexBumpParameterivATI(GLenum pname, const GLint* param) {
    GLContext* context = bumpMapContext();
    if (context == nullptr || param == nullptr) {
        return;
    }
    std::array<GLfloat, 4> values = {};
    // Only BUMP_ROT_MATRIX_ATI takes values, four of them; another name
    // reads none and is refused.
    if (pname == GL_BUMP_ROT_MATRIX_ATI) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = static_cast<GLfloat>(param[i]);
        }
    }
    setBumpParameter(context, pname, values);
}

void APIENTRY glTexBumpParameterfvATI(GLenum pname, const GLfloat* param) {
    GLContext* context = bumpMapContext();
    if (context == nullptr || param == nullptr) {
        return;
    }
    std::array<GLfloat, 4> values = {};
    if (pname == GL_BUMP_ROT_MATRIX_ATI) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = param[i];
        }
    }
    setBumpParameter(context, pname, values);
}

void APIENTRY glGetTexBumpParameterivATI(GLenum pname, GLint* param) {
    GLContext* context = bumpMapContext();
    if (context == nullptr || param == nullptr) {
        return;
    }
    GLfloat values[4] = {};
    const std::size_t count = context->getTexBumpParameterCompat(pname, values);
    for (std::size_t i = 0; i < count; ++i) {
        param[i] = static_cast<GLint>(std::lround(values[i]));
    }
}

void APIENTRY glGetTexBumpParameterfvATI(GLenum pname, GLfloat* param) {
    GLContext* context = bumpMapContext();
    if (context == nullptr || param == nullptr) {
        return;
    }
    GLfloat values[4] = {};
    const std::size_t count = context->getTexBumpParameterCompat(pname, values);
    for (std::size_t i = 0; i < count; ++i) {
        param[i] = values[i];
    }
}

}  // namespace appgl::impl
