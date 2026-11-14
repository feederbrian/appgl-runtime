#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "../../include/AppGL/glcorearb.h"
#include "../objects/GLObjectStore.h"

namespace appgl {

// Lightweight GLSL source reflector. Phase 6 ships with this built-in scanner so
// shader/program lifecycle entry points have meaningful reflection metadata
// without depending on the vendored glslang/SPIRV-Cross build (which the Xcode
// framework target does not yet link). The scanner recognizes top-level
// `uniform`, `in`, `out`, `attribute`, and `varying` declarations with optional
// `layout(location = N)` qualifiers and optional bracket array sizing.
//
// Limitations (intentional, the gauntlet uses well-formed minimal sources):
//   - No preprocessor expansion beyond stripping `#version` / `#extension` lines.
//   - No struct types, no interface blocks, no nested arrays.
//   - Comments and string content are stripped before tokenization.
struct GLSLReflectionResult {
    std::vector<GLShaderDeclaration> uniforms;
    // One entry per leaf of a struct-typed uniform that carries an
    // initializer (`s.v`, `s[1].f`): the leaf's name as reflection reports
    // it, its type and array size, and its default values. The struct
    // uniform itself is not reported; the link reflects its leaves.
    std::vector<GLShaderDeclaration> structUniformLeafDefaults;
    // One entry per sampler or image leaf of a structure uniform, named the
    // way reflection names it (`s[1][0].tex`), with the type the source
    // declares and the bindless layout in force at the declaration
    // (GL_ARB_bindless_texture: such a leaf is a member of the default
    // uniform block holding its 64-bit value, which reflection reports as a
    // uvec2).
    std::vector<GLShaderDeclaration> structUniformOpaqueLeaves;
    std::vector<GLShaderDeclaration> inputs;
    std::vector<GLShaderDeclaration> outputs;
    // Inputs and outputs declared with a structure type, and the members of
    // input and output blocks that carry a location qualifier: one entry per
    // resource the program interface lists for them (GL 4.6 core section
    // 7.3.1.1), with the location GLSL gives it (-1 when none was given).
    // A block with no location qualifier is not listed here.
    std::vector<GLShaderDeclaration> aggregateInputs;
    std::vector<GLShaderDeclaration> aggregateOutputs;
    std::string log;
    bool ok = true;
};

GLSLReflectionResult reflectGLSL(std::string_view source, GLenum stage);

// Returns 1 (scalar), 2..4 (vector), or 4/9/16 (matrix) for the GL uniform type
// enum. Used by the uniform setters to size the value buffer per location.
GLint glslComponentCount(GLenum type);

// Returns the canonical GLSL keyword for a uniform/attribute type enum.
const char* glslTypeKeyword(GLenum type);

}  // namespace appgl
