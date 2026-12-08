#pragma once

// GL 4.6 compatibility section 10.7.5 names the only commands that may be
// called between the execution of Begin and the corresponding execution of
// End; any other command called there generates INVALID_OPERATION and has
// no other effect. Section 21.4.1 names the commands that are executed at
// once while a display list is compiled and are never placed in the list.
// This header decides, from a command's name, how it meets both rules.

#include <cstdint>
#include <string_view>

namespace appgl {

enum class BeginEndCommandClass : std::uint8_t {
    // Allowed between Begin and End: the vertex data commands (Vertex,
    // Color, SecondaryColor, Index, Normal, TexCoord, MultiTexCoord,
    // VertexAttrib, FogCoord), ArrayElement, EvalCoord, EvalPoint, Material,
    // CallList, CallLists and EdgeFlag (section 10.7.5); End, which applies
    // its own rule; NV_primitive_restart's PrimitiveRestartNV, which is
    // valid only there; and EXT_vertex_array's six array commands, which
    // that extension allows there ("It is not an error to call
    // VertexPointerEXT, ... between the execution of Begin and the
    // corresponding execution of End").
    Allowed,
    // Begin: refused between Begin and End as any other command is; a Begin
    // placed in a display list carries the same rule when the list is
    // called, so it needs no other record.
    Begin,
    // Any other command that a display list under construction holds.
    ListCommand,
    // Any other command of section 21.4.1, and every Get and Is query:
    // executed at once while a list is compiled.
    ExecutedAtOnce,
};

namespace beginend_detail {

// The array commands EXT_vertex_array allows between Begin and End.
inline constexpr std::string_view kExtVertexArrayCommands[] = {
    "glVertexPointerEXT", "glNormalPointerEXT",   "glColorPointerEXT",
    "glIndexPointerEXT",  "glTexCoordPointerEXT", "glEdgeFlagPointerEXT",
};

inline constexpr std::string_view kAllowedCommands[] = {
    "glEnd",       "glCallList", "glCallLists",
    "glArrayElement", "glEdgeFlag", "glEdgeFlagv",
};

// The families of section 10.7.5 whose commands are the family name and
// the component count and type of the command's form (3f, 4ubv, P3ui,
// I4i, L4dv, 4Nub, 2h). ColorMask, VertexPointer or VertexAttribDivisor
// carry a word after the family name and are other commands.
inline constexpr std::string_view kDataCommandFamilies[] = {
    "VertexAttrib", "Vertex",   "Color",         "SecondaryColor",
    "Index",        "Normal",   "TexCoord",      "MultiTexCoord",
    "FogCoord",     "EvalCoord", "EvalPoint",    "Material",
};
inline constexpr std::string_view kDataCommandFormLetters = "1234NILPbsifdhuv6";

// Section 21.4.1 by its categories (display lists, render modes, vertex
// arrays, client state, pixels and textures, occlusion queries, buffer,
// sampler, transform feedback, framebuffer and renderbuffer, program and
// shader objects, command stream management, debug output, multi-object
// binds), with NewList and EndList and the commands
// EXT_direct_state_access adds to the section. The Get and Is queries are
// matched by their prefix.
inline constexpr std::string_view kExecutedAtOnceCommands[] = {
    "glGenLists", "glDeleteLists", "glNewList", "glEndList",
    "glFeedbackBuffer", "glSelectBuffer", "glRenderMode",
    "glClientActiveTexture", "glColorPointer", "glEdgeFlagPointer",
    "glFogCoordPointer", "glIndexPointer", "glInterleavedArrays",
    "glNormalPointer", "glSecondaryColorPointer", "glTexCoordPointer",
    "glVertexAttribPointer", "glVertexAttribIPointer", "glVertexAttribLPointer",
    "glVertexPointer", "glPrimitiveRestartIndex", "glGenVertexArrays",
    "glDeleteVertexArrays", "glBindVertexArray",
    "glEnableClientState", "glDisableClientState", "glEnableVertexAttribArray",
    "glDisableVertexAttribArray", "glPushClientAttrib", "glPopClientAttrib",
    "glPixelStoref", "glPixelStorei", "glReadPixels", "glGenTextures",
    "glDeleteTextures", "glAreTexturesResident", "glTexBuffer",
    "glTexStorage1D", "glTexStorage2D", "glTexStorage3D", "glGenerateMipmap",
    "glGenQueries", "glDeleteQueries",
    "glGenBuffers", "glDeleteBuffers", "glBindBuffer", "glBindBufferRange",
    "glBindBufferBase", "glTransformFeedbackVaryings", "glMemoryBarrier",
    "glBufferData", "glBufferSubData", "glMapBuffer", "glMapBufferRange",
    "glFlushMappedBufferRange", "glUnmapBuffer",
    "glGenSamplers", "glDeleteSamplers",
    "glGenTransformFeedbacks", "glDeleteTransformFeedbacks",
    "glGenFramebuffers", "glBindFramebuffer", "glDeleteFramebuffers",
    "glCheckFramebufferStatus", "glGenRenderbuffers", "glBindRenderbuffer",
    "glDeleteRenderbuffers", "glRenderbufferStorage",
    "glRenderbufferStorageMultisample", "glFramebufferTexture",
    "glFramebufferTexture1D", "glFramebufferTexture2D", "glFramebufferTexture3D",
    "glFramebufferTextureLayer", "glFramebufferRenderbuffer", "glBlitFramebuffer",
    "glCreateProgram", "glCreateShader", "glCreateShaderProgramv",
    "glGenProgramPipelines", "glBindProgramPipeline", "glDeleteProgramPipelines",
    "glDeleteProgram", "glDeleteShader", "glAttachShader", "glDetachShader",
    "glBindAttribLocation", "glBindFragDataLocation", "glCompileShader",
    "glShaderSource", "glLinkProgram", "glValidateProgram",
    "glClientWaitSync", "glFenceSync", "glFinish", "glFlush",
    "glDebugMessageControl", "glDebugMessageInsert", "glDebugMessageCallback",
    "glGetDebugMessageLog",
    "glBindBuffersBase", "glBindBuffersRange", "glBindTextures", "glBindSamplers",
    "glBindImageTextures", "glBindVertexBuffers",
    "glPushClientAttribDefaultEXT", "glClientAttribDefaultEXT",
    "glCheckNamedFramebufferStatusEXT", "glNamedRenderbufferStorageEXT",
    "glNamedFramebufferTexture1DEXT", "glNamedFramebufferTexture2DEXT",
    "glNamedFramebufferTexture3DEXT", "glNamedFramebufferRenderbufferEXT",
    "glGenerateTextureMipmapEXT", "glGenerateMultiTexMipmapEXT",
    "glNamedCopyBufferSubDataEXT",
    // ATI_fragment_shader's commands but BindFragmentShaderATI and
    // SetFragmentShaderConstantATI (its additions to section 5.4 of OpenGL
    // 1.2.1: they are not compiled into display lists).
    "glGenFragmentShadersATI", "glDeleteFragmentShaderATI", "glBeginFragmentShaderATI",
    "glEndFragmentShaderATI", "glPassTexCoordATI", "glSampleMapATI",
    "glColorFragmentOp1ATI", "glColorFragmentOp2ATI", "glColorFragmentOp3ATI",
    "glAlphaFragmentOp1ATI", "glAlphaFragmentOp2ATI", "glAlphaFragmentOp3ATI",
};

// The name without one vendor suffix of the forms that alias a core or
// compatibility command (VertexAttrib4fARB, FogCoordfEXT, Vertex2hNV).
constexpr std::string_view withoutVendorSuffix(std::string_view name) {
    for (const std::string_view vendor : {std::string_view("ARB"), std::string_view("EXT"),
                                          std::string_view("NV")}) {
        if (name.size() > vendor.size() && name.ends_with(vendor)) {
            return name.substr(0, name.size() - vendor.size());
        }
    }
    return name;
}

constexpr bool isDataCommand(std::string_view base) {
    const std::string_view rest = base.substr(2);
    for (const std::string_view family : kDataCommandFamilies) {
        if (!rest.starts_with(family)) {
            continue;
        }
        const std::string_view form = rest.substr(family.size());
        if (!form.empty() &&
            form.find_first_not_of(kDataCommandFormLetters) == std::string_view::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace beginend_detail

// The class of the command `name` ("glVertex3f"). A name that is not a GL
// command's (a helper reached from several entry points) is
// ExecutedAtOnce: refused between Begin and End, never recorded in a list.
constexpr BeginEndCommandClass beginEndCommandClass(std::string_view name) {
    using namespace beginend_detail;
    if (!name.starts_with("gl") || name.size() < 3) {
        return BeginEndCommandClass::ExecutedAtOnce;
    }
    if (name == "glBegin") {
        return BeginEndCommandClass::Begin;
    }
    if (name == "glPrimitiveRestartNV") {
        return BeginEndCommandClass::Allowed;
    }
    for (const std::string_view command : kExtVertexArrayCommands) {
        if (name == command) {
            return BeginEndCommandClass::Allowed;
        }
    }
    const std::string_view base = withoutVendorSuffix(name);
    for (const std::string_view command : kAllowedCommands) {
        if (base == command) {
            return BeginEndCommandClass::Allowed;
        }
    }
    if (isDataCommand(base)) {
        return BeginEndCommandClass::Allowed;
    }
    if (name.starts_with("glGet") || name.starts_with("glIs")) {
        return BeginEndCommandClass::ExecutedAtOnce;
    }
    for (const std::string_view command : kExecutedAtOnceCommands) {
        if (name == command || base == command) {
            return BeginEndCommandClass::ExecutedAtOnce;
        }
    }
    return BeginEndCommandClass::ListCommand;
}

// The command name in the signature std::source_location reports for the
// function that called a context lookup ("void glRectf(GLfloat, GLfloat,
// GLfloat, GLfloat)", "void (anonymous namespace)::helper(int)"): the
// identifier before the parameter list.
constexpr std::string_view commandNameOfFunction(std::string_view signature) {
    constexpr std::string_view kUnnamedNamespace = "(anonymous namespace)::";
    std::size_t paren = 0;
    while (true) {
        paren = signature.find('(', paren);
        if (paren == std::string_view::npos ||
            signature.substr(paren, kUnnamedNamespace.size()) != kUnnamedNamespace) {
            break;
        }
        paren += kUnnamedNamespace.size();
    }
    const std::string_view head =
        paren == std::string_view::npos ? signature : signature.substr(0, paren);
    const std::size_t start = head.find_last_of(" :*&");
    return start == std::string_view::npos ? head : head.substr(start + 1);
}

}  // namespace appgl
