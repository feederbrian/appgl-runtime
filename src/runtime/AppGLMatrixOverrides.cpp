// Hand-written fixed-function matrix entry points.
//
// The codegen normally emits a no-op `extern "C" APIENTRY` stub for every
// compat-profile entry into `gl_fixed_function.gen.cpp`. The names listed
// in `MANUAL_FIXED_FUNCTION_OVERRIDES` (see
// `tools/gen_from_registry/generate_from_registry.py`) are EXCLUDED from
// that emission so this translation unit can supply the real definitions
// without symbol collisions. Forward declarations in
// `gl_procaddress.gen.cpp` still live in codegen, so engines that resolve
// these names through `appglGetProcAddress` get a function pointer that
// lands here.
//
// Each entry point routes the call into the per-context
// `MatrixStateMirror` which the compat-shader rewriter
// (`shader/CompatShaderRewrite.h`) and the draw-time uniform pusher in
// `GLContext::draw*` rely on for synthesized `appgl_*` matrix uniforms.
// Errors (invalid enum, stack overflow/underflow) are pushed via
// `GLContext::pushError` so they appear both in the per-context glGetError
// queue AND the runtime ring buffer for external diagnostics.
//
// Why this lives in runtime/ rather than state/: the matrix mirror itself
// is a pure state machine with no Runtime dependency (so it can be unit
// tested in isolation). The entry points DO depend on Runtime + GLContext
// to look up the current context and push errors, so they live alongside
// the rest of the AppGL runtime translation units.

#include <array>

#include "../../include/AppGL/glcorearb.h"

#include "../context/GLContext.h"
#include "../state/GLStateTracker.h"
#include "../state/MatrixStateMirror.h"
#include "AppGLRuntime.h"

#ifndef GL_MAX_TEXTURE_COORDS
#define GL_MAX_TEXTURE_COORDS 0x8871
#endif

namespace {

// Convenience accessor — every matrix entry point starts with this lookup.
// Returns nullptr when there is no current context, in which case the entry
// point silently no-ops (matches the rest of the runtime: calls without a
// current context are dropped without crashing, and there is no spec-defined
// error to report — `glGetError` itself requires a current context).
//
// No command of this file is among those GL 4.6 compatibility section
// 10.7.5 allows between Begin and End: there the lookup records the
// INVALID_OPERATION of the entry point that calls it and answers as if no
// context were current, so the command has no effect.
appgl::GLContext* matrixContext(
    std::source_location entry = std::source_location::current()) {
    auto& runtime = appgl::Runtime::shared();
    if (runtime.commandChecksActive() && !runtime.admitCommand(entry.function_name())) {
        return nullptr;
    }
    return runtime.currentContext();
}

// GL 4.6 compatibility section 21.4: the matrix commands are placed in the
// display list under construction (section 21.4.1 does not name them).
// In GL_COMPILE mode the command is not executed, so the matrices and the
// matrix mode stay as they are until the list is called. The replay runs
// the same operation on the matrix current then: the one the matrix mode
// and the active texture unit select at the call. GL_COMPILE_AND_EXECUTE
// also runs it now. A command that reads an array keeps its own copy.
template <typename Command>
void runOrRecordMatrixCommand(appgl::GLContext& context, Command command) {
    if (context.displayListCompiling() &&
        context.recordDisplayListCallback(
            [command](appgl::GLContext& replayContext) { command(replayContext); })) {
        return;
    }
    command(context);
}

template <typename T>
std::array<T, 16> copyMatrix(const T* m) {
    std::array<T, 16> values{};
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = m[i];
    }
    return values;
}

}  // namespace

using CompatMatrixCommand = appgl::GLContext::CompatMatrixCommand;

extern "C" void APIENTRY glClientActiveTexture(GLenum texture) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    GLint maxTextureCoords = 8;
    ctx->queryInteger(GL_MAX_TEXTURE_COORDS, &maxTextureCoords);
    if (maxTextureCoords <= 0) {
        maxTextureCoords = 8;
    }
    if (texture < GL_TEXTURE0 ||
        static_cast<GLint>(texture - GL_TEXTURE0) >= maxTextureCoords) {
        ctx->pushError(GL_INVALID_ENUM, "glClientActiveTexture",
                       "texture unit exceeds GL_MAX_TEXTURE_COORDS");
        return;
    }
    // CLIENT_ACTIVE_TEXTURE: the texture coordinate set the coordinate
    // array commands and queries address (GL 4.6 compatibility section
    // 10.3.3). It does not change ACTIVE_TEXTURE, the server unit that
    // texture binding, enables, environments, coordinate generation and
    // the texture matrix address.
    (void)ctx->clientActiveTexture(texture);
}

extern "C" void APIENTRY glMatrixMode(GLenum mode) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [mode](appgl::GLContext& context) {
        if (!context.matrixState().setMatrixMode(mode)) {
            context.pushError(GL_INVALID_ENUM, "glMatrixMode",
                              "mode is not GL_MODELVIEW, GL_PROJECTION, or GL_TEXTURE");
        }
    });
}

extern "C" void APIENTRY glLoadIdentity(void) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [](appgl::GLContext& context) {
        context.matrixState().loadIdentity();
    });
}

extern "C" void APIENTRY glLoadMatrixf(const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().loadMatrix(values.data());
    });
}

extern "C" void APIENTRY glLoadMatrixd(const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().loadMatrix(values.data());
    });
}

extern "C" void APIENTRY glLoadTransposeMatrixf(const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().loadTransposeMatrix(values.data());
    });
}

extern "C" void APIENTRY glLoadTransposeMatrixd(const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().loadTransposeMatrix(values.data());
    });
}

extern "C" void APIENTRY glMultMatrixf(const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().multMatrix(values.data());
    });
}

extern "C" void APIENTRY glMultMatrixd(const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().multMatrix(values.data());
    });
}

extern "C" void APIENTRY glMultTransposeMatrixf(const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().multTransposeMatrix(values.data());
    });
}

extern "C" void APIENTRY glMultTransposeMatrixd(const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    const auto values = copyMatrix(m);
    runOrRecordMatrixCommand(*ctx, [values](appgl::GLContext& context) {
        context.matrixState().multTransposeMatrix(values.data());
    });
}

extern "C" void APIENTRY glPushMatrix(void) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->pushMatrixCompat();
}

extern "C" void APIENTRY glPopMatrix(void) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->popMatrixCompat();
}

extern "C" void APIENTRY glTranslatef(GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const double dx = x, dy = y, dz = z;
    runOrRecordMatrixCommand(*ctx, [dx, dy, dz](appgl::GLContext& context) {
        context.matrixState().translate(dx, dy, dz);
    });
}

extern "C" void APIENTRY glTranslated(GLdouble x, GLdouble y, GLdouble z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [x, y, z](appgl::GLContext& context) {
        context.matrixState().translate(x, y, z);
    });
}

extern "C" void APIENTRY glRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const double da = angle, dx = x, dy = y, dz = z;
    runOrRecordMatrixCommand(*ctx, [da, dx, dy, dz](appgl::GLContext& context) {
        context.matrixState().rotate(da, dx, dy, dz);
    });
}

extern "C" void APIENTRY glRotated(GLdouble angle, GLdouble x, GLdouble y, GLdouble z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [angle, x, y, z](appgl::GLContext& context) {
        context.matrixState().rotate(angle, x, y, z);
    });
}

extern "C" void APIENTRY glScalef(GLfloat x, GLfloat y, GLfloat z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const double dx = x, dy = y, dz = z;
    runOrRecordMatrixCommand(*ctx, [dx, dy, dz](appgl::GLContext& context) {
        context.matrixState().scale(dx, dy, dz);
    });
}

extern "C" void APIENTRY glScaled(GLdouble x, GLdouble y, GLdouble z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [x, y, z](appgl::GLContext& context) {
        context.matrixState().scale(x, y, z);
    });
}

extern "C" void APIENTRY glOrtho(GLdouble left, GLdouble right, GLdouble bottom,
                                  GLdouble top, GLdouble zNear, GLdouble zFar) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [left, right, bottom, top, zNear, zFar](appgl::GLContext& context) {
        context.matrixState().ortho(left, right, bottom, top, zNear, zFar);
    });
}

extern "C" void APIENTRY glFrustum(GLdouble left, GLdouble right, GLdouble bottom,
                                    GLdouble top, GLdouble zNear, GLdouble zFar) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    runOrRecordMatrixCommand(*ctx, [left, right, bottom, top, zNear, zFar](appgl::GLContext& context) {
        context.matrixState().frustum(left, right, bottom, top, zNear, zFar);
    });
}

extern "C" void APIENTRY glMatrixLoadfEXT(GLenum mode, const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::LoadMatrixFloat,
                                  mode, m, nullptr, "glMatrixLoadfEXT");
}

extern "C" void APIENTRY glMatrixLoaddEXT(GLenum mode, const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::LoadMatrixDouble,
                                  mode, nullptr, m, "glMatrixLoaddEXT");
}

extern "C" void APIENTRY glMatrixMultfEXT(GLenum mode, const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::MultMatrixFloat,
                                  mode, m, nullptr, "glMatrixMultfEXT");
}

extern "C" void APIENTRY glMatrixMultdEXT(GLenum mode, const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::MultMatrixDouble,
                                  mode, nullptr, m, "glMatrixMultdEXT");
}

extern "C" void APIENTRY glMatrixLoadIdentityEXT(GLenum mode) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::LoadIdentity,
                                  mode, nullptr, nullptr,
                                  "glMatrixLoadIdentityEXT");
}

extern "C" void APIENTRY glMatrixRotatefEXT(GLenum mode,
                                             GLfloat angle,
                                             GLfloat x,
                                             GLfloat y,
                                             GLfloat z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {
        static_cast<GLdouble>(angle),
        static_cast<GLdouble>(x),
        static_cast<GLdouble>(y),
        static_cast<GLdouble>(z),
    };
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Rotate,
                                  mode, nullptr, values,
                                  "glMatrixRotatefEXT");
}

extern "C" void APIENTRY glMatrixRotatedEXT(GLenum mode,
                                             GLdouble angle,
                                             GLdouble x,
                                             GLdouble y,
                                             GLdouble z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {angle, x, y, z};
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Rotate,
                                  mode, nullptr, values,
                                  "glMatrixRotatedEXT");
}

extern "C" void APIENTRY glMatrixScalefEXT(GLenum mode,
                                            GLfloat x,
                                            GLfloat y,
                                            GLfloat z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {
        static_cast<GLdouble>(x),
        static_cast<GLdouble>(y),
        static_cast<GLdouble>(z),
    };
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Scale,
                                  mode, nullptr, values,
                                  "glMatrixScalefEXT");
}

extern "C" void APIENTRY glMatrixScaledEXT(GLenum mode,
                                            GLdouble x,
                                            GLdouble y,
                                            GLdouble z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {x, y, z};
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Scale,
                                  mode, nullptr, values,
                                  "glMatrixScaledEXT");
}

extern "C" void APIENTRY glMatrixTranslatefEXT(GLenum mode,
                                                GLfloat x,
                                                GLfloat y,
                                                GLfloat z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {
        static_cast<GLdouble>(x),
        static_cast<GLdouble>(y),
        static_cast<GLdouble>(z),
    };
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Translate,
                                  mode, nullptr, values,
                                  "glMatrixTranslatefEXT");
}

extern "C" void APIENTRY glMatrixTranslatedEXT(GLenum mode,
                                                GLdouble x,
                                                GLdouble y,
                                                GLdouble z) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {x, y, z};
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Translate,
                                  mode, nullptr, values,
                                  "glMatrixTranslatedEXT");
}

extern "C" void APIENTRY glMatrixOrthoEXT(GLenum mode,
                                           GLdouble left,
                                           GLdouble right,
                                           GLdouble bottom,
                                           GLdouble top,
                                           GLdouble zNear,
                                           GLdouble zFar) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {left, right, bottom, top, zNear, zFar};
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Ortho,
                                  mode, nullptr, values,
                                  "glMatrixOrthoEXT");
}

extern "C" void APIENTRY glMatrixFrustumEXT(GLenum mode,
                                             GLdouble left,
                                             GLdouble right,
                                             GLdouble bottom,
                                             GLdouble top,
                                             GLdouble zNear,
                                             GLdouble zFar) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    const GLdouble values[] = {left, right, bottom, top, zNear, zFar};
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Frustum,
                                  mode, nullptr, values,
                                  "glMatrixFrustumEXT");
}

extern "C" void APIENTRY glMatrixPushEXT(GLenum mode) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Push,
                                  mode, nullptr, nullptr,
                                  "glMatrixPushEXT");
}

extern "C" void APIENTRY glMatrixPopEXT(GLenum mode) {
    auto* ctx = matrixContext();
    if (ctx == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::Pop,
                                  mode, nullptr, nullptr,
                                  "glMatrixPopEXT");
}

extern "C" void APIENTRY glMatrixLoadTransposefEXT(GLenum mode, const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::LoadTransposeMatrixFloat,
                                  mode, m, nullptr,
                                  "glMatrixLoadTransposefEXT");
}

extern "C" void APIENTRY glMatrixLoadTransposedEXT(GLenum mode, const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::LoadTransposeMatrixDouble,
                                  mode, nullptr, m,
                                  "glMatrixLoadTransposedEXT");
}

extern "C" void APIENTRY glMatrixMultTransposefEXT(GLenum mode, const GLfloat* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::MultTransposeMatrixFloat,
                                  mode, m, nullptr,
                                  "glMatrixMultTransposefEXT");
}

extern "C" void APIENTRY glMatrixMultTransposedEXT(GLenum mode, const GLdouble* m) {
    auto* ctx = matrixContext();
    if (ctx == nullptr || m == nullptr) {
        return;
    }
    ctx->applyMatrixCommandCompat(CompatMatrixCommand::MultTransposeMatrixDouble,
                                  mode, nullptr, m,
                                  "glMatrixMultTransposedEXT");
}
