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
// rewrites of the text would hide from the front end, and from GLSL 1.20 on
// a function declaration inside a function body, which the rewritten
// version line would hide from the front end too.
// In a fragment shader the scan also refuses a static assignment to more
// than one of gl_FragColor, gl_FragData and the user-defined outputs, dead
// code included, a rule the rewritten source no longer shows.
std::vector<GlslDeclaredVersionHit> scanGlslDeclaredVersion(
    std::string_view source, GlslDeclaredVersionStage stage);

// The compile log for the first hit, or an empty string when there is none.
std::string glslDeclaredVersionDiagnostic(
    std::string_view source, GlslDeclaredVersionStage stage);

// Whether a desktop fragment shader can still use the built-in colour outputs
// gl_FragColor and gl_FragData once the preprocessor has run. A name the text
// mentions only in comments, in a region a false conditional removes, or as a
// macro (the name a #define defines, and its uses while that object-like
// macro stands for other text) is not used. What this lexical view cannot
// settle counts as a use: a mention under a conditional it cannot decide or
// in a macro's replacement list, an ES source, an #include, token pasting,
// and a conditional on a name the front end or the runtime may define (a gl_
// name among them) or on a macro defined or undefined under an undecided
// conditional.
struct GlslFragmentBuiltinOutputUse {
    bool fragColor = true;
    bool fragData = true;
};
GlslFragmentBuiltinOutputUse scanGlslFragmentBuiltinOutputUse(std::string_view source);

// Whether a desktop or ES source holds the stringification operator: a '#' directly before a name in the replacement
// list of a #define the preprocessor processes (GLSL 4.60 section 3.3: token pasting, ##, is the only number sign
// based operator). A #define in a group that a false conditional skips is not processed and does not count; one
// under a conditional this lexical view cannot decide counts. Comments are not part of a directive.
bool glslSourceUsesStringification(std::string_view source);

}  // namespace appgl
