#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace appgl {

enum class GlslDeclaredVersionStage {
    Vertex,
    Fragment,
    Geometry,
    TessControl,
    TessEval,
    Compute,
    Unknown,
};

// One construct the declared GLSL version does not provide, or one that no
// version allows where it stands.
struct GlslDeclaredVersionHit {
    std::string rule;
    int line = 0;
    std::string token;
};

// Scans a desktop GLSL source, as the application handed it over, for
// constructs that only a later language version or an enabled extension
// provides, and for `#pragma debug` / `#pragma optimize` inside a function
// body, which no version allows. The check is lexical: it reads the first
// #version directive, tracks #extension directives and preprocessor
// conditionals, and looks at token shapes. It never fires on `#version 100`
// or an ES profile, on a token that a #define names, or inside a conditional
// whose value it cannot decide. An empty result means nothing was found.
// It also refuses a few forms no version allows that the runtime's own
// rewrites of the text would hide from the front end.
// In a fragment shader the scan also refuses a static assignment to more
// than one of gl_FragColor, gl_FragData and the user-defined outputs, dead
// code included, a rule the rewritten source no longer shows.
std::vector<GlslDeclaredVersionHit> scanGlslDeclaredVersion(
    std::string_view source, GlslDeclaredVersionStage stage);

// The compile log for the first hit, or an empty string when there is none.
std::string glslDeclaredVersionDiagnostic(
    std::string_view source, GlslDeclaredVersionStage stage);

}  // namespace appgl
