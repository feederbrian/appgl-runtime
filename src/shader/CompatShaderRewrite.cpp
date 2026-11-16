#include "CompatShaderRewrite.h"
#include "GlslDeclaredVersion.h"

#include "../runtime/AppGLProfile.h"

#include <AppGL/AppGL.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace appgl {

namespace {

std::string maskCommentsAndStrings(std::string_view source);
std::string_view trimAscii(std::string_view text);

bool isIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// Returns true iff `needle` appears in `hay` as a complete word — not
// surrounded by other identifier characters on either side. This is what
// distinguishes `gl_ModelViewMatrix` from `gl_ModelViewMatrixInverse` and
// `gl_ModelViewProjectionMatrix` (which differs at position 12, but the
// word-boundary check catches the trailing `Inverse` form regardless).
bool containsIdentifier(std::string_view hay, std::string_view needle) {
    if (needle.empty() || hay.size() < needle.size()) {
        return false;
    }
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = hay.find(needle, pos);
        if (found == std::string_view::npos) {
            return false;
        }
        const bool leftOk = (found == 0) || !isIdentChar(hay[found - 1]);
        const std::size_t end = found + needle.size();
        const bool rightOk = (end >= hay.size()) || !isIdentChar(hay[end]);
        if (leftOk && rightOk) {
            return true;
        }
        pos = found + 1;
    }
}

// Replace every word-boundary occurrence of `from` with `to` in `src`.
// Word-boundary match prevents e.g. `gl_Vertex` from being rewritten
// inside `gl_VertexID`. Used for rewriting the pre-core identifier
// aliases (`gl_Vertex` → `appgl_Vertex`, `varying` → `in`/`out`, etc.)
// once their corresponding `#define` / preamble declarations have been
// committed to the scan flags.
void replaceIdentifier(std::string& src,
                       std::string_view from,
                       std::string_view to) {
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = src.find(from, pos);
        if (found == std::string::npos) {
            return;
        }
        const bool leftOk = (found == 0) || !isIdentChar(src[found - 1]);
        const std::size_t end = found + from.size();
        const bool rightOk = (end >= src.size()) || !isIdentChar(src[end]);
        if (leftOk && rightOk) {
            src.replace(found, from.size(), to);
            pos = found + to.size();
        } else {
            pos = found + 1;
        }
    }
}

// Like replaceIdentifier, but only for occurrences at global scope: a keyword
// inside braces (an interface block body, a function body) is left for the
// front end to judge. Brace depth is read from the comment- and string-masked
// text so braces in comments and literals do not count.
void replaceIdentifierAtGlobalScope(std::string& src,
                                    std::string_view from,
                                    std::string_view to) {
    const std::string masked = maskCommentsAndStrings(src);
    std::string out;
    out.reserve(src.size());
    int depth = 0;
    std::size_t pos = 0;
    while (pos < src.size()) {
        const char c = masked[pos];
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
            }
        } else if (depth == 0 && masked.compare(pos, from.size(), from) == 0) {
            const bool leftOk = (pos == 0) || !isIdentChar(masked[pos - 1]);
            const std::size_t end = pos + from.size();
            const bool rightOk = (end >= masked.size()) || !isIdentChar(masked[end]);
            if (leftOk && rightOk) {
                out.append(to);
                pos = end;
                continue;
            }
        }
        out.push_back(src[pos]);
        ++pos;
    }
    src = std::move(out);
}

bool replaceFunctionIdentifier(std::string& src,
                               std::string_view from,
                               std::string_view to) {
    bool didReplace = false;
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = src.find(from, pos);
        if (found == std::string::npos) {
            return didReplace;
        }
        const bool leftOk = (found == 0) || !isIdentChar(src[found - 1]);
        const std::size_t end = found + from.size();
        const bool rightOk = (end >= src.size()) || !isIdentChar(src[end]);
        if (!leftOk || !rightOk) {
            pos = found + 1;
            continue;
        }
        std::size_t call = end;
        while (call < src.size() &&
               std::isspace(static_cast<unsigned char>(src[call]))) {
            ++call;
        }
        if (call < src.size() && src[call] == '(') {
            src.replace(found, from.size(), to);
            didReplace = true;
            pos = found + to.size();
        } else {
            pos = found + 1;
        }
    }
}

bool isPreprocessorDirectiveLine(const std::string& src, std::size_t pos) {
    std::size_t lineStart = src.rfind('\n', pos);
    lineStart = (lineStart == std::string::npos) ? 0 : lineStart + 1;
    while (lineStart < src.size() &&
           (src[lineStart] == ' ' || src[lineStart] == '\t' ||
            src[lineStart] == '\r')) {
        ++lineStart;
    }
    return lineStart < src.size() && src[lineStart] == '#';
}

std::size_t skipPreprocessorDirective(const std::string& src,
                                      std::size_t pos) {
    while (pos < src.size()) {
        std::size_t eol = src.find('\n', pos);
        if (eol == std::string::npos) {
            return src.size();
        }
        std::size_t last = eol;
        while (last > pos &&
               (src[last - 1] == ' ' || src[last - 1] == '\t' ||
                src[last - 1] == '\r')) {
            --last;
        }
        const bool continued = last > pos && src[last - 1] == '\\';
        pos = eol + 1;
        if (!continued) {
            return pos;
        }
    }
    return pos;
}

std::size_t skipStringLiteral(const std::string& src, std::size_t pos) {
    const char quote = src[pos];
    ++pos;
    while (pos < src.size()) {
        if (src[pos] == '\\' && pos + 1 < src.size()) {
            pos += 2;
            continue;
        }
        if (src[pos] == quote) {
            return pos + 1;
        }
        ++pos;
    }
    return pos;
}

std::size_t skipLineComment(const std::string& src, std::size_t pos) {
    const std::size_t eol = src.find('\n', pos);
    return (eol == std::string::npos) ? src.size() : eol + 1;
}

std::size_t skipBlockComment(const std::string& src, std::size_t pos) {
    const std::size_t end = src.find("*/", pos + 2);
    return (end == std::string::npos) ? src.size() : end + 2;
}

bool containsCodeIdentifier(const std::string& src, std::string_view needle) {
    if (needle.empty() || src.size() < needle.size()) {
        return false;
    }
    std::size_t pos = 0;
    while (pos < src.size()) {
        if (isPreprocessorDirectiveLine(src, pos)) {
            pos = skipPreprocessorDirective(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "//") == 0) {
            pos = skipLineComment(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "/*") == 0) {
            pos = skipBlockComment(src, pos);
            continue;
        }
        if (src[pos] == '"' || src[pos] == '\'') {
            pos = skipStringLiteral(src, pos);
            continue;
        }
        if (src.compare(pos, needle.size(), needle) == 0) {
            const bool leftOk = (pos == 0) || !isIdentChar(src[pos - 1]);
            const std::size_t end = pos + needle.size();
            const bool rightOk =
                (end >= src.size()) || !isIdentChar(src[end]);
            if (leftOk && rightOk) {
                return true;
            }
        }
        ++pos;
    }
    return false;
}

// True when the source carries an `#extension <name> ...` directive naming
// exactly `name` (identifier boundary after it). containsCodeIdentifier
// skips every preprocessor line by design, so a source whose only mention
// of an extension is its directive -- the normal case -- is invisible to
// it; a version-floor rule keyed on a directive needs this scan instead.
// `#if defined GL_X`, comments and code mentions do not count.
bool hasExtensionDirective(const std::string& src, std::string_view name) {
    std::size_t pos = 0;
    while (pos < src.size()) {
        std::size_t eol = src.find('\n', pos);
        if (eol == std::string::npos) {
            eol = src.size();
        }
        std::size_t i = pos;
        while (i < eol && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r')) {
            ++i;
        }
        if (i < eol && src[i] == '#') {
            ++i;
            while (i < eol && (src[i] == ' ' || src[i] == '\t')) {
                ++i;
            }
            if (src.compare(i, 9, "extension") == 0) {
                i += 9;
                while (i < eol && (src[i] == ' ' || src[i] == '\t')) {
                    ++i;
                }
                if (src.compare(i, name.size(), name) == 0) {
                    const std::size_t end = i + name.size();
                    if (end >= eol || !isIdentChar(src[end])) {
                        return true;
                    }
                }
            }
        }
        pos = eol + 1;
    }
    return false;
}

bool replaceCodeIdentifier(std::string& src,
                           std::string_view from,
                           std::string_view to) {
    bool didReplace = false;
    std::size_t pos = 0;
    while (pos < src.size()) {
        if (isPreprocessorDirectiveLine(src, pos)) {
            pos = skipPreprocessorDirective(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "//") == 0) {
            pos = skipLineComment(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "/*") == 0) {
            pos = skipBlockComment(src, pos);
            continue;
        }
        if (src[pos] == '"' || src[pos] == '\'') {
            pos = skipStringLiteral(src, pos);
            continue;
        }
        if (src.compare(pos, from.size(), from) == 0) {
            const bool leftOk = (pos == 0) || !isIdentChar(src[pos - 1]);
            const std::size_t end = pos + from.size();
            const bool rightOk =
                (end >= src.size()) || !isIdentChar(src[end]);
            if (leftOk && rightOk) {
                src.replace(pos, from.size(), to);
                didReplace = true;
                pos += to.size();
                continue;
            }
        }
        ++pos;
    }
    return didReplace;
}

// Whole-identifier replacement inside `#define` bodies. The code replacer
// above skips every preprocessor line by design, so a source that names a
// legacy function only as a macro's replacement text (`#define textureInst
// texture2DGradARB`, then `textureInst(...)`) reaches the front end with the
// name intact unless the body is rewritten too. Only the replacement text
// after the macro name (and a function-like macro's parameter list) is
// scanned; a continued directive is one body; comments in it are left alone.
bool replaceDefineBodyIdentifier(std::string& src,
                                 std::string_view from,
                                 std::string_view to) {
    bool didReplace = false;
    std::size_t lineStart = 0;
    while (lineStart < src.size()) {
        std::size_t eol = src.find('\n', lineStart);
        if (eol == std::string::npos) {
            eol = src.size();
        }
        while (eol < src.size() && eol > lineStart && src[eol - 1] == '\\') {
            eol = src.find('\n', eol + 1);
            if (eol == std::string::npos) {
                eol = src.size();
            }
        }
        std::size_t i = lineStart;
        auto skipBlanks = [&]() {
            while (i < eol && (src[i] == ' ' || src[i] == '\t')) {
                ++i;
            }
        };
        skipBlanks();
        bool isDefine = false;
        if (i < eol && src[i] == '#') {
            ++i;
            skipBlanks();
            if (src.compare(i, 6, "define") == 0 && i + 6 < eol &&
                (src[i + 6] == ' ' || src[i + 6] == '\t')) {
                i += 6;
                isDefine = true;
            }
        }
        if (!isDefine) {
            lineStart = eol + 1;
            continue;
        }
        skipBlanks();
        while (i < eol && isIdentChar(src[i])) {
            ++i;
        }
        if (i < eol && src[i] == '(') {
            while (i < eol && src[i] != ')') {
                ++i;
            }
            if (i < eol) {
                ++i;
            }
        }
        while (i < eol) {
            if (src.compare(i, 2, "//") == 0) {
                break;
            }
            if (src.compare(i, 2, "/*") == 0) {
                const std::size_t close = src.find("*/", i + 2);
                if (close == std::string::npos || close + 2 > eol) {
                    break;
                }
                i = close + 2;
                continue;
            }
            if (src.compare(i, from.size(), from) == 0) {
                const bool leftOk = (i == 0) || !isIdentChar(src[i - 1]);
                const std::size_t end = i + from.size();
                const bool rightOk =
                    (end >= src.size()) || !isIdentChar(src[end]);
                if (leftOk && rightOk) {
                    src.replace(i, from.size(), to);
                    eol = eol + to.size() - from.size();
                    i += to.size();
                    didReplace = true;
                    continue;
                }
            }
            ++i;
        }
        lineStart = eol + 1;
    }
    return didReplace;
}

std::size_t findCodeFunctionIdentifier(const std::string& src,
                                       std::string_view name,
                                       std::size_t pos = 0) {
    while (pos < src.size()) {
        if (isPreprocessorDirectiveLine(src, pos)) {
            pos = skipPreprocessorDirective(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "//") == 0) {
            pos = skipLineComment(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "/*") == 0) {
            pos = skipBlockComment(src, pos);
            continue;
        }
        if (src[pos] == '"' || src[pos] == '\'') {
            pos = skipStringLiteral(src, pos);
            continue;
        }
        if (src.compare(pos, name.size(), name) != 0) {
            ++pos;
            continue;
        }
        const bool leftOk = (pos == 0) || !isIdentChar(src[pos - 1]);
        const std::size_t end = pos + name.size();
        const bool rightOk =
            (end >= src.size()) || !isIdentChar(src[end]);
        if (!leftOk || !rightOk) {
            ++pos;
            continue;
        }
        std::size_t call = end;
        while (call < src.size() &&
               std::isspace(static_cast<unsigned char>(src[call]))) {
            ++call;
        }
        if (call < src.size() && src[call] == '(') {
            return pos;
        }
        ++pos;
    }
    return std::string::npos;
}

bool containsCodeFunctionIdentifier(const std::string& src,
                                    std::string_view name) {
    return findCodeFunctionIdentifier(src, name) != std::string::npos;
}

bool replaceCodeFunctionIdentifier(std::string& src,
                                   std::string_view from,
                                   std::string_view to) {
    bool didReplace = false;
    std::size_t pos = 0;
    while (true) {
        const std::size_t found =
            findCodeFunctionIdentifier(src, from, pos);
        if (found == std::string::npos) {
            return didReplace;
        }
        src.replace(found, from.size(), to);
        didReplace = true;
        pos = found + to.size();
    }
}

bool replaceCodeUnsignedInt(std::string& src) {
    static constexpr std::string_view kUnsigned = "unsigned";
    static constexpr std::string_view kInt = "int";
    bool didReplace = false;
    std::size_t pos = 0;
    while (pos < src.size()) {
        if (isPreprocessorDirectiveLine(src, pos)) {
            pos = skipPreprocessorDirective(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "//") == 0) {
            pos = skipLineComment(src, pos);
            continue;
        }
        if (src.compare(pos, 2, "/*") == 0) {
            pos = skipBlockComment(src, pos);
            continue;
        }
        if (src[pos] == '"' || src[pos] == '\'') {
            pos = skipStringLiteral(src, pos);
            continue;
        }
        if (src.compare(pos, kUnsigned.size(), kUnsigned) != 0) {
            ++pos;
            continue;
        }
        const bool leftOk = (pos == 0) || !isIdentChar(src[pos - 1]);
        const std::size_t unsignedEnd = pos + kUnsigned.size();
        const bool unsignedRightOk =
            (unsignedEnd >= src.size()) || !isIdentChar(src[unsignedEnd]);
        if (!leftOk || !unsignedRightOk) {
            ++pos;
            continue;
        }
        std::size_t intStart = unsignedEnd;
        while (intStart < src.size() &&
               (src[intStart] == ' ' || src[intStart] == '\t' ||
                src[intStart] == '\r')) {
            ++intStart;
        }
        if (intStart == unsignedEnd ||
            src.compare(intStart, kInt.size(), kInt) != 0) {
            pos = unsignedEnd;
            continue;
        }
        const std::size_t intEnd = intStart + kInt.size();
        const bool intRightOk =
            (intEnd >= src.size()) || !isIdentChar(src[intEnd]);
        if (!intRightOk) {
            pos = unsignedEnd;
            continue;
        }
        src.replace(pos, intEnd - pos, "uint");
        didReplace = true;
        pos += std::strlen("uint");
    }
    return didReplace;
}

struct GpuShader4ShadowWrapper {
    const char* legacyName;
    const char* helperName;
    const char* commonSource;
    const char* fragmentSource;
    bool coreLegacyWithoutGpuShader4 = false;
};

static const GpuShader4ShadowWrapper kGpuShader4ShadowWrappers[] = {
    {
        "shadow1D",
        "appgl_gpu_shader4_shadow1D",
        "vec4 appgl_gpu_shader4_shadow1D(sampler1DShadow s, vec3 p) {\n"
        "    return vec4(vec3(texture(s, p)), 1.0);\n"
        "}\n",
        "vec4 appgl_gpu_shader4_shadow1D(sampler1DShadow s, vec3 p, float bias) {\n"
        "    return vec4(vec3(texture(s, p, bias)), 1.0);\n"
        "}\n",
        true,
    },
    {
        "shadow2D",
        "appgl_gpu_shader4_shadow2D",
        "vec4 appgl_gpu_shader4_shadow2D(sampler2DShadow s, vec3 p) {\n"
        "    return vec4(vec3(texture(s, p)), 1.0);\n"
        "}\n",
        "vec4 appgl_gpu_shader4_shadow2D(sampler2DShadow s, vec3 p, float bias) {\n"
        "    return vec4(vec3(texture(s, p, bias)), 1.0);\n"
        "}\n",
        true,
    },
    {
        "shadowCube",
        "appgl_gpu_shader4_shadowCube",
        "vec4 appgl_gpu_shader4_shadowCube(samplerCubeShadow s, vec4 p) {\n"
        "    return vec4(texture(s, p));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow1DProj",
        "appgl_gpu_shader4_shadow1DProj",
        "vec4 appgl_gpu_shader4_shadow1DProj(sampler1DShadow s, vec4 p) {\n"
        "    return vec4(textureProjLod(s, p, 0.0));\n"
        "}\n",
        "vec4 appgl_gpu_shader4_shadow1DProj(sampler1DShadow s, vec4 p, float bias) {\n"
        "    return vec4(textureProj(s, p, bias));\n"
        "}\n",
    },
    {
        "shadow2DProj",
        "appgl_gpu_shader4_shadow2DProj",
        "vec4 appgl_gpu_shader4_shadow2DProj(sampler2DShadow s, vec4 p) {\n"
        "    return vec4(textureProjLod(s, p, 0.0));\n"
        "}\n",
        "vec4 appgl_gpu_shader4_shadow2DProj(sampler2DShadow s, vec4 p, float bias) {\n"
        "    return vec4(textureProj(s, p, bias));\n"
        "}\n",
    },
    {
        "shadow1DArray",
        "appgl_gpu_shader4_shadow1DArray",
        "vec4 appgl_gpu_shader4_shadow1DArray(sampler1DArrayShadow s, vec3 p) {\n"
        "    return vec4(vec3(texture(s, p)), 1.0);\n"
        "}\n",
        "vec4 appgl_gpu_shader4_shadow1DArray(sampler1DArrayShadow s, vec3 p, float bias) {\n"
        "    return vec4(vec3(texture(s, p, bias)), 1.0);\n"
        "}\n",
        true,
    },
    {
        "shadow2DArray",
        "appgl_gpu_shader4_shadow2DArray",
        "vec4 appgl_gpu_shader4_shadow2DArray(sampler2DArrayShadow s, vec4 p) {\n"
        "    return vec4(vec3(texture(s, p)), 1.0);\n"
        "}\n",
        nullptr,
        true,
    },
    {
        "shadow2DRect",
        "appgl_gpu_shader4_shadow2DRect",
        "vec4 appgl_gpu_shader4_shadow2DRect(sampler2DRectShadow s, vec3 p) {\n"
        "    return vec4(texture(s, p));\n"
        "}\n",
        nullptr,
        // ARB_texture_rectangle (not just EXT_gpu_shader4) adds this builtin
        // to GLSL 1.10/1.20, so it has to be wrapped on the plain legacy path
        // as well — see the sibling comment on `isLegacyDesktopTextureAlias`.
        true,
    },
    {
        "shadow2DRectProj",
        "appgl_gpu_shader4_shadow2DRectProj",
        "vec4 appgl_gpu_shader4_shadow2DRectProj(sampler2DRectShadow s, vec4 p) {\n"
        "    return vec4(textureProj(s, p));\n"
        "}\n",
        nullptr,
        true,
    },
    {
        "shadow1DLod",
        "appgl_gpu_shader4_shadow1DLod",
        "vec4 appgl_gpu_shader4_shadow1DLod(sampler1DShadow s, vec3 p, float lod) {\n"
        "    return vec4(textureLod(s, p, lod));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DLod",
        "appgl_gpu_shader4_shadow2DLod",
        "vec4 appgl_gpu_shader4_shadow2DLod(sampler2DShadow s, vec3 p, float lod) {\n"
        "    return vec4(textureLod(s, p, lod));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow1DProjLod",
        "appgl_gpu_shader4_shadow1DProjLod",
        "vec4 appgl_gpu_shader4_shadow1DProjLod(sampler1DShadow s, vec4 p, float lod) {\n"
        "    return vec4(textureProjLod(s, p, lod));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DProjLod",
        "appgl_gpu_shader4_shadow2DProjLod",
        "vec4 appgl_gpu_shader4_shadow2DProjLod(sampler2DShadow s, vec4 p, float lod) {\n"
        "    return vec4(textureProjLod(s, p, lod));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow1DArrayLod",
        "appgl_gpu_shader4_shadow1DArrayLod",
        "vec4 appgl_gpu_shader4_shadow1DArrayLod(sampler1DArrayShadow s, vec3 p, float lod) {\n"
        "    return vec4(textureLod(s, p, lod));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow1DGrad",
        "appgl_gpu_shader4_shadow1DGrad",
        "vec4 appgl_gpu_shader4_shadow1DGrad(sampler1DShadow s, vec3 p, float dPdx, float dPdy) {\n"
        "    return vec4(textureGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow1DProjGrad",
        "appgl_gpu_shader4_shadow1DProjGrad",
        "vec4 appgl_gpu_shader4_shadow1DProjGrad(sampler1DShadow s, vec4 p, float dPdx, float dPdy) {\n"
        "    return vec4(textureProjGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DGrad",
        "appgl_gpu_shader4_shadow2DGrad",
        "vec4 appgl_gpu_shader4_shadow2DGrad(sampler2DShadow s, vec3 p, vec2 dPdx, vec2 dPdy) {\n"
        "    return vec4(textureGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DProjGrad",
        "appgl_gpu_shader4_shadow2DProjGrad",
        "vec4 appgl_gpu_shader4_shadow2DProjGrad(sampler2DShadow s, vec4 p, vec2 dPdx, vec2 dPdy) {\n"
        "    return vec4(textureProjGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadowCubeGrad",
        "appgl_gpu_shader4_shadowCubeGrad",
        "vec4 appgl_gpu_shader4_shadowCubeGrad(samplerCubeShadow s, vec4 p, vec3 dPdx, vec3 dPdy) {\n"
        "    return vec4(textureGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow1DArrayGrad",
        "appgl_gpu_shader4_shadow1DArrayGrad",
        "vec4 appgl_gpu_shader4_shadow1DArrayGrad(sampler1DArrayShadow s, vec3 p, float dPdx, float dPdy) {\n"
        "    return vec4(textureGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DArrayGrad",
        "appgl_gpu_shader4_shadow2DArrayGrad",
        "vec4 appgl_gpu_shader4_shadow2DArrayGrad(sampler2DArrayShadow s, vec4 p, vec2 dPdx, vec2 dPdy) {\n"
        "    return vec4(textureGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DRectGrad",
        "appgl_gpu_shader4_shadow2DRectGrad",
        "vec4 appgl_gpu_shader4_shadow2DRectGrad(sampler2DRectShadow s, vec3 p, vec2 dPdx, vec2 dPdy) {\n"
        "    return vec4(textureGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
    {
        "shadow2DRectProjGrad",
        "appgl_gpu_shader4_shadow2DRectProjGrad",
        "vec4 appgl_gpu_shader4_shadow2DRectProjGrad(sampler2DRectShadow s, vec4 p, vec2 dPdx, vec2 dPdy) {\n"
        "    return vec4(textureProjGrad(s, p, dPdx, dPdy));\n"
        "}\n",
        nullptr,
    },
};

// GL_EXT_gpu_shader4's depth-comparison lookups with a texel offset. Their
// offset "must be a constant expression" (EXT_gpu_shader4, the offset
// versions of the texture lookup functions; GLSL 1.30 section 8.7 for the
// core lookups), and the parameter of a helper function is not one, so they
// are not wrapped in helpers: each use becomes a function-like macro that
// calls the core lookup with the use's own arguments, where the offset is
// still the shader's constant expression. The core lookups take the same
// arguments in the same order. The macro widens the comparison to the vec4
// the extension's functions return, as the initial DEPTH_TEXTURE_MODE,
// LUMINANCE, gives it: (r, r, r, 1). Without a level of detail or gradients
// the core lookup computes the level in a fragment stage and uses the base
// level in the others (GLSL 4.60 section 8.9), as the extension's functions
// do.
struct GpuShader4OffsetShadowForm {
    const char* legacyName;
    const char* coreName;
};

static const GpuShader4OffsetShadowForm kGpuShader4OffsetShadowForms[] = {
    {"shadow1DOffset", "textureOffset"},
    {"shadow2DOffset", "textureOffset"},
    {"shadow1DArrayOffset", "textureOffset"},
    {"shadow2DArrayOffset", "textureOffset"},
    {"shadow2DRectOffset", "textureOffset"},
    {"shadow1DProjOffset", "textureProjOffset"},
    {"shadow2DProjOffset", "textureProjOffset"},
    {"shadow2DRectProjOffset", "textureProjOffset"},
    {"shadow1DLodOffset", "textureLodOffset"},
    {"shadow2DLodOffset", "textureLodOffset"},
    {"shadow1DArrayLodOffset", "textureLodOffset"},
    {"shadow1DProjLodOffset", "textureProjLodOffset"},
    {"shadow2DProjLodOffset", "textureProjLodOffset"},
    {"shadow1DGradOffset", "textureGradOffset"},
    {"shadow2DGradOffset", "textureGradOffset"},
    {"shadow1DArrayGradOffset", "textureGradOffset"},
    {"shadow2DArrayGradOffset", "textureGradOffset"},
    {"shadow2DRectGradOffset", "textureGradOffset"},
    {"shadow1DProjGradOffset", "textureProjGradOffset"},
    {"shadow2DProjGradOffset", "textureProjGradOffset"},
    {"shadow2DRectProjGradOffset", "textureProjGradOffset"},
};

// The preprocessor directives of `masked` (comments and strings blanked), as
// [start, end) spans that include their continued lines.
std::vector<std::pair<std::size_t, std::size_t>> preprocessorDirectiveSpans(
    const std::string& masked) {
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    std::size_t pos = 0;
    while (pos < masked.size()) {
        std::size_t i = pos;
        while (i < masked.size() &&
               (masked[i] == ' ' || masked[i] == '\t' || masked[i] == '\r')) {
            ++i;
        }
        if (i < masked.size() && masked[i] == '#') {
            const std::size_t end = skipPreprocessorDirective(masked, pos);
            spans.emplace_back(pos, end);
            pos = end;
            continue;
        }
        const std::size_t eol = masked.find('\n', pos);
        if (eol == std::string::npos) {
            break;
        }
        pos = eol + 1;
    }
    return spans;
}

// The number of arguments the preprocessor sees in the parenthesised list
// that opens at `open`: commas at the list's own depth separate them, and
// only parentheses group (GLSL takes C++'s macro rules). It counts what the
// text holds before any expansion, so one argument may carry several (a
// macro whose body begins with a comma). 0 when the list is empty, does not
// close before `limit`, or holds a preprocessor directive.
std::size_t preprocessorArgumentCount(
    const std::string& masked,
    const std::vector<std::pair<std::size_t, std::size_t>>& directives,
    std::size_t open,
    std::size_t limit) {
    int depth = 0;
    std::size_t commas = 0;
    bool content = false;
    for (std::size_t i = open; i < limit; ++i) {
        const char c = masked[i];
        if (c == '(') {
            if (depth > 0) {
                content = true;
            }
            ++depth;
        } else if (c == ')') {
            if (--depth == 0) {
                for (const auto& span : directives) {
                    if (span.first > open && span.first < i) {
                        return 0;
                    }
                }
                return content ? commas + 1 : 0;
            }
            content = true;
        } else if (c == ',' && depth == 1) {
            ++commas;
        } else if (!std::isspace(static_cast<unsigned char>(c)) && c != '\\') {
            content = true;
        }
    }
    return 0;
}

// Renames each use of `legacyName` to appgl_gpu_shader4_<legacyName>_<n>, n
// being the count of arguments the preprocessor sees there, and returns the
// counts used. A use is a call, in code or inside a #define body that holds
// the whole argument list, or the whole body of an object-like macro whose
// every use is such a call with one count (`#define textureInst
// shadow2DOffset`, then `textureInst(tex, coord PARAMS)`). Any other use is
// left as it is, for the front end to refuse as before; so is every use when
// the source defines a macro of the function's name.
std::vector<std::size_t> renameGpuShader4OffsetShadowUses(
    std::string& src,
    std::string_view legacyName) {
    const std::string masked = maskCommentsAndStrings(src);
    const auto directives = preprocessorDirectiveSpans(masked);
    struct DefineParts {
        bool isDefine = false;
        std::size_t nameStart = 0;
        std::size_t nameEnd = 0;
        bool functionLike = false;
        std::size_t bodyStart = 0;
    };
    const auto defineParts = [&](const std::pair<std::size_t, std::size_t>& span) {
        DefineParts parts;
        std::size_t i = masked.find('#', span.first) + 1;
        while (i < span.second && (masked[i] == ' ' || masked[i] == '\t')) {
            ++i;
        }
        if (masked.compare(i, 6, "define") != 0 || i + 6 >= span.second ||
            (masked[i + 6] != ' ' && masked[i + 6] != '\t')) {
            return parts;
        }
        i += 6;
        while (i < span.second && (masked[i] == ' ' || masked[i] == '\t')) {
            ++i;
        }
        parts.nameStart = i;
        while (i < span.second && isIdentChar(masked[i])) {
            ++i;
        }
        parts.nameEnd = i;
        if (parts.nameEnd == parts.nameStart) {
            return parts;
        }
        parts.isDefine = true;
        if (i < span.second && masked[i] == '(') {
            parts.functionLike = true;
            const std::size_t close = masked.find(')', i);
            i = (close == std::string::npos || close >= span.second)
                ? span.second : close + 1;
        }
        parts.bodyStart = i;
        return parts;
    };
    const auto directiveAt = [&](std::size_t pos) -> int {
        for (std::size_t d = 0; d < directives.size(); ++d) {
            if (pos >= directives[d].first && pos < directives[d].second) {
                return static_cast<int>(d);
            }
        }
        return -1;
    };
    const auto nextNonBlank = [&](std::size_t pos, std::size_t limit) {
        while (pos < limit &&
               (std::isspace(static_cast<unsigned char>(masked[pos])) ||
                masked[pos] == '\\')) {
            ++pos;
        }
        return pos;
    };
    const auto identifierAt = [&](std::size_t pos, std::string_view name) {
        return masked.compare(pos, name.size(), name) == 0 &&
               (pos == 0 || !isIdentChar(masked[pos - 1])) &&
               (pos + name.size() >= masked.size() ||
                !isIdentChar(masked[pos + name.size()]));
    };
    // The count at a use of `name` that is a call, 0 when it is not one.
    const auto callCountAt = [&](std::size_t pos, std::string_view name) {
        const int d = directiveAt(pos);
        const std::size_t limit =
            d >= 0 ? directives[static_cast<std::size_t>(d)].second : masked.size();
        const std::size_t open = nextNonBlank(pos + name.size(), limit);
        if (open >= limit || masked[open] != '(') {
            return std::size_t{0};
        }
        return preprocessorArgumentCount(masked, directives, open, limit);
    };
    for (const auto& span : directives) {
        const DefineParts parts = defineParts(span);
        if (parts.isDefine &&
            masked.compare(parts.nameStart, parts.nameEnd - parts.nameStart,
                           legacyName) == 0 &&
            parts.nameEnd - parts.nameStart == legacyName.size()) {
            return {};
        }
    }
    // The single count of every use of the object-like macro `alias`, or 0.
    const auto aliasCount = [&](std::string_view alias, std::size_t definedAt) {
        std::size_t count = 0;
        std::size_t uses = 0;
        for (std::size_t pos = masked.find(alias); pos != std::string::npos;
             pos = masked.find(alias, pos + 1)) {
            if (!identifierAt(pos, alias) || pos == definedAt) {
                continue;
            }
            const int d = directiveAt(pos);
            if (d >= 0) {
                const DefineParts parts =
                    defineParts(directives[static_cast<std::size_t>(d)]);
                if (!parts.isDefine || pos < parts.bodyStart) {
                    return std::size_t{0};
                }
            }
            const std::size_t n = callCountAt(pos, alias);
            if (n == 0 || (count != 0 && n != count)) {
                return std::size_t{0};
            }
            count = n;
            ++uses;
        }
        return uses == 0 ? std::size_t{0} : count;
    };
    std::vector<std::pair<std::size_t, std::size_t>> renames;
    for (std::size_t pos = masked.find(legacyName); pos != std::string::npos;
         pos = masked.find(legacyName, pos + 1)) {
        if (!identifierAt(pos, legacyName)) {
            continue;
        }
        const int d = directiveAt(pos);
        std::size_t n = 0;
        if (d < 0) {
            n = callCountAt(pos, legacyName);
        } else {
            const auto& span = directives[static_cast<std::size_t>(d)];
            const DefineParts parts = defineParts(span);
            if (!parts.isDefine || pos < parts.bodyStart) {
                continue;
            }
            n = callCountAt(pos, legacyName);
            if (n == 0 && !parts.functionLike) {
                const std::size_t first = nextNonBlank(parts.bodyStart, span.second);
                const std::size_t rest =
                    nextNonBlank(pos + legacyName.size(), span.second);
                // The body is the function's name alone.
                if (first == pos && rest == span.second) {
                    n = aliasCount(std::string_view(masked).substr(
                                       parts.nameStart,
                                       parts.nameEnd - parts.nameStart),
                                   parts.nameStart);
                }
            }
        }
        if (n != 0) {
            renames.emplace_back(pos, n);
        }
    }
    std::vector<std::size_t> counts;
    for (auto it = renames.rbegin(); it != renames.rend(); ++it) {
        src.replace(it->first, legacyName.size(),
                    "appgl_gpu_shader4_" + std::string(legacyName) + "_" +
                        std::to_string(it->second));
        std::size_t at = 0;
        while (at < counts.size() && counts[at] < it->second) {
            ++at;
        }
        if (at == counts.size() || counts[at] != it->second) {
            counts.insert(counts.begin() +
                              static_cast<std::vector<std::size_t>::difference_type>(at),
                          it->second);
        }
    }
    return counts;
}

// The macro a use renamed above calls: the core lookup with the use's
// arguments, its comparison widened to a vec4.
std::string gpuShader4OffsetShadowMacro(const GpuShader4OffsetShadowForm& form,
                                        std::size_t count) {
    std::string parameters;
    for (std::size_t i = 1; i <= count; ++i) {
        parameters += (i > 1 ? ", a" : "a") + std::to_string(i);
    }
    return "#define appgl_gpu_shader4_" + std::string(form.legacyName) + "_" +
           std::to_string(count) + "(" + parameters + ") vec4(vec3(" +
           form.coreName + "(" + parameters + ")), 1.0)\n";
}

struct GpuShader4TextureAlias {
    const char* legacyName;
    const char* coreName;
};

static const GpuShader4TextureAlias kGpuShader4TextureAliases[] = {
    {"textureSize1D", "textureSize"},
    {"textureSize2D", "textureSize"},
    {"textureSize3D", "textureSize"},
    {"textureSizeCube", "textureSize"},
    {"textureSize1DArray", "textureSize"},
    {"textureSize2DArray", "textureSize"},
    {"textureSize2DRect", "textureSize"},
    {"textureSizeBuffer", "textureSize"},

    {"texelFetch1DArrayOffset", "texelFetchOffset"},
    {"texelFetch2DArrayOffset", "texelFetchOffset"},
    {"texelFetch2DRectOffset", "texelFetchOffset"},
    {"texelFetch1DOffset", "texelFetchOffset"},
    {"texelFetch2DOffset", "texelFetchOffset"},
    {"texelFetch3DOffset", "texelFetchOffset"},
    {"texelFetch1DArray", "texelFetch"},
    {"texelFetch2DArray", "texelFetch"},
    {"texelFetch2DRect", "texelFetch"},
    {"texelFetchBuffer", "texelFetch"},
    {"texelFetch1D", "texelFetch"},
    {"texelFetch2D", "texelFetch"},
    {"texelFetch3D", "texelFetch"},

    {"texture2DRectProjGradOffset", "textureProjGradOffset"},
    {"texture1DProjGradOffset", "textureProjGradOffset"},
    {"texture2DProjGradOffset", "textureProjGradOffset"},
    {"texture3DProjGradOffset", "textureProjGradOffset"},
    {"texture1DProjLodOffset", "textureProjLodOffset"},
    {"texture2DProjLodOffset", "textureProjLodOffset"},
    {"texture3DProjLodOffset", "textureProjLodOffset"},
    {"texture2DRectProjOffset", "textureProjOffset"},
    {"texture1DProjOffset", "textureProjOffset"},
    {"texture2DProjOffset", "textureProjOffset"},
    {"texture3DProjOffset", "textureProjOffset"},
    {"texture2DRectProjGrad", "textureProjGrad"},
    {"texture1DProjGrad", "textureProjGrad"},
    {"texture2DProjGrad", "textureProjGrad"},
    {"texture3DProjGrad", "textureProjGrad"},
    {"texture1DProjLod", "textureProjLod"},
    {"texture2DProjLod", "textureProjLod"},
    {"texture3DProjLod", "textureProjLod"},
    {"texture2DRectProj", "textureProj"},
    {"texture1DProj", "textureProj"},
    {"texture2DProj", "textureProj"},
    {"texture3DProj", "textureProj"},

    {"texture1DArrayGradOffset", "textureGradOffset"},
    {"texture2DArrayGradOffset", "textureGradOffset"},
    {"texture2DRectGradOffset", "textureGradOffset"},
    {"texture1DGradOffset", "textureGradOffset"},
    {"texture2DGradOffset", "textureGradOffset"},
    {"texture3DGradOffset", "textureGradOffset"},
    {"texture1DArrayLodOffset", "textureLodOffset"},
    {"texture2DArrayLodOffset", "textureLodOffset"},
    {"texture1DLodOffset", "textureLodOffset"},
    {"texture2DLodOffset", "textureLodOffset"},
    {"texture3DLodOffset", "textureLodOffset"},
    {"texture1DArrayOffset", "textureOffset"},
    {"texture2DArrayOffset", "textureOffset"},
    {"texture2DRectOffset", "textureOffset"},
    {"texture1DOffset", "textureOffset"},
    {"texture2DOffset", "textureOffset"},
    {"texture3DOffset", "textureOffset"},
    {"texture1DArrayGrad", "textureGrad"},
    {"texture2DArrayGrad", "textureGrad"},
    {"texture2DRectGrad", "textureGrad"},
    {"texture1DGrad", "textureGrad"},
    {"texture2DGrad", "textureGrad"},
    {"texture3DGrad", "textureGrad"},
    {"textureCubeGrad", "textureGrad"},
    {"texture1DArrayLod", "textureLod"},
    {"texture2DArrayLod", "textureLod"},
    {"texture1DLod", "textureLod"},
    {"texture2DLod", "textureLod"},
    {"texture3DLod", "textureLod"},
    {"textureCubeLod", "textureLod"},
    {"texture1DArray", "texture"},
    {"texture2DArray", "texture"},
    {"texture2DRect", "texture"},
    {"texture1D", "texture"},
    {"texture2D", "texture"},
    {"texture3D", "texture"},
    {"textureCube", "texture"},
};

// GL_ARB_shader_texture_lod: the ARB-suffixed gradient entry points are the
// core textureGrad / textureProjGrad family (the plain *Lod names the extension
// makes fragment-legal already reach textureLod through the legacy alias path).
// glslang declares this family only when it is not targeting SPIR-V, so the
// rewriter maps the names the way it maps GL_EXT_gpu_shader4's legacy names;
// applied only under the extension's directive.
static const GpuShader4TextureAlias kShaderTextureLodAliases[] = {
    {"texture1DGradARB", "textureGrad"},
    {"texture1DProjGradARB", "textureProjGrad"},
    {"texture2DGradARB", "textureGrad"},
    {"texture2DProjGradARB", "textureProjGrad"},
    {"texture3DGradARB", "textureGrad"},
    {"texture3DProjGradARB", "textureProjGrad"},
    {"textureCubeGradARB", "textureGrad"},
    {"texture2DRectGradARB", "textureGrad"},
    {"texture2DRectProjGradARB", "textureProjGrad"},
};

// The shadow forms -- the plain shadow*Lod names the extension admits in
// fragment shaders and the shadow*GradARB names -- return vec4 where the core
// functions return float; helpers restore that shape, and the translator
// widens the comparison per GL_DEPTH_TEXTURE_MODE when it sees the wrapper.
static const GpuShader4ShadowWrapper kShaderTextureLodShadowWrappers[] = {
    {
        "shadow1DLod",
        "appgl_tex_lod_shadow1DLod",
        "vec4 appgl_tex_lod_shadow1DLod(sampler1DShadow s, vec3 p, float lod) {\n"
        "    return vec4(vec3(textureLod(s, p, lod)), 1.0);\n"
        "}\n",
        nullptr,
        true,
    },
    {
        "shadow1DProjLod",
        "appgl_tex_lod_shadow1DProjLod",
        "vec4 appgl_tex_lod_shadow1DProjLod(sampler1DShadow s, vec4 p, float lod) {\n"
        "    return vec4(vec3(textureProjLod(s, p, lod)), 1.0);\n"
        "}\n",
        nullptr,
        true,
    },
    {
        "shadow2DLod",
        "appgl_tex_lod_shadow2DLod",
        "vec4 appgl_tex_lod_shadow2DLod(sampler2DShadow s, vec3 p, float lod) {\n"
        "    return vec4(vec3(textureLod(s, p, lod)), 1.0);\n"
        "}\n",
        nullptr,
        true,
    },
    {
        "shadow2DProjLod",
        "appgl_tex_lod_shadow2DProjLod",
        "vec4 appgl_tex_lod_shadow2DProjLod(sampler2DShadow s, vec4 p, float lod) {\n"
        "    return vec4(vec3(textureProjLod(s, p, lod)), 1.0);\n"
        "}\n",
        nullptr,
        true,
    },
    {
        "shadow1DGradARB",
        "appgl_tex_lod_shadow1DGradARB",
        "vec4 appgl_tex_lod_shadow1DGradARB(sampler1DShadow s, vec3 p, float dx, float dy) {\n"
        "    return vec4(vec3(textureGrad(s, p, dx, dy)), 1.0);\n"
        "}\n",
        nullptr,
        false,
    },
    {
        "shadow1DProjGradARB",
        "appgl_tex_lod_shadow1DProjGradARB",
        "vec4 appgl_tex_lod_shadow1DProjGradARB(sampler1DShadow s, vec4 p, float dx, float dy) {\n"
        "    return vec4(vec3(textureProjGrad(s, p, dx, dy)), 1.0);\n"
        "}\n",
        nullptr,
        false,
    },
    {
        "shadow2DGradARB",
        "appgl_tex_lod_shadow2DGradARB",
        "vec4 appgl_tex_lod_shadow2DGradARB(sampler2DShadow s, vec3 p, vec2 dx, vec2 dy) {\n"
        "    return vec4(vec3(textureGrad(s, p, dx, dy)), 1.0);\n"
        "}\n",
        nullptr,
        false,
    },
    {
        "shadow2DProjGradARB",
        "appgl_tex_lod_shadow2DProjGradARB",
        "vec4 appgl_tex_lod_shadow2DProjGradARB(sampler2DShadow s, vec4 p, vec2 dx, vec2 dy) {\n"
        "    return vec4(vec3(textureProjGrad(s, p, dx, dy)), 1.0);\n"
        "}\n",
        nullptr,
        false,
    },
    {
        "shadow2DRectGradARB",
        "appgl_tex_lod_shadow2DRectGradARB",
        "vec4 appgl_tex_lod_shadow2DRectGradARB(sampler2DRectShadow s, vec3 p, vec2 dx, vec2 dy) {\n"
        "    return vec4(vec3(textureGrad(s, p, dx, dy)), 1.0);\n"
        "}\n",
        nullptr,
        false,
    },
    {
        "shadow2DRectProjGradARB",
        "appgl_tex_lod_shadow2DRectProjGradARB",
        "vec4 appgl_tex_lod_shadow2DRectProjGradARB(sampler2DRectShadow s, vec4 p, vec2 dx, vec2 dy) {\n"
        "    return vec4(vec3(textureProjGrad(s, p, dx, dy)), 1.0);\n"
        "}\n",
        nullptr,
        false,
    },
};

// The legacy lookups GL_ARB_texture_rectangle and GL_EXT_texture_array add to
// the language (each extension's additions to section 8.7), with the extension
// that declares each. The rewrite's legacy view renames every legacy lookup; a
// later source -- a geometry shader is GLSL 1.50 at least -- calls these by
// enabling the extension, so they are renamed while it is enabled. (The other
// shadow forms of the two extensions are wrapped in every source already.)
enum class LookupExtension { TextureRectangle, TextureArray };

struct ExtensionLookupFunction {
    const char* name;
    LookupExtension extension;
};

static const ExtensionLookupFunction kExtensionLookupFunctions[] = {
    {"texture2DRect", LookupExtension::TextureRectangle},
    {"texture2DRectProj", LookupExtension::TextureRectangle},
    {"texture1DArray", LookupExtension::TextureArray},
    {"texture1DArrayLod", LookupExtension::TextureArray},
    {"texture2DArray", LookupExtension::TextureArray},
    {"texture2DArrayLod", LookupExtension::TextureArray},
    {"shadow1DArrayLod", LookupExtension::TextureArray},
};

// Which legacy lookups the rewrite renames in one source.
struct LegacyLookupScope {
    // A compatibility profile, a version the rewrite promotes, or no #version.
    bool legacyView = false;
    bool textureRectangle = false;
    bool textureArray = false;

    bool extensionFunctionEnabled(std::string_view name) const {
        for (const auto& function : kExtensionLookupFunctions) {
            if (name == function.name) {
                return function.extension == LookupExtension::TextureRectangle
                           ? textureRectangle
                           : textureArray;
            }
        }
        return false;
    }

    bool renames(std::string_view name) const {
        return legacyView || extensionFunctionEnabled(name);
    }
};

bool startsWith(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() &&
           text.substr(0, prefix.size()) == prefix;
}

// A legacy lookup is renamed to its core function. A shader may give that core
// name a meaning of its own -- `uniform sampler2D texture;` is legal GLSL 1.10,
// which has no function of that name, and a declared name hides the built-in
// function at the version the front end compiles -- and the renamed call would
// then reach the shader's declaration. Such a call is renamed instead to a
// forwarding function defined ahead of the shader's own declarations, where the
// core name still means the built-in. The signatures are the legacy function's
// (GLSL 1.20 section 8.7, GL_ARB_texture_rectangle, GL_EXT_texture_array);
// GL_EXT_gpu_shader4 adds the integer-sampler overloads of every non-shadow
// lookup, and a bias argument is accepted in fragment shaders only.
enum class LookupTail { None, Bias, Lod };

struct LegacyLookupForwarder {
    const char* legacyName;
    const char* coreName;
    const char* samplerSuffix;  // sampler<suffix>, isampler<suffix>, ...
    const char* coord;
    const char* projCoord;      // the other coordinate of a Proj form
    LookupTail tail;
};

static const LegacyLookupForwarder kLegacyLookupForwarders[] = {
    {"texture1D", "texture", "1D", "float", nullptr, LookupTail::Bias},
    {"texture1DProj", "textureProj", "1D", "vec2", "vec4", LookupTail::Bias},
    {"texture1DLod", "textureLod", "1D", "float", nullptr, LookupTail::Lod},
    {"texture1DProjLod", "textureProjLod", "1D", "vec2", "vec4", LookupTail::Lod},
    {"texture2D", "texture", "2D", "vec2", nullptr, LookupTail::Bias},
    {"texture2DProj", "textureProj", "2D", "vec3", "vec4", LookupTail::Bias},
    {"texture2DLod", "textureLod", "2D", "vec2", nullptr, LookupTail::Lod},
    {"texture2DProjLod", "textureProjLod", "2D", "vec3", "vec4", LookupTail::Lod},
    {"texture3D", "texture", "3D", "vec3", nullptr, LookupTail::Bias},
    {"texture3DProj", "textureProj", "3D", "vec4", nullptr, LookupTail::Bias},
    {"texture3DLod", "textureLod", "3D", "vec3", nullptr, LookupTail::Lod},
    {"texture3DProjLod", "textureProjLod", "3D", "vec4", nullptr, LookupTail::Lod},
    {"textureCube", "texture", "Cube", "vec3", nullptr, LookupTail::Bias},
    {"textureCubeLod", "textureLod", "Cube", "vec3", nullptr, LookupTail::Lod},
    {"texture2DRect", "texture", "2DRect", "vec2", nullptr, LookupTail::None},
    {"texture2DRectProj", "textureProj", "2DRect", "vec3", "vec4", LookupTail::None},
    {"texture1DArray", "texture", "1DArray", "vec2", nullptr, LookupTail::Bias},
    {"texture1DArrayLod", "textureLod", "1DArray", "vec2", nullptr, LookupTail::Lod},
    {"texture2DArray", "texture", "2DArray", "vec3", nullptr, LookupTail::Bias},
    {"texture2DArrayLod", "textureLod", "2DArray", "vec3", nullptr, LookupTail::Lod},
};

std::string legacyLookupForwarderName(std::string_view legacyName) {
    return std::string("appgl_legacy_").append(legacyName);
}

void appendLegacyLookupForwarder(std::string& out,
                                 const LegacyLookupForwarder& forwarder,
                                 bool fragment,
                                 bool integerSamplers) {
    static const char* const kSamplerPrefixes[] = {"", "i", "u"};
    static const char* const kResultTypes[] = {"vec4", "ivec4", "uvec4"};
    const std::string name = legacyLookupForwarderName(forwarder.legacyName);
    const int variants = integerSamplers ? 3 : 1;
    for (int variant = 0; variant < variants; ++variant) {
        for (const char* coord : {forwarder.coord, forwarder.projCoord}) {
            if (coord == nullptr) {
                continue;
            }
            const std::string head =
                std::string(kResultTypes[variant]) + " " + name + "(" +
                kSamplerPrefixes[variant] + "sampler" + forwarder.samplerSuffix +
                " s, " + coord + " p";
            if (forwarder.tail == LookupTail::Lod) {
                out += head + ", float lod) { return " + forwarder.coreName +
                       "(s, p, lod); }\n";
                continue;
            }
            out += head + ") { return " + forwarder.coreName + "(s, p); }\n";
            if (forwarder.tail == LookupTail::Bias && fragment) {
                out += head + ", float bias) { return " + forwarder.coreName +
                       "(s, p, bias); }\n";
            }
        }
    }
}

// True when the shader's own text gives `name` a meaning: a variable,
// parameter, struct, block or member name (a use that is neither a call nor a
// member selection), a function it declares or defines (a type name before
// `name(`), or an object-like macro. A call of the built-in function is no
// declaration. Neither is a function-like macro: its common form, `#define
// texture(s, c) texture2D(s, c)`, maps the name onto itself once texture2D is
// renamed in its body.
bool sourceDeclaresName(const std::string& source, std::string_view name) {
    const std::string masked = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while (pos < masked.size()) {
        if (isPreprocessorDirectiveLine(masked, pos)) {
            const std::size_t end = skipPreprocessorDirective(masked, pos);
            std::size_t p = masked.find('#', pos);
            if (p != std::string::npos && p < end) {
                ++p;
                while (p < end && (masked[p] == ' ' || masked[p] == '\t')) {
                    ++p;
                }
                if (masked.compare(p, 6, "define") == 0) {
                    p += 6;
                    const std::size_t blanks = p;
                    while (p < end && (masked[p] == ' ' || masked[p] == '\t')) {
                        ++p;
                    }
                    const std::size_t after = p + name.size();
                    if (p > blanks && after <= end &&
                        masked.compare(p, name.size(), name) == 0 &&
                        (after >= masked.size() ||
                         (!isIdentChar(masked[after]) && masked[after] != '('))) {
                        return true;
                    }
                }
            }
            pos = end;
            continue;
        }
        if (masked.compare(pos, name.size(), name) != 0 ||
            (pos > 0 && isIdentChar(masked[pos - 1]))) {
            ++pos;
            continue;
        }
        const std::size_t after = pos + name.size();
        if (after < masked.size() && isIdentChar(masked[after])) {
            ++pos;
            continue;
        }
        std::size_t before = pos;
        while (before > 0 &&
               std::isspace(static_cast<unsigned char>(masked[before - 1]))) {
            --before;
        }
        std::size_t next = after;
        while (next < masked.size() &&
               std::isspace(static_cast<unsigned char>(masked[next]))) {
            ++next;
        }
        const bool memberSelection = before > 0 && masked[before - 1] == '.';
        if (!memberSelection) {
            if (next >= masked.size() || masked[next] != '(') {
                return true;
            }
            std::size_t wordStart = before;
            while (wordStart > 0 && isIdentChar(masked[wordStart - 1])) {
                --wordStart;
            }
            if (wordStart < before) {
                const std::string_view word(masked.data() + wordStart,
                                            before - wordStart);
                if (!std::isdigit(static_cast<unsigned char>(word.front())) &&
                    word != "return" && word != "else" && word != "do" &&
                    word != "case") {
                    return true;
                }
            }
        }
        pos = after;
    }
    return false;
}

// This list is exactly the set of legacy texture builtins whose spelling
// collides with a glslang *type* keyword once the front end is driven with
// Vulkan client semantics, which is how we drive it
// (`ShaderTranslator.cpp:7489` sets `EShClientVulkan`). In that mode
// `Scan.cpp:1757-1763` promotes TEXTURE1D / TEXTURE2DRECT / TEXTURE1DARRAY
// (and `:1621-1632` TEXTURE2D / TEXTURECUBE / TEXTURE2DARRAY / TEXTURE3D)
// from identifiers to separate-image type keywords, while
// `Initialize.cpp:1780-1827` withholds the matching legacy *functions*
// because they sit behind `if (spvVersion.spv == 0)`. A legacy call such as
// `texture2DRect(tex, uv)` therefore parses as a constructor for an opaque
// image type, and glslang reports
// "'sampler/image' : cannot construct this type".
// `texture2D`/`textureCube` are renamed by the section-4 source rewrite
// below; every other colliding spelling has to be renamed here.
bool isLegacyDesktopTextureAlias(std::string_view legacyName) {
    // The BARE spellings `texture2D` / `textureCube` keep going through the
    // section-4 `legacy.rewroteTexture2D` / `legacy.rewroteTextureCube`
    // rename — leaving them out here preserves that division of labour.
    // Every LONGER spelling built on the same stem (`texture2DLod`,
    // `texture2DProj`, `textureCubeLod`, ...) is a *distinct* identifier,
    // so the whole-identifier rename never sees it and it reached glslang
    // untouched: `spec@!opengl 2.0@fragment-and-vertex-texturing` failed
    // with "'texture2DLod' : no matching overloaded function found".
    if (legacyName == "texture2D" || legacyName == "textureCube") {
        return false;
    }
    return startsWith(legacyName, "texture1DArray") ||
           startsWith(legacyName, "texture2DArray") ||
           startsWith(legacyName, "texture2DRect") ||
           startsWith(legacyName, "texture1D") ||
           startsWith(legacyName, "texture2D") ||
           startsWith(legacyName, "texture3D") ||
           startsWith(legacyName, "textureCube");
}

bool replaceLegacyDesktopTextureCalls(std::string& src,
                                      const LegacyLookupScope& scope) {
    bool didReplace = false;
    for (const auto& alias : kGpuShader4TextureAliases) {
        if (!isLegacyDesktopTextureAlias(alias.legacyName) ||
            !scope.renames(alias.legacyName) ||
            !containsIdentifier(src, alias.legacyName)) {
            continue;
        }
        didReplace =
            replaceCodeFunctionIdentifier(src, alias.legacyName, alias.coreName) ||
            didReplace;
    }
    return didReplace;
}

const char* legacyTextureAliasCoreName(std::string_view legacyName) {
    for (const auto& alias : kGpuShader4TextureAliases) {
        if (legacyName == alias.legacyName) {
            return alias.coreName;
        }
    }
    return nullptr;
}

bool rewriteLegacyTextureAliasMacros(std::string& src,
                                     const LegacyLookupScope& scope) {
    bool didRewrite = false;
    std::size_t lineStart = 0;
    while (lineStart < src.size()) {
        std::size_t lineEnd = src.find('\n', lineStart);
        if (lineEnd == std::string::npos) {
            lineEnd = src.size();
        }
        std::size_t contentEnd = lineEnd;
        if (contentEnd > lineStart && src[contentEnd - 1] == '\r') {
            --contentEnd;
        }

        std::size_t p = lineStart;
        while (p < contentEnd && (src[p] == ' ' || src[p] == '\t')) {
            ++p;
        }
        if (p >= contentEnd || src.compare(p, 7, "#define") != 0) {
            if (lineEnd == src.size()) break;
            lineStart = lineEnd + 1;
            continue;
        }
        p += 7;
        if (p >= contentEnd || (src[p] != ' ' && src[p] != '\t')) {
            if (lineEnd == src.size()) break;
            lineStart = lineEnd + 1;
            continue;
        }
        while (p < contentEnd && (src[p] == ' ' || src[p] == '\t')) {
            ++p;
        }

        const std::size_t nameStart = p;
        while (p < contentEnd && isIdentChar(src[p])) {
            ++p;
        }
        if (p == nameStart ||
            p >= contentEnd ||
            (src[p] != ' ' && src[p] != '\t')) {
            if (lineEnd == src.size()) break;
            lineStart = lineEnd + 1;
            continue;
        }
        while (p < contentEnd && (src[p] == ' ' || src[p] == '\t')) {
            ++p;
        }

        const std::size_t valueStart = p;
        while (p < contentEnd && isIdentChar(src[p])) {
            ++p;
        }
        if (p == valueStart) {
            if (lineEnd == src.size()) break;
            lineStart = lineEnd + 1;
            continue;
        }
        const std::size_t valueEnd = p;
        while (p < contentEnd && (src[p] == ' ' || src[p] == '\t')) {
            ++p;
        }
        if (p != contentEnd) {
            if (lineEnd == src.size()) break;
            lineStart = lineEnd + 1;
            continue;
        }

        const std::string_view value(src.data() + valueStart,
                                     valueEnd - valueStart);
        // The legacy view renames any legacy name; elsewhere only an enabled
        // extension's own lookup.
        const char* coreName =
            (scope.legacyView || scope.extensionFunctionEnabled(value))
                ? legacyTextureAliasCoreName(value)
                : nullptr;
        if (!coreName) {
            if (lineEnd == src.size()) break;
            lineStart = lineEnd + 1;
            continue;
        }
        const std::string replacement = coreName;

        const std::size_t oldLen = valueEnd - valueStart;
        const std::size_t newLen = replacement.size();
        src.replace(valueStart, oldLen, replacement);
        didRewrite = true;
        if (newLen >= oldLen) {
            lineEnd += (newLen - oldLen);
        } else {
            lineEnd -= (oldLen - newLen);
        }
        if (lineEnd == src.size()) break;
        lineStart = lineEnd + 1;
    }
    return didRewrite;
}

// Replace every literal occurrence of `from` with `to`. Used for
// dotted field-access rewrites (`gl_Fog.color` → `appgl_FogColor`)
// where the leading and trailing boundaries are already partly
// non-identifier characters and a straight substring match is
// unambiguous.
void replaceLiteral(std::string& src,
                    std::string_view from,
                    std::string_view to) {
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = src.find(from, pos);
        if (found == std::string::npos) {
            return;
        }
        src.replace(found, from.size(), to);
        pos = found + to.size();
    }
}

bool rewriteFogFragCoordInputAccess(std::string& src) {
    bool didReplace = false;
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = src.find("gl_in", pos);
        if (found == std::string::npos) {
            return didReplace;
        }
        const bool leftOk = (found == 0) || !isIdentChar(src[found - 1]);
        const std::size_t nameEnd = found + 5;
        const bool rightOk =
            (nameEnd >= src.size()) || !isIdentChar(src[nameEnd]);
        if (!leftOk || !rightOk) {
            pos = found + 1;
            continue;
        }

        std::size_t p = nameEnd;
        while (p < src.size() &&
               std::isspace(static_cast<unsigned char>(src[p]))) {
            ++p;
        }
        if (p >= src.size() || src[p] != '[') {
            pos = nameEnd;
            continue;
        }
        const std::size_t bracketStart = p;
        int depth = 0;
        while (p < src.size()) {
            if (src[p] == '[') {
                ++depth;
            } else if (src[p] == ']') {
                --depth;
                if (depth == 0) {
                    ++p;
                    break;
                }
            }
            ++p;
        }
        if (depth != 0) {
            pos = nameEnd;
            continue;
        }
        const std::size_t bracketEnd = p;
        while (p < src.size() &&
               std::isspace(static_cast<unsigned char>(src[p]))) {
            ++p;
        }
        if (p >= src.size() || src[p] != '.') {
            pos = bracketEnd;
            continue;
        }
        ++p;
        while (p < src.size() &&
               std::isspace(static_cast<unsigned char>(src[p]))) {
            ++p;
        }
        constexpr std::string_view kFogFragCoord = "gl_FogFragCoord";
        if (p + kFogFragCoord.size() > src.size() ||
            src.compare(p, kFogFragCoord.size(), kFogFragCoord) != 0) {
            pos = p;
            continue;
        }
        const std::size_t coordEnd = p + kFogFragCoord.size();
        if (coordEnd < src.size() && isIdentChar(src[coordEnd])) {
            pos = coordEnd;
            continue;
        }

        std::string replacement = "appgl_FogFragCoordIn";
        replacement.append(src, bracketStart, bracketEnd - bracketStart);
        src.replace(found, coordEnd - found, replacement);
        pos = found + replacement.size();
        didReplace = true;
    }
}

bool containsFogFragCoordInputAccess(std::string_view src) {
    std::string scratch(src);
    return rewriteFogFragCoordInputAccess(scratch);
}

// Locate the first `#version` directive and the index just past its
// terminating newline. Returns string::npos on failure.
//
// `outVersionStart` (when non-null) receives the offset of the `#`
// character. The caller uses this to scan the version line for the
// `compatibility` token and/or the `100/110/120/130` number for the
// fw¹⁹ version-floor upgrade.
std::size_t findVersionLineEnd(const std::string& source,
                               std::size_t* outVersionStart) {
    // The directive, not a mention of it inside a comment (e.g. "... depend
    // on #version 120 */"): search the comment-masked copy for a #version
    // that starts its line.
    const std::string masked = maskGlslComments(source);
    std::size_t pos = 0;
    for (;;) {
        pos = masked.find("#version", pos);
        if (pos == std::string::npos) {
            return std::string::npos;
        }
        std::size_t lineStart = pos;
        while (lineStart > 0 &&
               (masked[lineStart - 1] == ' ' || masked[lineStart - 1] == '\t')) {
            --lineStart;
        }
        if (lineStart == 0 || masked[lineStart - 1] == '\n' ||
            masked[lineStart - 1] == '\r') {
            break;
        }
        pos += 8;
    }
    if (outVersionStart != nullptr) {
        *outVersionStart = pos;
    }
    std::size_t eol = source.find('\n', pos);
    if (eol == std::string::npos) {
        eol = source.size();
    }
    return eol;
}

// Parse the numeric version token inside a `#version NNN [profile]`
// line. Returns the integer version (e.g. 120, 150) on success, or -1
// if no numeric token follows `#version`. Used by the fw¹⁹ version-
// floor upgrade path to decide whether a source needs bumping.
int parseVersionNumber(std::string_view versionLine) {
    const std::size_t kw = versionLine.find("#version");
    if (kw == std::string_view::npos) {
        return -1;
    }
    std::size_t i = kw + 8;  // length of "#version"
    while (i < versionLine.size() && std::isspace(static_cast<unsigned char>(versionLine[i]))) {
        ++i;
    }
    if (i >= versionLine.size() || !std::isdigit(static_cast<unsigned char>(versionLine[i]))) {
        return -1;
    }
    int value = 0;
    while (i < versionLine.size() && std::isdigit(static_cast<unsigned char>(versionLine[i]))) {
        value = value * 10 + (versionLine[i] - '0');
        ++i;
    }
    return value;
}

// R1.0-b item #15 — `__VERSION__` fidelity across a `#version` promotion.
//
// GLSL 4.60 §3.3: "__VERSION__ will substitute a decimal integer
// reflecting the version number of the OpenGL Shading Language", and the
// version in question is the one the shader itself declares: "The
// language version a shader is written to is specified by `#version
// number profile_opt` where number must be a version of the language,
// following the same convention as __VERSION__ above." The same section
// makes the binding normative for compilation: "Shader compile-time
// errors must still be given strictly based on the version declared (or
// defaulted to) within each shader."
//
// This rewriter promotes several sources to a higher `#version` so
// glslang's Vulkan front-end accepts them (the pre-140 floor upgrade to
// `#version 330 core`, the 420 line-continuation floor, the stripped-ARB
// 430/460 upgrades). glslang reports `__VERSION__` as the version it
// PARSED —
//   third_party/glslang/glslang/MachineIndependent/preprocessor/Pp.cpp:1248
//     case PpAtomVersionMacro: ppToken->ival = parseContext.version;
// — and that case is handled in MacroExpand BEFORE any user macro lookup,
// so a shader cannot restore the value with `#define` / `#undef` either.
// glslang's `setOverrideVersion` is no escape: ShaderLang.cpp:898-899
// assigns the override straight into the same `version` field the macro
// reads. Substituting the declared number back into the macro's ordinary
// references is therefore the only repair available above glslang, and it
// belongs beside the promotion that created the discrepancy.
//
// Occurrences that NAME the macro rather than READ it are left alone;
// substituting there would turn a legal directive into a syntax error:
//   - the operand of `defined` / `defined(...)`
//   - the NAME operand of `#define` / `#undef` / `#ifdef` / `#ifndef`
// Only the name is off limits on a `#define` line: a `#define V
// __VERSION__` BODY reads the macro, so it must still be substituted or
// the promoted number reaches the conditional through the alias.
bool substituteDeclaredVersionMacro(std::string& src, int declaredVersion) {
    static constexpr std::string_view kMacro = "__VERSION__";
    const std::string replacement = std::to_string(declaredVersion);
    bool didReplace = false;
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = src.find(kMacro, pos);
        if (found == std::string::npos) {
            break;
        }
        const std::size_t end = found + kMacro.size();
        const bool leftOk = (found == 0) || !isIdentChar(src[found - 1]);
        const bool rightOk = (end >= src.size()) || !isIdentChar(src[end]);
        if (!leftOk || !rightOk) {
            pos = found + 1;
            continue;
        }

        std::size_t bol = 0;
        if (found > 0) {
            const std::size_t nl = src.rfind('\n', found - 1);
            bol = (nl == std::string::npos) ? 0 : nl + 1;
        }

        bool skip = false;
        // `#define NAME` / `#undef NAME` / `#ifdef NAME` / `#ifndef NAME`
        // — only the NAME token itself.
        std::size_t d = bol;
        while (d < found && (src[d] == ' ' || src[d] == '\t')) {
            ++d;
        }
        if (d < found && src[d] == '#') {
            ++d;
            while (d < found && (src[d] == ' ' || src[d] == '\t')) {
                ++d;
            }
            std::size_t kwEnd = d;
            while (kwEnd < found && isIdentChar(src[kwEnd])) {
                ++kwEnd;
            }
            const std::string_view keyword(src.data() + d, kwEnd - d);
            if (keyword == "define" || keyword == "undef" ||
                keyword == "ifdef" || keyword == "ifndef") {
                std::size_t nameStart = kwEnd;
                while (nameStart < found &&
                       (src[nameStart] == ' ' || src[nameStart] == '\t')) {
                    ++nameStart;
                }
                if (nameStart == found) {
                    skip = true;
                }
            }
        }
        if (!skip) {
            // `defined __VERSION__` / `defined ( __VERSION__ )`
            std::size_t b = found;
            while (b > bol && (src[b - 1] == ' ' || src[b - 1] == '\t')) {
                --b;
            }
            if (b > bol && src[b - 1] == '(') {
                --b;
                while (b > bol && (src[b - 1] == ' ' || src[b - 1] == '\t')) {
                    --b;
                }
            }
            const std::size_t wordEnd = b;
            while (b > bol && isIdentChar(src[b - 1])) {
                --b;
            }
            if (std::string_view(src.data() + b, wordEnd - b) == "defined") {
                skip = true;
            }
        }
        if (skip) {
            pos = end;
            continue;
        }

        src.replace(found, kMacro.size(), replacement);
        pos = found + replacement.size();
        didReplace = true;
    }
    return didReplace;
}

// A source without #version uses desktop GLSL 1.10 semantics. Explicit
// compatibility profiles and pre-1.50 desktop versions likewise expose the
// fixed-function builtin surface. Core-profile sources must never acquire a
// synthetic ftransform definition merely because that token appears in user
// code.
bool usesLegacyCompatProfile(const std::string& source) {
    std::size_t versionStart = std::string::npos;
    const std::size_t versionEol =
        findVersionLineEnd(source, &versionStart);
    if (versionEol == std::string::npos) {
        return true;
    }

    const std::string_view versionLine(
        source.data() + versionStart, versionEol - versionStart);
    if (containsIdentifier(versionLine, "compatibility")) {
        return true;
    }
    if (containsIdentifier(versionLine, "core")) {
        return false;
    }
    const int versionNumber = parseVersionNumber(versionLine);
    return versionNumber > 0 && versionNumber < 150;
}

bool parseExtensionDirective(std::string_view line,
                             std::string_view& extension,
                             std::string_view& behavior) {
    line = trimAscii(line);
    if (line.empty() || line.front() != '#') {
        return false;
    }
    std::size_t pos = 1;
    while (pos < line.size() &&
           std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    const std::size_t directiveStart = pos;
    while (pos < line.size() && isIdentChar(line[pos])) {
        ++pos;
    }
    if (line.substr(directiveStart, pos - directiveStart) != "extension") {
        return false;
    }
    while (pos < line.size() &&
           std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    const std::size_t extensionStart = pos;
    while (pos < line.size() && isIdentChar(line[pos])) {
        ++pos;
    }
    if (extensionStart == pos) {
        return false;
    }
    extension = line.substr(extensionStart, pos - extensionStart);
    while (pos < line.size() &&
           std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    if (pos >= line.size() || line[pos] != ':') {
        return false;
    }
    ++pos;
    while (pos < line.size() &&
           std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    const std::size_t behaviorStart = pos;
    while (pos < line.size() && isIdentChar(line[pos])) {
        ++pos;
    }
    if (behaviorStart == pos) {
        return false;
    }
    behavior = line.substr(behaviorStart, pos - behaviorStart);
    return trimAscii(line.substr(pos)).empty();
}

bool effectiveArbCompatibilityEnabled(const std::string& source) {
    // Ordered extension-state evaluation. A later disable wins, and
    // `#extension all : disable` clears the state just like the frontend.
    const std::string masked = maskCommentsAndStrings(source);
    bool enabled = false;
    std::size_t lineStart = 0;
    while (lineStart < masked.size()) {
        const std::size_t newline = masked.find('\n', lineStart);
        const std::size_t lineEnd =
            newline == std::string::npos ? masked.size() : newline;
        std::string_view extension;
        std::string_view behavior;
        if (parseExtensionDirective(
                std::string_view(masked).substr(
                    lineStart, lineEnd - lineStart),
                extension, behavior)) {
            if (extension == "all" && behavior == "disable") {
                enabled = false;
            } else if (extension == "GL_ARB_compatibility") {
                enabled = behavior == "enable" || behavior == "require" ||
                          behavior == "warn";
            }
        }
        if (newline == std::string::npos) break;
        lineStart = newline + 1;
    }
    return enabled;
}

// The state an extension is left in by the source's #extension directives,
// read as effectiveArbCompatibilityEnabled above reads GL_ARB_compatibility:
// in order, enable, require and warn turn it on, disable turns it off, and
// `all : disable` turns every extension off (GLSL 1.10 section 3.3).
// Directives in comments and strings do not count. `enabledByDefault` is the
// state before the first directive.
bool effectiveExtensionEnabled(const std::string& source,
                               std::string_view name,
                               bool enabledByDefault) {
    const std::string masked = maskCommentsAndStrings(source);
    bool enabled = enabledByDefault;
    std::size_t lineStart = 0;
    while (lineStart < masked.size()) {
        const std::size_t newline = masked.find('\n', lineStart);
        const std::size_t lineEnd =
            newline == std::string::npos ? masked.size() : newline;
        std::string_view extension;
        std::string_view behavior;
        if (parseExtensionDirective(
                std::string_view(masked).substr(
                    lineStart, lineEnd - lineStart),
                extension, behavior)) {
            if (extension == "all" && behavior == "disable") {
                enabled = false;
            } else if (extension == name) {
                enabled = behavior == "enable" || behavior == "require" ||
                          behavior == "warn";
            }
        }
        if (newline == std::string::npos) break;
        lineStart = newline + 1;
    }
    return enabled;
}

// The conventional primary/secondary color built-ins have a narrower
// language gate than several older compatibility shims in this file. GLSL
// 1.40 has no profile token: its compatibility built-ins apply "when using
// the extension ARB_compatibility" (GLSL 1.40 sections 4.3.7.1 and 7.1 to
// 7.6.1). A context that supports GL_ARB_compatibility (the runtime lists
// the name exactly when it advertises the compatibility profile) compiles a
// #version 140 source with the extension in use unless the source's own
// #extension lines turn it off; a context without the extension needs the
// directive. Above 1.40 a source without the compatibility profile token
// regains them only through an effective directive; an explicit 1.50+
// compatibility profile exposes them directly. ES and explicit core
// profiles never expose this surface.
bool usesLegacyColorBuiltinProfile(const std::string& source) {
    std::size_t versionStart = std::string::npos;
    const std::size_t versionEol = findVersionLineEnd(source, &versionStart);
    if (versionEol == std::string::npos) {
        return true;  // desktop GLSL 1.10 default
    }

    const std::string_view versionLine(
        source.data() + versionStart, versionEol - versionStart);
    const int versionNumber = parseVersionNumber(versionLine);
    if (versionNumber == 100 || containsIdentifier(versionLine, "es") ||
        containsIdentifier(versionLine, "core")) {
        return false;
    }
    if (versionNumber >= 150 &&
        containsIdentifier(versionLine, "compatibility")) {
        return true;
    }
    if (versionNumber >= 110 && versionNumber <= 130) {
        return true;
    }
    if (versionNumber < 140) {
        return false;
    }
    if (versionNumber == 140) {
        return effectiveExtensionEnabled(source, "GL_ARB_compatibility",
                                         appglAdvertiseCompatProfile());
    }
    return effectiveArbCompatibilityEnabled(source);
}

bool rewriteIndexedInterfaceMemberAccess(
    std::string& source,
    std::string_view interfaceName,
    std::string_view memberName,
    std::string_view replacementArray);

// Bridges the compat fixed-function uniform aggregates (materials, light
// products, texture-matrix variants, point parameters, texgen planes,
// clip planes, depth range) to appgl_* uniforms, appending the matching
// declarations to `preamble`. Extracted verbatim from the
// ARB_geometry_shader4 rewrite so the default-mode rewriter can share it;
// every rewrite is identifier-gated, so running it after another pass has
// already bridged a name is a no-op.
void appendFixedFunctionAggregateBridges(std::string& source,
                                         std::string& preamble)
{
    if (source.find("gl_DepthRange.") != std::string::npos) {
        replaceLiteral(source, "gl_DepthRange.near",
                       "appgl_DepthRangeNear");
        replaceLiteral(source, "gl_DepthRange.far",
                       "appgl_DepthRangeFar");
        replaceLiteral(source, "gl_DepthRange.diff",
                       "appgl_DepthRangeDiff");
        preamble +=
            "uniform float appgl_DepthRangeNear;\n"
            "uniform float appgl_DepthRangeFar;\n"
            "uniform float appgl_DepthRangeDiff;\n";
    }
    auto bridgeUniform = [&](const char* legacyName,
                             const char* replacement,
                             const char* declaration) {
        if (!containsCodeIdentifier(source, legacyName)) return false;
        replaceCodeIdentifier(source, legacyName, replacement);
        preamble += declaration;
        return true;
    };
    replaceCodeIdentifier(source, "gl_ModelViewMatrixInverseTranspose",
                          "transpose(gl_ModelViewMatrixInverse)");
    replaceCodeIdentifier(source, "gl_ProjectionMatrixInverseTranspose",
                          "transpose(gl_ProjectionMatrixInverse)");
    replaceCodeIdentifier(source,
                          "gl_ModelViewProjectionMatrixInverseTranspose",
                          "transpose(gl_ModelViewProjectionMatrixInverse)");
    replaceCodeIdentifier(source, "gl_ModelViewMatrixTranspose",
                          "transpose(gl_ModelViewMatrix)");
    replaceCodeIdentifier(source, "gl_ProjectionMatrixTranspose",
                          "transpose(gl_ProjectionMatrix)");
    replaceCodeIdentifier(source, "gl_ModelViewProjectionMatrixTranspose",
                          "transpose(gl_ModelViewProjectionMatrix)");
    bridgeUniform("gl_TextureMatrixInverseTranspose",
                  "appgl_TextureMatrixInverseTranspose",
                  "uniform mat4 appgl_TextureMatrixInverseTranspose[8];\n");
    bridgeUniform("gl_TextureMatrixTranspose", "appgl_TextureMatrixTranspose",
                  "uniform mat4 appgl_TextureMatrixTranspose[8];\n");
    bridgeUniform("gl_TextureMatrixInverse", "appgl_TextureMatrixInverse",
                  "uniform mat4 appgl_TextureMatrixInverse[8];\n");
    bridgeUniform("gl_NormalScale", "appgl_NormalScale",
                  "uniform float appgl_NormalScale;\n");
    // Uses the same uniform the vertex-side clip-plane synthesis binds,
    // so the existing slot and draw-time push cover both stages.
    bridgeUniform("gl_ClipPlane", "appgl_LegacyClipPlanes",
                  "uniform vec4 appgl_LegacyClipPlanes[8];\n");
    // gl_Point.* / material / product aggregates flatten to basic-type
    // uniforms (the gl_Fog / gl_LightSource shape) so the GLSL uniform
    // scanner, the SPIR-V default-block layout and the draw-time push all
    // see ordinary vec4/float entries. Longer member names replace first
    // so `gl_Point.size` cannot eat the prefix of `gl_Point.sizeMin`.
    auto bridgeMemberUniform = [&](const char* memberExpr,
                                   const char* replacement,
                                   const char* declaration) {
        if (source.find(memberExpr) == std::string::npos) return;
        replaceLiteral(source, memberExpr, replacement);
        preamble += declaration;
    };
    bridgeMemberUniform("gl_Point.distanceQuadraticAttenuation",
                        "appgl_PointDistanceQuadraticAttenuation",
                        "uniform float appgl_PointDistanceQuadraticAttenuation;\n");
    bridgeMemberUniform("gl_Point.distanceLinearAttenuation",
                        "appgl_PointDistanceLinearAttenuation",
                        "uniform float appgl_PointDistanceLinearAttenuation;\n");
    bridgeMemberUniform("gl_Point.distanceConstantAttenuation",
                        "appgl_PointDistanceConstantAttenuation",
                        "uniform float appgl_PointDistanceConstantAttenuation;\n");
    bridgeMemberUniform("gl_Point.fadeThresholdSize",
                        "appgl_PointFadeThresholdSize",
                        "uniform float appgl_PointFadeThresholdSize;\n");
    bridgeMemberUniform("gl_Point.sizeMin", "appgl_PointSizeMin",
                        "uniform float appgl_PointSizeMin;\n");
    bridgeMemberUniform("gl_Point.sizeMax", "appgl_PointSizeMax",
                        "uniform float appgl_PointSizeMax;\n");
    bridgeMemberUniform("gl_Point.size", "appgl_PointSize",
                        "uniform float appgl_PointSize;\n");
    for (const char* face : {"Front", "Back"}) {
        const std::string glName = std::string("gl_") + face + "Material.";
        const std::string apName = std::string("appgl_") + face + "Material";
        struct Member { const char* name; const char* cap; const char* type; };
        static const Member kMembers[] = {
            {"ambient", "Ambient", "vec4"},
            {"diffuse", "Diffuse", "vec4"},
            {"specular", "Specular", "vec4"},
            {"emission", "Emission", "vec4"},
            {"shininess", "Shininess", "float"},
        };
        for (const Member& m : kMembers) {
            const std::string expr = glName + m.name;
            if (source.find(expr) == std::string::npos) continue;
            const std::string repl = apName + m.cap;
            replaceLiteral(source, expr.c_str(), repl.c_str());
            preamble += std::string("uniform ") + m.type + " " + repl + ";\n";
        }
        const std::string glProduct =
            std::string("gl_") + face + "LightModelProduct.sceneColor";
        if (source.find(glProduct) != std::string::npos) {
            const std::string repl =
                std::string("appgl_") + face + "LightModelProductSceneColor";
            replaceLiteral(source, glProduct.c_str(), repl.c_str());
            preamble += "uniform vec4 " + repl + ";\n";
        }
        const std::string glLp = std::string("gl_") + face + "LightProduct";
        for (const char* member : {"ambient", "diffuse", "specular"}) {
            std::string cap = member;
            cap[0] = static_cast<char>(std::toupper(
                static_cast<unsigned char>(cap[0])));
            const std::string repl =
                std::string("appgl_") + face + "LightProduct" + cap;
            if (rewriteIndexedInterfaceMemberAccess(
                    source, glLp.c_str(), member, repl.c_str())) {
                preamble += "uniform vec4 " + repl + "[8];\n";
            }
        }
    }
    bridgeUniform("gl_EyePlaneS", "appgl_EyePlaneS",
                  "uniform vec4 appgl_EyePlaneS[8];\n");
    bridgeUniform("gl_EyePlaneT", "appgl_EyePlaneT",
                  "uniform vec4 appgl_EyePlaneT[8];\n");
    bridgeUniform("gl_EyePlaneR", "appgl_EyePlaneR",
                  "uniform vec4 appgl_EyePlaneR[8];\n");
    bridgeUniform("gl_EyePlaneQ", "appgl_EyePlaneQ",
                  "uniform vec4 appgl_EyePlaneQ[8];\n");
    bridgeUniform("gl_ObjectPlaneS", "appgl_ObjectPlaneS",
                  "uniform vec4 appgl_ObjectPlaneS[8];\n");
    bridgeUniform("gl_ObjectPlaneT", "appgl_ObjectPlaneT",
                  "uniform vec4 appgl_ObjectPlaneT[8];\n");
    bridgeUniform("gl_ObjectPlaneR", "appgl_ObjectPlaneR",
                  "uniform vec4 appgl_ObjectPlaneR[8];\n");
    bridgeUniform("gl_ObjectPlaneQ", "appgl_ObjectPlaneQ",
                  "uniform vec4 appgl_ObjectPlaneQ[8];\n");
}

// Scan used by the default-mode rewriter to decide whether the bridge
// pass (and therefore a rewrite) is needed at all. Lists only the names
// the default-mode rewriter does NOT already handle elsewhere -- the
// clip-plane/depth-range/normal-scale/matrix-transpose surfaces have
// their own paths and must not force didRewrite on their own.
bool sourceReferencesFixedFunctionAggregates(const std::string& source)
{
    static const char* kNames[] = {
        // The vertex-side default path has its own clip-plane synthesis;
        // a fragment shader reading gl_ClipPlane only reaches it here.
        "gl_ClipPlane",
        "gl_TextureMatrixInverseTranspose",
        "gl_TextureMatrixTranspose",
        "gl_TextureMatrixInverse",
        "gl_Point",
        "gl_FrontMaterial",
        "gl_BackMaterial",
        "gl_FrontLightModelProduct",
        "gl_BackLightModelProduct",
        "gl_FrontLightProduct",
        "gl_BackLightProduct",
        "gl_EyePlaneS", "gl_EyePlaneT", "gl_EyePlaneR", "gl_EyePlaneQ",
        "gl_ObjectPlaneS", "gl_ObjectPlaneT", "gl_ObjectPlaneR",
        "gl_ObjectPlaneQ",
    };
    for (const char* name : kNames) {
        if (containsCodeIdentifier(source, name)) {
            return true;
        }
    }
    return false;
}

bool stripArbCompatibilityDirectives(std::string& source) {
    const std::string masked = maskCommentsAndStrings(source);
    bool changed = false;
    std::size_t lineStart = 0;
    while (lineStart < masked.size()) {
        const std::size_t newline = masked.find('\n', lineStart);
        const std::size_t lineEnd =
            newline == std::string::npos ? masked.size() : newline;
        std::size_t pos = lineStart;
        while (pos < lineEnd &&
               std::isspace(static_cast<unsigned char>(masked[pos]))) {
            ++pos;
        }
        std::string_view extension;
        std::string_view behavior;
        if (parseExtensionDirective(
                std::string_view(masked).substr(pos, lineEnd - pos),
                extension, behavior) &&
            extension == "GL_ARB_compatibility") {
            // Same-width comment marker preserves all following offsets.
            source.replace(pos, 2, "//");
            changed = true;
        }
        if (newline == std::string::npos) break;
        lineStart = newline + 1;
    }
    return changed;
}

std::string_view trimAscii(std::string_view text) {
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() &&
           std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

std::size_t lineEndAfter(std::string_view source, std::size_t lineStart) {
    const std::size_t eol = source.find('\n', lineStart);
    return eol == std::string_view::npos ? source.size() : eol + 1;
}

bool readIdentifier(std::string_view source,
                    std::size_t& pos,
                    std::string_view* out = nullptr) {
    if (pos >= source.size() || !isIdentChar(source[pos])) {
        return false;
    }
    const std::size_t begin = pos;
    while (pos < source.size() && isIdentChar(source[pos])) {
        ++pos;
    }
    if (out != nullptr) {
        *out = source.substr(begin, pos - begin);
    }
    return true;
}

bool skipWhitespaceAndComments(std::string_view source, std::size_t& pos) {
    while (pos < source.size()) {
        if (std::isspace(static_cast<unsigned char>(source[pos]))) {
            ++pos;
            continue;
        }
        if (pos + 1 < source.size() && source[pos] == '/' && source[pos + 1] == '/') {
            pos += 2;
            while (pos < source.size() && source[pos] != '\n') {
                ++pos;
            }
            continue;
        }
        if (pos + 1 < source.size() && source[pos] == '/' && source[pos + 1] == '*') {
            const std::size_t close = source.find("*/", pos + 2);
            if (close == std::string_view::npos) {
                return false;
            }
            pos = close + 2;
            continue;
        }
        break;
    }
    return true;
}

bool sourceHasWordAt(std::string_view source,
                     std::size_t pos,
                     std::string_view word) {
    if (pos + word.size() > source.size() ||
        source.compare(pos, word.size(), word) != 0) {
        return false;
    }
    const bool leftOk = (pos == 0) || !isIdentChar(source[pos - 1]);
    const std::size_t end = pos + word.size();
    const bool rightOk = (end >= source.size()) || !isIdentChar(source[end]);
    return leftOk && rightOk;
}

// GLSL 1.50 and later, section 3.3: a shader of the compatibility profile
// sees `#define GL_compatibility_profile 1`. The front end compiles such a
// source as a core shader, and its preprocessor refuses to define a name
// that begins with GL_ in shader text, so the uses of the name are respelled
// to a private macro the rewrite's preamble defines to 1. Comments are left
// alone, and so are an #undef and the name a #define introduces: the front
// end still refuses those.
void respellCompatibilityProfileMacro(std::string& source) {
    constexpr std::string_view kName = "GL_compatibility_profile";
    const std::string masked = maskCommentsAndStrings(source);
    std::vector<std::size_t> uses;
    std::size_t lineStart = 0;
    while (lineStart < masked.size()) {
        std::size_t lineEnd = masked.find('\n', lineStart);
        if (lineEnd == std::string::npos) {
            lineEnd = masked.size();
        }
        const std::string_view line(masked.data() + lineStart,
                                    lineEnd - lineStart);
        std::size_t p = 0;
        while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) {
            ++p;
        }
        bool undefines = false;
        std::size_t definedName = std::string_view::npos;
        if (p < line.size() && line[p] == '#') {
            std::size_t d = p + 1;
            while (d < line.size() && (line[d] == ' ' || line[d] == '\t')) {
                ++d;
            }
            std::size_t e = d;
            while (e < line.size() && isIdentChar(line[e])) {
                ++e;
            }
            const std::string_view directive = line.substr(d, e - d);
            if (directive == "undef") {
                undefines = true;
            } else if (directive == "define") {
                while (e < line.size() && (line[e] == ' ' || line[e] == '\t')) {
                    ++e;
                }
                definedName = e;
            }
        }
        if (!undefines) {
            std::size_t f = 0;
            while ((f = line.find(kName, f)) != std::string_view::npos) {
                if (sourceHasWordAt(line, f, kName) && f != definedName) {
                    uses.push_back(lineStart + f);
                }
                f += kName.size();
            }
        }
        lineStart = lineEnd + 1;
    }
    for (auto it = uses.rbegin(); it != uses.rend(); ++it) {
        source.replace(*it, kName.size(), "appgl_GL_compatibility_profile");
    }
}

bool consumeExtensionLine(std::string_view source, std::size_t& pos) {
    if (pos >= source.size() || source[pos] != '#') {
        return false;
    }
    std::size_t p = pos + 1;
    while (p < source.size() &&
           (source[p] == ' ' || source[p] == '\t')) {
        ++p;
    }
    if (!sourceHasWordAt(source, p, "extension")) {
        return false;
    }
    pos = lineEndAfter(source, pos);
    return true;
}

bool consumePrecisionDeclaration(std::string_view source, std::size_t& pos) {
    if (!sourceHasWordAt(source, pos, "precision")) {
        return false;
    }
    pos += std::strlen("precision");
    if (!skipWhitespaceAndComments(source, pos)) {
        return false;
    }
    std::string_view qualifier;
    if (!readIdentifier(source, pos, &qualifier) ||
        (qualifier != "lowp" && qualifier != "mediump" && qualifier != "highp")) {
        return false;
    }
    if (!skipWhitespaceAndComments(source, pos)) {
        return false;
    }
    std::string_view typeName;
    if (!readIdentifier(source, pos, &typeName)) {
        return false;
    }
    if (!skipWhitespaceAndComments(source, pos)) {
        return false;
    }
    if (pos >= source.size() || source[pos] != ';') {
        return false;
    }
    ++pos;
    return true;
}

bool isOnlyEsPrecisionPreamble(std::string_view source) {
    std::size_t pos = 0;
    bool sawPreambleItem = false;
    while (true) {
        if (!skipWhitespaceAndComments(source, pos)) {
            return false;
        }
        if (pos >= source.size()) {
            return sawPreambleItem;
        }
        if (consumeExtensionLine(source, pos)) {
            sawPreambleItem = true;
            continue;
        }
        if (consumePrecisionDeclaration(source, pos)) {
            sawPreambleItem = true;
            continue;
        }
        return false;
    }
}

bool isEsVersionLine(std::string_view versionLine) {
    if (parseVersionNumber(versionLine) < 300) {
        return false;
    }
    const std::string_view trimmed = trimAscii(versionLine);
    std::size_t pos = trimmed.find("#version");
    if (pos == std::string_view::npos) {
        return false;
    }
    pos += std::strlen("#version");
    while (pos < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[pos]))) {
        ++pos;
    }
    while (pos < trimmed.size() &&
           std::isdigit(static_cast<unsigned char>(trimmed[pos]))) {
        ++pos;
    }
    while (pos < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[pos]))) {
        ++pos;
    }
    return sourceHasWordAt(trimmed, pos, "es");
}

bool sourceUsesEsProfile(std::string_view source) {
    const std::size_t version = source.find("#version");
    if (version == std::string_view::npos) {
        return false;
    }
    const std::size_t versionEnd = lineEndAfter(source, version);
    return isEsVersionLine(trimAscii(source.substr(version, versionEnd - version)));
}

void normalizeDuplicatedEsVersionPreamble(std::string& source) {
    const std::size_t firstVersion = source.find("#version");
    if (firstVersion == std::string::npos) {
        return;
    }

    std::size_t firstLineEnd = lineEndAfter(source, firstVersion);
    const std::string_view firstLine =
        trimAscii(std::string_view(source).substr(firstVersion,
                                                  firstLineEnd - firstVersion));
    if (!isEsVersionLine(firstLine)) {
        return;
    }

    std::size_t search = firstVersion + std::strlen("#version");
    while (true) {
        const std::size_t secondVersion = source.find("#version", search);
        if (secondVersion == std::string::npos) {
            return;
        }

        const std::size_t secondLineEnd = lineEndAfter(source, secondVersion);
        const std::string_view secondLine =
            trimAscii(std::string_view(source).substr(
                secondVersion, secondLineEnd - secondVersion));
        if (secondLine == firstLine) {
            const std::string_view between =
                std::string_view(source).substr(firstLineEnd,
                                                secondVersion - firstLineEnd);
            if (isOnlyEsPrecisionPreamble(between)) {
                source.replace(secondVersion,
                               secondLineEnd - secondVersion,
                               "\n");
                firstLineEnd = lineEndAfter(source, firstVersion);
                search = firstLineEnd;
                continue;
            }
        }
        search = secondVersion + std::strlen("#version");
    }
}

bool isOpaquePrecisionType(std::string_view word) {
    return
        word == "sampler1D" || word == "sampler2D" ||
        word == "sampler3D" || word == "samplerCube" ||
        word == "sampler1DArray" || word == "sampler2DArray" ||
        word == "sampler1DShadow" || word == "sampler2DShadow" ||
        word == "sampler1DArrayShadow" ||
        word == "sampler2DArrayShadow" ||
        word == "samplerCubeShadow" ||
        word == "sampler2DRect" || word == "sampler2DRectShadow" ||
        word == "samplerBuffer" ||
        word == "sampler2DMS" || word == "sampler2DMSArray" ||
        word == "samplerCubeArray" ||
        word == "samplerCubeArrayShadow" ||
        word == "isampler1D" || word == "isampler2D" ||
        word == "isampler3D" || word == "isamplerCube" ||
        word == "isampler1DArray" || word == "isampler2DArray" ||
        word == "isampler2DRect" || word == "isamplerBuffer" ||
        word == "isampler2DMS" || word == "isampler2DMSArray" ||
        word == "isamplerCubeArray" ||
        word == "usampler1D" || word == "usampler2D" ||
        word == "usampler3D" || word == "usamplerCube" ||
        word == "usampler1DArray" || word == "usampler2DArray" ||
        word == "usampler2DRect" || word == "usamplerBuffer" ||
        word == "usampler2DMS" || word == "usampler2DMSArray" ||
        word == "usamplerCubeArray" ||
        word == "image1D" || word == "image2D" ||
        word == "image3D" || word == "image2DRect" ||
        word == "imageCube" || word == "imageBuffer" ||
        word == "image1DArray" || word == "image2DArray" ||
        word == "imageCubeArray" ||
        word == "image2DMS" || word == "image2DMSArray" ||
        word == "iimage1D" || word == "iimage2D" ||
        word == "iimage3D" || word == "iimage2DRect" ||
        word == "iimageCube" || word == "iimageBuffer" ||
        word == "iimage1DArray" || word == "iimage2DArray" ||
        word == "iimageCubeArray" ||
        word == "iimage2DMS" || word == "iimage2DMSArray" ||
        word == "uimage1D" || word == "uimage2D" ||
        word == "uimage3D" || word == "uimage2DRect" ||
        word == "uimageCube" || word == "uimageBuffer" ||
        word == "uimage1DArray" || word == "uimage2DArray" ||
        word == "uimageCubeArray" ||
        word == "uimage2DMS" || word == "uimage2DMSArray";
}

void qualifyEsOpaqueUniforms(std::string& source) {
    if (!sourceUsesEsProfile(source)) {
        return;
    }

    bool lineComment = false;
    bool blockComment = false;
    std::size_t pos = 0;
    while (pos < source.size()) {
        if (lineComment) {
            if (source[pos] == '\n') {
                lineComment = false;
            }
            ++pos;
            continue;
        }
        if (blockComment) {
            if (pos + 1 < source.size() &&
                source[pos] == '*' && source[pos + 1] == '/') {
                pos += 2;
                blockComment = false;
            } else {
                ++pos;
            }
            continue;
        }
        if (pos + 1 < source.size() &&
            source[pos] == '/' && source[pos + 1] == '/') {
            pos += 2;
            lineComment = true;
            continue;
        }
        if (pos + 1 < source.size() &&
            source[pos] == '/' && source[pos + 1] == '*') {
            pos += 2;
            blockComment = true;
            continue;
        }
        if (!sourceHasWordAt(source, pos, "uniform")) {
            ++pos;
            continue;
        }

        std::size_t probe = pos + std::strlen("uniform");
        if (!skipWhitespaceAndComments(source, probe)) {
            pos = probe;
            continue;
        }

        std::string_view word;
        const std::size_t wordStart = probe;
        if (!readIdentifier(source, probe, &word)) {
            pos = probe;
            continue;
        }
        if (word == "lowp" || word == "mediump" || word == "highp") {
            pos = probe;
            continue;
        }
        if (isOpaquePrecisionType(word)) {
            source.insert(wordStart, "highp ");
            pos = wordStart + std::strlen("highp ") + word.size();
            continue;
        }
        pos = probe;
    }
}

// Scan for every literal subscript `gl_MultiTexCoord<N>` (N in 0..7)
// and record usage. The `[i]` subscript form is not used by
// `gl_MultiTexCoord` in legacy GLSL — each slot is its own named
// identifier — so a whole-word scan is enough.
void scanMultiTexCoord(std::string_view source,
                       std::array<bool, 8>& out) {
    for (unsigned int i = 0; i < 8; ++i) {
        char name[24];
        std::snprintf(name, sizeof(name), "gl_MultiTexCoord%u", i);
        if (containsIdentifier(source, name)) {
            out[i] = true;
        }
    }
}

// Scan `gl_FragData[N]` subscripts and return the highest literal N
// seen, or -1 if the identifier isn't used. Non-literal subscripts
// produce a max of 7 (the safe upper bound — GL_MAX_DRAW_BUFFERS is 8)
// so dynamic indices still get a large-enough array emitted.
int scanFragDataMax(std::string_view source) {
    int maxIdx = -1;
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = source.find("gl_FragData", pos);
        if (found == std::string_view::npos) {
            return maxIdx;
        }
        const bool leftOk = (found == 0) || !isIdentChar(source[found - 1]);
        const std::size_t end = found + 11;  // len("gl_FragData")
        if (!leftOk || end >= source.size()) {
            pos = found + 1;
            continue;
        }
        // Skip whitespace between identifier and `[`.
        std::size_t j = end;
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j >= source.size() || source[j] != '[') {
            pos = found + 1;
            continue;
        }
        ++j;
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        // Literal numeric subscript?
        if (j < source.size() && std::isdigit(static_cast<unsigned char>(source[j]))) {
            int value = 0;
            while (j < source.size() && std::isdigit(static_cast<unsigned char>(source[j]))) {
                value = value * 10 + (source[j] - '0');
                ++j;
            }
            if (value > maxIdx) {
                maxIdx = value;
            }
        } else {
            // Non-literal subscript — fall back to the max draw-buffer
            // count so the rewriter emits a fully-sized array.
            if (maxIdx < 7) {
                maxIdx = 7;
            }
        }
        pos = found + 1;
    }
}

// Scan `gl_TexCoord[N]` subscripts and return the highest literal N seen
// (the caller sizes the 8-slot bridge from it), or -1 if the identifier
// isn't used. A non-literal subscript counts as 7. A member access
// (`gl_in[i].gl_TexCoord[k]`) reads another stage's array, not this
// stage's own, and is left to the input transport.
int scanTexCoordMax(std::string_view source) {
    int maxIdx = -1;
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = source.find("gl_TexCoord", pos);
        if (found == std::string_view::npos) {
            return maxIdx;
        }
        const bool leftOk = (found == 0) || !isIdentChar(source[found - 1]);
        const bool memberAccess = found > 0 && source[found - 1] == '.';
        const std::size_t end = found + 11;  // len("gl_TexCoord")
        if (!leftOk || memberAccess || end >= source.size()) {
            pos = found + 1;
            continue;
        }
        // Must be followed by `[` (possibly with whitespace) — otherwise
        // this is `gl_TexCoordFoo` or similar. The word-boundary left
        // check already rules out `_gl_TexCoord`.
        std::size_t j = end;
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j >= source.size() || source[j] != '[') {
            pos = found + 1;
            continue;
        }
        ++j;
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j < source.size() && std::isdigit(static_cast<unsigned char>(source[j]))) {
            int value = 0;
            while (j < source.size() && std::isdigit(static_cast<unsigned char>(source[j]))) {
                value = value * 10 + (source[j] - '0');
                ++j;
            }
            if (value > maxIdx) {
                maxIdx = value;
            }
        } else {
            if (maxIdx < 7) {
                maxIdx = 7;
            }
        }
        pos = found + 1;
    }
}

// Scan `gl_LightSource[*].<field>` field accesses and union-set
// `usesLight<Field>` flags. Subscripts are not extracted — the preamble
// emits fixed-size arrays for every used field, so any subscript shape
// (literal, identifier, expression) plugs into the `[expr]` form of the
// rewritten text unchanged. The only thing the rewriter needs to know is
// *which* fields were referenced so only those arrays get declared.
//
// Fields checked (from fw¹⁸-verification §4.2, plus the standard compat
// subset Spring's ModelFragProg samples): ambient, diffuse, specular,
// position, halfVector, spotDirection, spotExponent, spotCutoff,
// spotCosCutoff, constantAttenuation, linearAttenuation,
// quadraticAttenuation.
void scanLightSourceFields(std::string_view source, LegacyCompatUsage& out) {
    struct FieldEntry {
        const char* name;
        bool LegacyCompatUsage::* flag;
    };
    static const FieldEntry kFields[] = {
        {"ambient",              &LegacyCompatUsage::usesLightAmbient},
        {"diffuse",              &LegacyCompatUsage::usesLightDiffuse},
        {"specular",             &LegacyCompatUsage::usesLightSpecular},
        {"position",             &LegacyCompatUsage::usesLightPosition},
        {"halfVector",           &LegacyCompatUsage::usesLightHalfVector},
        {"spotDirection",        &LegacyCompatUsage::usesLightSpotDirection},
        {"spotExponent",         &LegacyCompatUsage::usesLightSpotExponent},
        {"spotCutoff",           &LegacyCompatUsage::usesLightSpotCutoff},
        {"spotCosCutoff",        &LegacyCompatUsage::usesLightSpotCosCutoff},
        {"constantAttenuation",  &LegacyCompatUsage::usesLightConstantAttenuation},
        {"linearAttenuation",    &LegacyCompatUsage::usesLightLinearAttenuation},
        {"quadraticAttenuation", &LegacyCompatUsage::usesLightQuadraticAttenuation},
    };
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = source.find("gl_LightSource", pos);
        if (found == std::string_view::npos) {
            return;
        }
        const bool leftOk = (found == 0) || !isIdentChar(source[found - 1]);
        if (!leftOk) {
            pos = found + 1;
            continue;
        }
        // Advance past `gl_LightSource [whitespace] [`.
        std::size_t j = found + 14;  // len("gl_LightSource")
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j >= source.size() || source[j] != '[') {
            pos = found + 1;
            continue;
        }
        ++j;
        // Skip past the subscript expression, balancing nested brackets.
        int depth = 1;
        while (j < source.size() && depth > 0) {
            if (source[j] == '[') {
                ++depth;
            } else if (source[j] == ']') {
                --depth;
                if (depth == 0) {
                    ++j;
                    break;
                }
            }
            ++j;
        }
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j >= source.size() || source[j] != '.') {
            pos = found + 1;
            continue;
        }
        ++j;
        while (j < source.size() && std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        const std::size_t fieldStart = j;
        while (j < source.size() && isIdentChar(source[j])) {
            ++j;
        }
        const std::string_view field = source.substr(fieldStart, j - fieldStart);
        for (const auto& entry : kFields) {
            if (field == entry.name) {
                out.*(entry.flag) = true;
                break;
            }
        }
        pos = found + 1;
    }
}

// Emit a declaration block for every scanned light-source field into
// `preamble`. Each field becomes a fixed-size array uniform sized to
// `kSynthesizedLightSourceCount`; references of the form
// `gl_LightSource[<expr>].<field>` are rewritten to
// `appgl_LightSource<Field>[<expr>]` in the source body, so the array
// subscript carries through the original (possibly dynamic) expression.
//
// Defaults are NOT seeded here — fw¹⁵'s default-initializer scanner
// skips array uniforms, and the fw¹⁹ rewriter deliberately follows the
// same pattern to keep the shape of new compat features matching the
// existing matrix path. This means the zero-initialized GL state will
// produce black lighting until a follow-up round adds a seed-at-link-
// time hook for the fw¹⁹ light/fog uniforms. The fw¹⁹ handoff to BAR
// calls out the risk explicitly.
void emitLightSourceDecls(std::string& preamble, const LegacyCompatUsage& use) {
    auto emit = [&](const char* glslType, const char* fieldName) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "uniform %s appgl_LightSource%s[%u];\n",
                      glslType, fieldName, kSynthesizedLightSourceCount);
        preamble.append(buf);
    };
    if (use.usesLightAmbient)              emit("vec4",  "Ambient");
    if (use.usesLightDiffuse)              emit("vec4",  "Diffuse");
    if (use.usesLightSpecular)             emit("vec4",  "Specular");
    if (use.usesLightPosition)             emit("vec4",  "Position");
    if (use.usesLightHalfVector)           emit("vec4",  "HalfVector");
    if (use.usesLightSpotDirection)        emit("vec3",  "SpotDirection");
    if (use.usesLightSpotExponent)         emit("float", "SpotExponent");
    if (use.usesLightSpotCutoff)           emit("float", "SpotCutoff");
    if (use.usesLightSpotCosCutoff)        emit("float", "SpotCosCutoff");
    if (use.usesLightConstantAttenuation)  emit("float", "ConstantAttenuation");
    if (use.usesLightLinearAttenuation)    emit("float", "LinearAttenuation");
    if (use.usesLightQuadraticAttenuation) emit("float", "QuadraticAttenuation");
}

// Rewrite `gl_LightSource[<subscript>].<field>` occurrences to
// `appgl_LightSource<Field>[<subscript>]`. The subscript expression is
// copied byte-for-byte so dynamic indices (e.g. `BASE_MODEL_LIGHT + i`)
// carry through unchanged. Unknown fields — any field name not in the
// scan table — are left alone and will fall out as a glslang compile
// error, which is strictly better than silently dropping a reference.
void rewriteLightSourceSubscripts(std::string& src) {
    struct FieldEntry {
        const char* name;
        const char* rewriteSuffix;
    };
    static const FieldEntry kFields[] = {
        {"ambient",              "Ambient"},
        {"diffuse",              "Diffuse"},
        {"specular",             "Specular"},
        {"position",             "Position"},
        {"halfVector",           "HalfVector"},
        {"spotDirection",        "SpotDirection"},
        {"spotExponent",         "SpotExponent"},
        {"spotCutoff",           "SpotCutoff"},
        {"spotCosCutoff",        "SpotCosCutoff"},
        {"constantAttenuation",  "ConstantAttenuation"},
        {"linearAttenuation",    "LinearAttenuation"},
        {"quadraticAttenuation", "QuadraticAttenuation"},
    };
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = src.find("gl_LightSource", pos);
        if (found == std::string::npos) {
            return;
        }
        const bool leftOk = (found == 0) || !isIdentChar(src[found - 1]);
        if (!leftOk) {
            pos = found + 1;
            continue;
        }
        std::size_t j = found + 14;
        while (j < src.size() && std::isspace(static_cast<unsigned char>(src[j]))) {
            ++j;
        }
        if (j >= src.size() || src[j] != '[') {
            pos = found + 1;
            continue;
        }
        const std::size_t subscriptOpen = j;
        ++j;
        int depth = 1;
        while (j < src.size() && depth > 0) {
            if (src[j] == '[') ++depth;
            else if (src[j] == ']') {
                --depth;
                if (depth == 0) { ++j; break; }
            }
            ++j;
        }
        const std::size_t subscriptClose = j;  // index just past `]`
        std::size_t k = subscriptClose;
        while (k < src.size() && std::isspace(static_cast<unsigned char>(src[k]))) {
            ++k;
        }
        if (k >= src.size() || src[k] != '.') {
            pos = found + 1;
            continue;
        }
        ++k;
        while (k < src.size() && std::isspace(static_cast<unsigned char>(src[k]))) {
            ++k;
        }
        const std::size_t fieldStart = k;
        while (k < src.size() && isIdentChar(src[k])) {
            ++k;
        }
        const std::string_view field(src.data() + fieldStart, k - fieldStart);
        const char* suffix = nullptr;
        for (const auto& entry : kFields) {
            if (field == entry.name) {
                suffix = entry.rewriteSuffix;
                break;
            }
        }
        if (suffix == nullptr) {
            pos = found + 1;
            continue;
        }
        // Extract the subscript text (exclusive of the surrounding `[]`)
        // and construct the rewritten expression. The subscript text may
        // contain anything — identifiers, numeric literals, arithmetic —
        // and is copied verbatim.
        const std::string subscript(src,
                                    subscriptOpen + 1,
                                    (subscriptClose - 1) - (subscriptOpen + 1));
        std::string replacement;
        replacement.reserve(32 + subscript.size());
        replacement.append("appgl_LightSource");
        replacement.append(suffix);
        replacement.push_back('[');
        replacement.append(subscript);
        replacement.push_back(']');
        const std::size_t totalLen = k - found;
        src.replace(found, totalLen, replacement);
        pos = found + replacement.size();
    }
}

// GLSL 1.10 section 7.5 (and the compatibility profiles after it):
// gl_LightSource is a uniform array of gl_LightSourceParameters, so an
// element may also be used whole -- passed to a function, assigned to a
// variable of the structure type, compared. True when `source` (comments
// masked) uses an element without selecting a member: `gl_LightSource[<expr>]`
// not followed by `.`.
bool containsLightSourceElementUse(std::string_view source) {
    std::size_t pos = 0;
    while ((pos = source.find("gl_LightSource", pos)) !=
           std::string_view::npos) {
        const std::size_t found = pos;
        ++pos;
        if (found > 0 && isIdentChar(source[found - 1])) {
            continue;
        }
        std::size_t j = found + 14;  // length of "gl_LightSource"
        while (j < source.size() &&
               std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j >= source.size() || source[j] != '[') {
            continue;
        }
        int depth = 1;
        ++j;
        while (j < source.size() && depth > 0) {
            if (source[j] == '[') {
                ++depth;
            } else if (source[j] == ']') {
                --depth;
            }
            ++j;
        }
        if (depth != 0) {
            return false;
        }
        while (j < source.size() &&
               std::isspace(static_cast<unsigned char>(source[j]))) {
            ++j;
        }
        if (j >= source.size() || source[j] != '.') {
            return true;
        }
    }
    return false;
}

// Rewrites each whole-element use `gl_LightSource[<expr>]` (not followed by
// `.`: member selections were rewritten before this runs) to
// `appgl_LightSourceElement(<expr>)`, the preamble function that assembles
// the structure from the per-member uniform arrays. The subscript is copied
// byte for byte and evaluated once.
void rewriteLightSourceElements(std::string& src) {
    std::size_t pos = 0;
    while ((pos = src.find("gl_LightSource", pos)) != std::string::npos) {
        const std::size_t found = pos;
        ++pos;
        if (found > 0 && isIdentChar(src[found - 1])) {
            continue;
        }
        std::size_t j = found + 14;  // length of "gl_LightSource"
        while (j < src.size() &&
               std::isspace(static_cast<unsigned char>(src[j]))) {
            ++j;
        }
        if (j >= src.size() || src[j] != '[') {
            continue;
        }
        const std::size_t open = j;
        int depth = 1;
        ++j;
        while (j < src.size() && depth > 0) {
            if (src[j] == '[') {
                ++depth;
            } else if (src[j] == ']') {
                --depth;
            }
            ++j;
        }
        if (depth != 0) {
            return;
        }
        const std::size_t close = j;  // just past the matching `]`
        std::size_t k = close;
        while (k < src.size() &&
               std::isspace(static_cast<unsigned char>(src[k]))) {
            ++k;
        }
        if (k < src.size() && src[k] == '.') {
            continue;
        }
        std::string replacement = "appgl_LightSourceElement(";
        replacement.append(src, open + 1, close - 1 - (open + 1));
        replacement.push_back(')');
        src.replace(found, close - found, replacement);
        pos = found + replacement.size();
    }
}

// The structure gl_LightSource[i] names, assembled from the per-member
// uniform arrays of the light-source bridge (the structure type and every
// array are declared before it in the preamble). An unsigned index is
// converted.
constexpr const char* kLightSourceElementFunctions =
    "gl_LightSourceParameters appgl_LightSourceElement(int i) {\n"
    "    return gl_LightSourceParameters(appgl_LightSourceAmbient[i],\n"
    "        appgl_LightSourceDiffuse[i], appgl_LightSourceSpecular[i],\n"
    "        appgl_LightSourcePosition[i], appgl_LightSourceHalfVector[i],\n"
    "        appgl_LightSourceSpotDirection[i],\n"
    "        appgl_LightSourceSpotExponent[i], appgl_LightSourceSpotCutoff[i],\n"
    "        appgl_LightSourceSpotCosCutoff[i],\n"
    "        appgl_LightSourceConstantAttenuation[i],\n"
    "        appgl_LightSourceLinearAttenuation[i],\n"
    "        appgl_LightSourceQuadraticAttenuation[i]);\n"
    "}\n"
    "gl_LightSourceParameters appgl_LightSourceElement(uint i) {\n"
    "    return appgl_LightSourceElement(int(i));\n"
    "}\n";

std::string maskCommentsAndStrings(std::string_view source) {
    std::string masked(source);
    bool lineComment = false;
    bool blockComment = false;
    char quote = '\0';
    for (std::size_t i = 0; i < masked.size(); ++i) {
        const char c = source[i];
        const char next = i + 1 < source.size() ? source[i + 1] : '\0';
        if (lineComment) {
            if (c == '\n') {
                lineComment = false;
            } else {
                masked[i] = ' ';
            }
            continue;
        }
        if (blockComment) {
            if (c == '*' && next == '/') {
                masked[i] = masked[i + 1] = ' ';
                ++i;
                blockComment = false;
            } else if (c != '\n') {
                masked[i] = ' ';
            }
            continue;
        }
        if (quote != '\0') {
            if (c == '\\' && i + 1 < source.size()) {
                masked[i] = masked[i + 1] = ' ';
                ++i;
            } else {
                if (c == quote) {
                    quote = '\0';
                }
                if (c != '\n') {
                    masked[i] = ' ';
                }
            }
            continue;
        }
        if (c == '/' && next == '/') {
            masked[i] = masked[i + 1] = ' ';
            ++i;
            lineComment = true;
        } else if (c == '/' && next == '*') {
            masked[i] = masked[i + 1] = ' ';
            ++i;
            blockComment = true;
        } else if (c == '"' || c == '\'') {
            masked[i] = ' ';
            quote = c;
        }
    }
    return masked;
}

struct IndexedInterfaceMemberAccess {
    std::size_t begin = 0;
    std::size_t end = 0;
    std::size_t subscriptOpen = 0;
    std::size_t subscriptClose = 0;
};

bool findIndexedInterfaceMemberAccess(
    const std::string& source,
    std::string_view interfaceName,
    std::string_view memberName,
    IndexedInterfaceMemberAccess& access,
    std::size_t searchFrom = 0)
{
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = searchFrom;
    while ((pos = clean.find(interfaceName, pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, interfaceName) ||
            isPreprocessorDirectiveLine(clean, pos)) {
            ++pos;
            continue;
        }
        std::size_t cursor = pos + interfaceName.size();
        while (cursor < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[cursor]))) {
            ++cursor;
        }
        if (cursor >= clean.size() || clean[cursor] != '[') {
            pos += interfaceName.size();
            continue;
        }
        const std::size_t open = cursor;
        int depth = 1;
        ++cursor;
        while (cursor < clean.size() && depth > 0) {
            if (clean[cursor] == '[') {
                ++depth;
            } else if (clean[cursor] == ']') {
                --depth;
            }
            ++cursor;
        }
        if (depth != 0) {
            return false;
        }
        const std::size_t close = cursor - 1;
        while (cursor < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[cursor]))) {
            ++cursor;
        }
        if (cursor >= clean.size() || clean[cursor] != '.') {
            pos += interfaceName.size();
            continue;
        }
        ++cursor;
        while (cursor < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[cursor]))) {
            ++cursor;
        }
        if (!sourceHasWordAt(clean, cursor, memberName)) {
            pos += interfaceName.size();
            continue;
        }
        access = {pos, cursor + memberName.size(), open, close};
        return true;
    }
    return false;
}

bool containsIndexedInterfaceMemberAccess(
    const std::string& source,
    std::string_view interfaceName,
    std::string_view memberName)
{
    IndexedInterfaceMemberAccess access;
    return findIndexedInterfaceMemberAccess(
        source, interfaceName, memberName, access);
}

bool rewriteIndexedInterfaceMemberAccess(
    std::string& source,
    std::string_view interfaceName,
    std::string_view memberName,
    std::string_view replacementArray)
{
    bool changed = false;
    IndexedInterfaceMemberAccess access;
    while (findIndexedInterfaceMemberAccess(
               source, interfaceName, memberName, access)) {
        std::string replacement(replacementArray);
        replacement.append(source,
                           access.subscriptOpen,
                           access.subscriptClose - access.subscriptOpen + 1);
        source.replace(access.begin, access.end - access.begin, replacement);
        changed = true;
    }
    return changed;
}

bool containsUnqualifiedCodeIdentifier(const std::string& source,
                                       std::string_view identifier) {
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find(identifier, pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, identifier) ||
            isPreprocessorDirectiveLine(clean, pos)) {
            ++pos;
            continue;
        }
        std::size_t before = pos;
        while (before > 0 &&
               std::isspace(static_cast<unsigned char>(clean[before - 1]))) {
            --before;
        }
        if (before == 0 || clean[before - 1] != '.') {
            return true;
        }
        pos += identifier.size();
    }
    return false;
}

// Removes every `<type> <member>;` declaration from the gl_PerVertex block
// redeclarations in `source` (in or out, arrayed or not). Vulkan-targeted
// glslang has no such member, so a compat shader that lists gl_ClipVertex in
// its block is rejected as "extra members" unless the member is carried as a
// transport instead.
static void stripPerVertexBlockMember(std::string& source,
                                      std::string_view member) {
    std::size_t pos = 0;
    while ((pos = source.find("gl_PerVertex", pos)) != std::string::npos) {
        const std::size_t open = source.find('{', pos);
        if (open == std::string::npos) {
            return;
        }
        const std::size_t close = source.find('}', open);
        if (close == std::string::npos) {
            return;
        }
        const std::string body = source.substr(open + 1, close - open - 1);
        std::string rebuilt;
        std::size_t start = 0;
        while (start < body.size()) {
            const std::size_t semi = body.find(';', start);
            if (semi == std::string::npos) {
                rebuilt.append(body, start, std::string::npos);
                break;
            }
            const std::string_view statement(body.data() + start,
                                             semi - start + 1);
            if (!containsIdentifier(statement, member)) {
                rebuilt.append(statement);
            }
            start = semi + 1;
        }
        source.replace(open + 1, close - open - 1, rebuilt);
        pos = open + 1 + rebuilt.size();
    }
}

// A stage that redeclares `out gl_PerVertex { ... }` may only write the
// members it listed. The synthesized gl_ClipDistance[] writes need the array
// in such a redeclaration, so add it when absent (blocks that already name
// gl_ClipDistance, and stages without a redeclaration, are left alone).
static void ensurePerVertexOutBlockHasClipDistance(std::string& source) {
    std::size_t pos = 0;
    while ((pos = source.find("gl_PerVertex", pos)) != std::string::npos) {
        // Only `out` blocks: look back over whitespace for the storage word.
        std::size_t q = pos;
        while (q > 0 && (source[q - 1] == ' ' || source[q - 1] == '\t')) --q;
        const bool isOut = q >= 3 && source.compare(q - 3, 3, "out") == 0 &&
                           (q == 3 || !isIdentChar(source[q - 4]));
        const std::size_t open = source.find('{', pos);
        if (open == std::string::npos) {
            return;
        }
        const std::size_t close = source.find('}', open);
        if (close == std::string::npos) {
            return;
        }
        if (isOut &&
            !containsIdentifier(std::string_view(source.data() + open,
                                                 close - open),
                                "gl_ClipDistance")) {
            source.insert(close, " float gl_ClipDistance[8]; ");
        }
        pos = source.find('}', open) + 1;
    }
}

// GLSL 1.50 section 7.1 under the compatibility profile (and GLSL 1.40 with
// ARB_compatibility): the gl_PerVertex blocks also carry gl_ClipVertex,
// gl_FrontColor, gl_BackColor, gl_FrontSecondaryColor, gl_BackSecondaryColor,
// gl_TexCoord[] and gl_FogFragCoord, and a stage may redeclare a block that
// lists them. True when `statement` (comments masked, the text before its
// ';') declares one of these members with the built-in's type: the
// invariant qualifier, an interpolation qualifier and a precision qualifier
// may precede the type (GLSL 4.60 section 7.5 lets a redeclaration add the
// first two), and gl_TexCoord takes one dimension that is empty,
// gl_MaxTextureCoords, or a literal from 1 to 8 (the value of
// gl_MaxTextureCoords here).
bool isCompatibilityPerVertexMember(std::string_view statement) {
    std::vector<std::string_view> tokens;
    for (std::size_t i = 0; i < statement.size();) {
        if (std::isspace(static_cast<unsigned char>(statement[i]))) {
            ++i;
            continue;
        }
        std::size_t j = i + 1;
        if (isIdentChar(statement[i])) {
            while (j < statement.size() && isIdentChar(statement[j])) {
                ++j;
            }
        }
        tokens.push_back(statement.substr(i, j - i));
        i = j;
    }
    static constexpr std::string_view kQualifiers[] = {
        "invariant", "flat", "smooth", "noperspective",
        "highp", "mediump", "lowp"};
    std::size_t t = 0;
    for (bool qualifier = true; qualifier && t < tokens.size();) {
        qualifier = false;
        for (std::string_view q : kQualifiers) {
            if (tokens[t] == q) {
                qualifier = true;
                ++t;
                break;
            }
        }
    }
    if (t + 2 > tokens.size()) {
        return false;
    }
    const std::string_view type = tokens[t];
    const std::string_view name = tokens[t + 1];
    const std::size_t rest = tokens.size() - (t + 2);
    if (name == "gl_FogFragCoord") {
        return type == "float" && rest == 0;
    }
    if (type != "vec4") {
        return false;
    }
    if (name == "gl_ClipVertex" || name == "gl_FrontColor" ||
        name == "gl_BackColor" || name == "gl_FrontSecondaryColor" ||
        name == "gl_BackSecondaryColor") {
        return rest == 0;
    }
    if (name != "gl_TexCoord") {
        return false;
    }
    if (rest == 2) {
        return tokens[t + 2] == "[" && tokens[t + 3] == "]";
    }
    if (rest != 3 || tokens[t + 2] != "[" || tokens[t + 4] != "]") {
        return false;
    }
    const std::string_view size = tokens[t + 3];
    if (size == "gl_MaxTextureCoords") {
        return true;
    }
    return size.size() == 1 && size[0] >= '1' && size[0] <= '8';
}

// The extent of the redeclaration whose block name is at `namePos` and whose
// body closes at `close` (comments masked), when it has the form the stage
// may declare: `in gl_PerVertex { ... } gl_in[...];` in a geometry or
// tessellation stage, `out gl_PerVertex { ... };` in a vertex, geometry or
// tessellation evaluation stage, `out gl_PerVertex { ... } gl_out[...];` in
// a tessellation control stage, with nothing before the storage word on its
// statement.
bool perVertexRedeclarationExtent(const std::string& masked,
                                  std::size_t namePos, std::size_t close,
                                  GLenum stage, std::size_t& declStart,
                                  std::size_t& declEnd) {
    auto isBlank = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    };
    std::size_t q = namePos;
    while (q > 0 && isBlank(masked[q - 1])) {
        --q;
    }
    const std::size_t wordEnd = q;
    while (q > 0 && isIdentChar(masked[q - 1])) {
        --q;
    }
    const std::string_view storage(masked.data() + q, wordEnd - q);
    if (storage != "in" && storage != "out") {
        return false;
    }
    std::size_t before = q;
    while (before > 0 &&
           (masked[before - 1] == ' ' || masked[before - 1] == '\t')) {
        --before;
    }
    if (before > 0 && masked[before - 1] != '\n' &&
        masked[before - 1] != '\r' && masked[before - 1] != ';' &&
        masked[before - 1] != '}' && masked[before - 1] != '{') {
        return false;
    }
    std::size_t p = close + 1;
    while (p < masked.size() && isBlank(masked[p])) {
        ++p;
    }
    const std::size_t instanceStart = p;
    while (p < masked.size() && isIdentChar(masked[p])) {
        ++p;
    }
    const std::string_view instance(masked.data() + instanceStart,
                                    p - instanceStart);
    while (p < masked.size() && isBlank(masked[p])) {
        ++p;
    }
    if (!instance.empty()) {
        if (p >= masked.size() || masked[p] != '[') {
            return false;
        }
        const std::size_t dimensionClose = masked.find(']', p);
        if (dimensionClose == std::string::npos) {
            return false;
        }
        p = dimensionClose + 1;
        while (p < masked.size() && isBlank(masked[p])) {
            ++p;
        }
    }
    if (p >= masked.size() || masked[p] != ';') {
        return false;
    }
    bool legal = false;
    if (storage == "in") {
        legal = instance == "gl_in" &&
                (stage == GL_GEOMETRY_SHADER ||
                 stage == GL_TESS_CONTROL_SHADER ||
                 stage == GL_TESS_EVALUATION_SHADER);
    } else if (stage == GL_TESS_CONTROL_SHADER) {
        legal = instance == "gl_out";
    } else {
        legal = instance.empty() &&
                (stage == GL_VERTEX_SHADER || stage == GL_GEOMETRY_SHADER ||
                 stage == GL_TESS_EVALUATION_SHADER);
    }
    if (!legal) {
        return false;
    }
    declStart = q;
    declEnd = p + 1;
    return true;
}

// The front end compiles these sources as core shaders, whose gl_PerVertex
// has none of the compatibility members: it refuses them as extra members,
// and a block left without members as a syntax error. The legacy bridges
// carry the members instead, so every member isCompatibilityPerVertexMember
// accepts is removed from a redeclared gl_PerVertex block, and a
// redeclaration those removals leave without members is removed whole when
// perVertexRedeclarationExtent accepts its form: the stage then keeps the
// built-in block. A block of another form keeps all its members for the
// front end to judge. Removed text becomes blanks, so line numbers hold.
void stripCompatibilityPerVertexMembers(std::string& source, GLenum stage) {
    const std::string masked = maskCommentsAndStrings(source);
    auto blank = [&source](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end && i < source.size(); ++i) {
            if (source[i] != '\n' && source[i] != '\r') {
                source[i] = ' ';
            }
        }
    };
    constexpr std::string_view kBlockName = "gl_PerVertex";
    std::size_t pos = 0;
    while ((pos = masked.find(kBlockName, pos)) != std::string::npos) {
        const std::size_t namePos = pos;
        pos += kBlockName.size();
        if (!sourceHasWordAt(masked, namePos, kBlockName)) {
            continue;
        }
        std::size_t open = pos;
        while (open < masked.size() &&
               std::isspace(static_cast<unsigned char>(masked[open]))) {
            ++open;
        }
        if (open >= masked.size() || masked[open] != '{') {
            continue;
        }
        const std::size_t close = masked.find('}', open);
        if (close == std::string::npos) {
            return;
        }
        std::vector<std::pair<std::size_t, std::size_t>> compatMembers;
        std::size_t memberCount = 0;
        bool trailingText = false;
        for (std::size_t start = open + 1; start < close;) {
            const std::size_t semicolon = masked.find(';', start);
            if (semicolon == std::string::npos || semicolon > close) {
                for (std::size_t i = start; i < close; ++i) {
                    if (!std::isspace(static_cast<unsigned char>(masked[i]))) {
                        trailingText = true;
                    }
                }
                break;
            }
            ++memberCount;
            if (isCompatibilityPerVertexMember(std::string_view(masked).substr(
                    start, semicolon - start))) {
                compatMembers.emplace_back(start, semicolon + 1);
            }
            start = semicolon + 1;
        }
        pos = close + 1;
        if (compatMembers.empty()) {
            continue;
        }
        if (compatMembers.size() == memberCount && !trailingText) {
            std::size_t declStart = 0;
            std::size_t declEnd = 0;
            if (perVertexRedeclarationExtent(masked, namePos, close, stage,
                                             declStart, declEnd)) {
                blank(declStart, declEnd);
                pos = declEnd;
            }
            continue;
        }
        for (const auto& member : compatMembers) {
            blank(member.first, member.second);
        }
    }
}

std::string legacyColorTransportName(std::string_view baseName,
                                     std::string_view destination) {
    std::string name(baseName);
    name.append("To").append(destination);
    return name;
}

struct GeometryShader4DirectiveRecord {
    std::size_t hash = 0;
    std::size_t lineEnd = 0;
    GeometryShader4DirectiveMode mode = GeometryShader4DirectiveMode::Absent;
};

std::vector<GeometryShader4DirectiveRecord> collectGeometryShader4Directives(
    std::string_view source)
{
    const std::string masked = maskCommentsAndStrings(source);
    std::vector<GeometryShader4DirectiveRecord> records;
    std::size_t lineStart = 0;
    while (lineStart < masked.size()) {
        const std::size_t newline = masked.find('\n', lineStart);
        const std::size_t lineEnd = newline == std::string::npos
            ? masked.size() : newline;
        std::size_t pos = lineStart;
        while (pos < lineEnd &&
               (masked[pos] == ' ' || masked[pos] == '\t' ||
                masked[pos] == '\r')) {
            ++pos;
        }
        if (pos < lineEnd && masked[pos] == '#') {
            const std::size_t hash = pos++;
            while (pos < lineEnd &&
                   (masked[pos] == ' ' || masked[pos] == '\t')) {
                ++pos;
            }
            std::string_view directive;
            if (readIdentifier(masked, pos, &directive) &&
                directive == "extension") {
                while (pos < lineEnd &&
                       std::isspace(static_cast<unsigned char>(masked[pos]))) {
                    ++pos;
                }
                std::string_view extension;
                if (readIdentifier(masked, pos, &extension) &&
                    extension == "GL_ARB_geometry_shader4") {
                    while (pos < lineEnd &&
                           std::isspace(static_cast<unsigned char>(masked[pos]))) {
                        ++pos;
                    }
                    if (pos < lineEnd && masked[pos] == ':') {
                        ++pos;
                        while (pos < lineEnd &&
                               std::isspace(static_cast<unsigned char>(masked[pos]))) {
                            ++pos;
                        }
                        std::string_view behavior;
                        if (readIdentifier(masked, pos, &behavior)) {
                            GeometryShader4DirectiveMode mode =
                                GeometryShader4DirectiveMode::Absent;
                            if (behavior == "disable") {
                                mode = GeometryShader4DirectiveMode::Disable;
                            } else if (behavior == "warn") {
                                mode = GeometryShader4DirectiveMode::Warn;
                            } else if (behavior == "enable") {
                                mode = GeometryShader4DirectiveMode::Enable;
                            } else if (behavior == "require") {
                                mode = GeometryShader4DirectiveMode::Require;
                            }
                            if (mode != GeometryShader4DirectiveMode::Absent) {
                                records.push_back({hash, lineEnd, mode});
                            }
                        }
                    }
                }
            }
        }
        if (newline == std::string::npos) {
            break;
        }
        lineStart = newline + 1;
    }
    return records;
}

std::size_t geometryShader4PreambleOffset(const std::string& source) {
    const std::string masked = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while (pos < masked.size()) {
        while (pos < masked.size() &&
               std::isspace(static_cast<unsigned char>(masked[pos]))) {
            ++pos;
        }
        if (pos >= masked.size() || masked[pos] != '#') {
            break;
        }
        const std::size_t eol = source.find('\n', pos);
        pos = eol == std::string::npos ? source.size() : eol + 1;
    }
    return pos;
}

bool replaceGeometryShader4VaryingStorage(std::string& source) {
    bool changed = false;
    std::size_t pos = 0;
    while (pos < source.size()) {
        if (isPreprocessorDirectiveLine(source, pos)) {
            pos = skipPreprocessorDirective(source, pos);
            continue;
        }
        if (source.compare(pos, 2, "//") == 0) {
            pos = skipLineComment(source, pos);
            continue;
        }
        if (source.compare(pos, 2, "/*") == 0) {
            pos = skipBlockComment(source, pos);
            continue;
        }
        if (source[pos] == '"' || source[pos] == '\'') {
            pos = skipStringLiteral(source, pos);
            continue;
        }
        if (!sourceHasWordAt(source, pos, "varying")) {
            ++pos;
            continue;
        }
        std::size_t next = pos + std::strlen("varying");
        if (!skipWhitespaceAndComments(source, next) ||
            (!sourceHasWordAt(source, next, "in") &&
             !sourceHasWordAt(source, next, "out"))) {
            pos += std::strlen("varying");
            continue;
        }
        source.replace(pos, std::strlen("varying"),
                       std::strlen("varying"), ' ');
        changed = true;
        pos = next;
    }
    return changed;
}

// On a #define line, the offset where the replacement text starts (after
// the macro name and a function-like macro's parameter list); npos on any
// other line. `masked` is comment- and string-masked text.
std::size_t defineReplacementStart(const std::string& masked,
                                   std::size_t pos) {
    std::size_t i = masked.rfind('\n', pos);
    i = (i == std::string::npos) ? 0 : i + 1;
    while (i < masked.size() &&
           (masked[i] == ' ' || masked[i] == '\t' || masked[i] == '\r')) {
        ++i;
    }
    if (i >= masked.size() || masked[i] != '#') {
        return std::string::npos;
    }
    ++i;
    while (i < masked.size() && (masked[i] == ' ' || masked[i] == '\t')) {
        ++i;
    }
    if (!sourceHasWordAt(masked, i, "define")) {
        return std::string::npos;
    }
    i += sizeof("define") - 1;
    while (i < masked.size() && (masked[i] == ' ' || masked[i] == '\t')) {
        ++i;
    }
    while (i < masked.size() && isIdentChar(masked[i])) {
        ++i;
    }
    if (i < masked.size() && masked[i] == '(') {
        while (i < masked.size() && masked[i] != ')' && masked[i] != '\n') {
            ++i;
        }
        if (i < masked.size() && masked[i] == ')') {
            ++i;
        }
    }
    return i;
}

// GL_EXT_gpu_shader4 (its changes to GLSL 1.10 sections 4.3 and 4.3.6): a
// fragment shader declares an output with `varying out`. The global
// `varying` -> `in` rewrite would make the pair `in out`; blank the
// `varying` of each pair first (same length, so offsets and line numbers
// hold). Only at global scope, like that rewrite, in code and in #define
// replacement text, never a macro's own name; on a directive line the pair
// must sit on that line.
bool blankVaryingBeforeOut(std::string& source) {
    const std::string masked = maskCommentsAndStrings(source);
    constexpr std::size_t kVaryingLen = sizeof("varying") - 1;
    bool changed = false;
    int depth = 0;
    std::size_t pos = 0;
    while (pos < masked.size()) {
        const char c = masked[pos];
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            if (depth > 0) {
                --depth;
            }
        } else if (depth == 0 && sourceHasWordAt(masked, pos, "varying")) {
            bool usable = true;
            std::size_t limit = masked.size();
            if (isPreprocessorDirectiveLine(masked, pos)) {
                const std::size_t body = defineReplacementStart(masked, pos);
                usable = body != std::string::npos && pos >= body;
                const std::size_t eol = masked.find('\n', pos);
                limit = eol == std::string::npos ? masked.size() : eol;
            }
            std::size_t next = pos + kVaryingLen;
            while (next < limit &&
                   std::isspace(static_cast<unsigned char>(masked[next]))) {
                ++next;
            }
            if (usable && next < limit &&
                sourceHasWordAt(masked, next, "out")) {
                source.replace(pos, kVaryingLen, kVaryingLen, ' ');
                changed = true;
            }
            pos += kVaryingLen;
            continue;
        }
        ++pos;
    }
    return changed;
}

// GL_EXT_gpu_shader4 lets `centroid` and `noperspective` stand in either
// order before `varying` (its change to GLSL 1.10 section 4.3.6). The
// front end compiles the source at a later version, where the
// interpolation qualifier must precede `centroid in` / `centroid out` (GLSL
// 1.30 and 1.40 sections 4.3 and 4.7; any order only from 4.20). Swap the
// two words of a global `centroid noperspective varying` in code: the same
// length, the text between them kept.
bool putNoperspectiveBeforeCentroid(std::string& source) {
    const std::string masked = maskCommentsAndStrings(source);
    constexpr std::size_t kCentroidLen = sizeof("centroid") - 1;
    constexpr std::size_t kNoperspectiveLen = sizeof("noperspective") - 1;
    bool changed = false;
    int depth = 0;
    for (std::size_t pos = 0; pos < masked.size(); ++pos) {
        const char c = masked[pos];
        if (c == '{') {
            ++depth;
            continue;
        }
        if (c == '}') {
            if (depth > 0) {
                --depth;
            }
            continue;
        }
        if (depth != 0 || !sourceHasWordAt(masked, pos, "centroid") ||
            isPreprocessorDirectiveLine(masked, pos)) {
            continue;
        }
        std::size_t second = pos + kCentroidLen;
        while (second < masked.size() &&
               std::isspace(static_cast<unsigned char>(masked[second]))) {
            ++second;
        }
        if (!sourceHasWordAt(masked, second, "noperspective")) {
            continue;
        }
        std::size_t third = second + kNoperspectiveLen;
        while (third < masked.size() &&
               std::isspace(static_cast<unsigned char>(masked[third]))) {
            ++third;
        }
        if (!sourceHasWordAt(masked, third, "varying")) {
            continue;
        }
        const std::string between =
            source.substr(pos + kCentroidLen, second - pos - kCentroidLen);
        source.replace(pos, second + kNoperspectiveLen - pos,
                       std::string("noperspective") + between + "centroid");
        changed = true;
        pos = second + kNoperspectiveLen - 1;
    }
    return changed;
}

bool findGlobalStorageDeclaration(const std::string& clean,
                                  std::size_t identifierPos,
                                  std::size_t& statementStart,
                                  std::size_t& semicolon) {
    int braceDepth = 0;
    statementStart = 0;
    for (std::size_t pos = 0; pos < identifierPos;) {
        if (isPreprocessorDirectiveLine(clean, pos)) {
            const std::size_t next = skipPreprocessorDirective(clean, pos);
            if (next > identifierPos) {
                return false;
            }
            if (braceDepth == 0) {
                statementStart = next;
            }
            pos = next;
            continue;
        }

        if (clean[pos] == '{') {
            if (braceDepth == 0) {
                statementStart = pos + 1;
            }
            ++braceDepth;
        } else if (clean[pos] == '}') {
            if (braceDepth == 0) {
                return false;
            }
            --braceDepth;
            if (braceDepth == 0) {
                statementStart = pos + 1;
            }
        } else if (clean[pos] == ';' && braceDepth == 0) {
            statementStart = pos + 1;
        }
        ++pos;
    }
    if (braceDepth != 0) {
        return false;
    }

    int parenDepth = 0;
    int bracketDepth = 0;
    bool hasStorageQualifier = false;
    bool hasAssignmentBeforeIdentifier = false;
    for (std::size_t pos = statementStart; pos < clean.size();) {
        if (isPreprocessorDirectiveLine(clean, pos)) {
            return false;
        }

        const char c = clean[pos];
        if (c == '(') {
            ++parenDepth;
        } else if (c == ')') {
            if (parenDepth == 0) {
                return false;
            }
            --parenDepth;
        } else if (c == '[') {
            ++bracketDepth;
        } else if (c == ']') {
            if (bracketDepth == 0) {
                return false;
            }
            --bracketDepth;
        } else if (c == '{' || c == '}') {
            return false;
        }

        const bool atTopLevel = parenDepth == 0 && bracketDepth == 0;
        if (pos < identifierPos && atTopLevel) {
            if (c == '=') {
                hasAssignmentBeforeIdentifier = true;
            }
            hasStorageQualifier = hasStorageQualifier ||
                sourceHasWordAt(clean, pos, "varying") ||
                sourceHasWordAt(clean, pos, "attribute") ||
                sourceHasWordAt(clean, pos, "in") ||
                sourceHasWordAt(clean, pos, "out");
        }
        if (pos == identifierPos &&
            (!atTopLevel || !hasStorageQualifier ||
             hasAssignmentBeforeIdentifier)) {
            return false;
        }
        if (pos > identifierPos && c == ';' && atTopLevel) {
            semicolon = pos;
            return true;
        }
        ++pos;
    }
    return false;
}

bool eraseGlobalStorageDeclaration(std::string& source,
                                   const char* identifier) {
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find(identifier, pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, identifier)) {
            ++pos;
            continue;
        }
        std::size_t statementStart = 0;
        std::size_t semicolon = 0;
        if (!findGlobalStorageDeclaration(clean, pos, statementStart,
                                          semicolon)) {
            pos += std::strlen(identifier);
            continue;
        }
        for (std::size_t i = statementStart; i <= semicolon; ++i) {
            if (source[i] != '\n') source[i] = ' ';
        }
        return true;
    }
    return false;
}

// GLSL 1.10 §7.6 (and the compatibility profiles after it) let a shader
// redeclare gl_TexCoord: `vec4 gl_TexCoord[N]` under a varying / in / out
// storage word, N a literal no larger than gl_MaxTextureCoords (8, the
// bridge's slot count), the constant itself, or left out. Exactly such a
// redeclaration is erased — the preamble's bridge array takes its place.
// Every other shape (another type, a second dimension, an oversized or
// arbitrary size) stays for the front end to reject. Returns true when a
// declaration was erased.
static bool eraseLegalTexCoordRedeclaration(std::string& source) {
    const std::string clean = maskCommentsAndStrings(source);
    const std::string_view name = "gl_TexCoord";
    std::size_t pos = 0;
    while ((pos = clean.find(name, pos)) != std::string::npos) {
        std::size_t statementStart = 0;
        std::size_t semicolon = 0;
        if (!sourceHasWordAt(clean, pos, name) ||
            !findGlobalStorageDeclaration(clean, pos, statementStart,
                                          semicolon)) {
            pos += name.size();
            continue;
        }
        // Before the name: qualifier words, then the type word.
        std::vector<std::string_view> words;
        for (std::size_t i = statementStart; i < pos;) {
            if (isIdentChar(clean[i])) {
                std::size_t j = i;
                while (j < pos && isIdentChar(clean[j])) ++j;
                words.emplace_back(clean.data() + i, j - i);
                i = j;
            } else {
                ++i;
            }
        }
        bool legal = !words.empty() && words.back() == "vec4";
        for (std::size_t w = 0; legal && w + 1 < words.size(); ++w) {
            const std::string_view q = words[w];
            legal = q == "varying" || q == "in" || q == "out" ||
                    q == "centroid" || q == "flat" || q == "smooth" ||
                    q == "noperspective" || q == "invariant" ||
                    q == "highp" || q == "mediump" || q == "lowp";
        }
        // After the name, up to the semicolon: exactly one bracket group.
        auto trim = [](std::string_view s) {
            while (!s.empty() &&
                   std::isspace(static_cast<unsigned char>(s.front()))) {
                s.remove_prefix(1);
            }
            while (!s.empty() &&
                   std::isspace(static_cast<unsigned char>(s.back()))) {
                s.remove_suffix(1);
            }
            return s;
        };
        const std::string_view tail = trim(std::string_view(
            clean.data() + pos + name.size(),
            semicolon - (pos + name.size())));
        if (legal) {
            legal = tail.size() >= 2 && tail.front() == '[' &&
                    tail.back() == ']' &&
                    tail.find('[', 1) == std::string_view::npos;
        }
        if (legal) {
            const std::string_view size = trim(tail.substr(1, tail.size() - 2));
            if (!size.empty() && size != "gl_MaxTextureCoords") {
                unsigned value = 0;
                bool digits = true;
                for (char c : size) {
                    if (!std::isdigit(static_cast<unsigned char>(c))) {
                        digits = false;
                        break;
                    }
                    value = value * 10 + static_cast<unsigned>(c - '0');
                    if (value > 64) break;
                }
                legal = digits && value >= 1 && value <= 8;
            }
        }
        if (!legal) {
            pos += name.size();
            continue;
        }
        for (std::size_t i = statementStart; i <= semicolon; ++i) {
            if (source[i] != '\n') source[i] = ' ';
        }
        return true;
    }
    return false;
}

std::string globalStorageInterpolationQualifier(
    const std::string& source,
    const char* identifier)
{
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find(identifier, pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, identifier)) {
            ++pos;
            continue;
        }
        std::size_t statementStart = 0;
        std::size_t semicolon = 0;
        if (!findGlobalStorageDeclaration(clean, pos, statementStart,
                                          semicolon)) {
            pos += std::strlen(identifier);
            continue;
        }
        const std::string_view statement(
            clean.data() + statementStart, semicolon - statementStart);
        // A legacy color may carry one interpolation qualifier. Preserve
        // exactly the semantic qualifier; storage and type are rebuilt by
        // the internal front/back declarations.
        for (const char* qualifier : {"flat", "smooth", "noperspective"}) {
            if (containsIdentifier(statement, qualifier)) {
                return qualifier;
            }
        }
        return {};
    }
    return {};
}

// True when the identifier appears somewhere other than inside a global
// storage declaration statement — the §4.3.7 notion of "statically used".
// A bare redeclaration (e.g. `flat varying vec4 gl_Color;`) is not a use.
bool identifierUsedOutsideGlobalDeclaration(const std::string& source,
                                            const char* identifier) {
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find(identifier, pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, identifier) ||
            isPreprocessorDirectiveLine(clean, pos)) {
            ++pos;
            continue;
        }
        std::size_t statementStart = 0;
        std::size_t semicolon = 0;
        if (findGlobalStorageDeclaration(clean, pos, statementStart,
                                         semicolon)) {
            pos += std::strlen(identifier);
            continue;
        }
        return true;
    }
    return false;
}

bool parseSimpleGeometryShader4Integer(std::string_view expression,
                                       int& value);

int provisionalGeometryShader4VerticesIn(std::string_view source) {
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find("varying", pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, "varying")) {
            ++pos;
            continue;
        }
        std::size_t scan = pos + std::strlen("varying");
        while (scan < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[scan]))) {
            ++scan;
        }
        if (!sourceHasWordAt(clean, scan, "in")) {
            pos += std::strlen("varying");
            continue;
        }
        const std::size_t semicolon = clean.find(';', scan);
        const std::size_t open = clean.find('[', scan);
        if (open == std::string::npos ||
            (semicolon != std::string::npos && open > semicolon)) {
            pos += std::strlen("varying");
            continue;
        }
        const std::size_t close = clean.find(']', open + 1);
        if (close == std::string::npos) break;
        const std::string_view extent = trimAscii(
            std::string_view(clean).substr(open + 1, close - open - 1));
        if (extent.empty()) return 6;
        int parsed = 0;
        if (parseSimpleGeometryShader4Integer(extent, parsed) &&
            (parsed == 1 || parsed == 2 || parsed == 3 ||
             parsed == 4 || parsed == 6)) {
            return parsed;
        }
        pos = close + 1;
    }
    return 3;
}

GLenum geometryShader4InputTypeForVertexCount(int vertices) {
    switch (vertices) {
        case 1: return GL_POINTS;
        case 2: return GL_LINES;
        case 4: return GL_LINES_ADJACENCY;
        case 6: return GL_TRIANGLES_ADJACENCY;
        default: return GL_TRIANGLES;
    }
}

bool parseSimpleGeometryShader4Integer(std::string_view expression,
                                       int& value) {
    expression = trimAscii(expression);
    int sign = 1;
    if (!expression.empty() && (expression.front() == '+' || expression.front() == '-')) {
        if (expression.front() == '-') sign = -1;
        expression.remove_prefix(1);
        expression = trimAscii(expression);
    }
    if (expression.empty()) return false;
    int base = 0;
    if (expression.substr(0, std::strlen("gl_MaxClipDistances")) ==
        "gl_MaxClipDistances") {
        base = 8;
        expression.remove_prefix(std::strlen("gl_MaxClipDistances"));
    } else {
        std::size_t digits = 0;
        while (digits < expression.size() &&
               std::isdigit(static_cast<unsigned char>(expression[digits]))) {
            ++digits;
        }
        if (digits == 0) return false;
        base = std::atoi(std::string(expression.substr(0, digits)).c_str());
        expression.remove_prefix(digits);
    }
    expression = trimAscii(expression);
    if (!expression.empty()) {
        const char op = expression.front();
        if (op != '+' && op != '-') return false;
        expression.remove_prefix(1);
        expression = trimAscii(expression);
        std::size_t digits = 0;
        while (digits < expression.size() &&
               std::isdigit(static_cast<unsigned char>(expression[digits]))) {
            ++digits;
        }
        if (digits == 0 || !trimAscii(expression.substr(digits)).empty()) {
            return false;
        }
        const int rhs = std::atoi(std::string(expression.substr(0, digits)).c_str());
        base = op == '+' ? base + rhs : base - rhs;
    }
    value = sign * base;
    return true;
}

struct GeometryShader4ClipDistanceDecl {
    bool present = false;
    std::size_t storagePos = std::string::npos;
    int outerSize = 0;
    int innerSize = 0;
};

GeometryShader4ClipDistanceDecl findGeometryShader4ClipDistanceDecl(
    const std::string& source)
{
    GeometryShader4ClipDistanceDecl result;
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t name = 0;
    while ((name = clean.find("gl_ClipDistanceIn", name)) != std::string::npos) {
        if (!sourceHasWordAt(clean, name, "gl_ClipDistanceIn")) {
            ++name;
            continue;
        }
        std::size_t stmtStart = name;
        while (stmtStart > 0 && clean[stmtStart - 1] != ';' &&
               clean[stmtStart - 1] != '{' && clean[stmtStart - 1] != '}') {
            --stmtStart;
        }
        std::size_t scan = stmtStart;
        std::size_t inPos = std::string::npos;
        bool sawFloat = false;
        while (scan < name) {
            while (scan < name && !isIdentChar(clean[scan])) ++scan;
            const std::size_t begin = scan;
            while (scan < name && isIdentChar(clean[scan])) ++scan;
            if (begin == scan) break;
            const std::string_view token(clean.data() + begin, scan - begin);
            if (token == "in") inPos = begin;
            if (token == "float") sawFloat = true;
        }
        if (inPos == std::string::npos || !sawFloat) {
            name += std::strlen("gl_ClipDistanceIn");
            continue;
        }
        std::size_t p = name + std::strlen("gl_ClipDistanceIn");
        while (p < clean.size() && std::isspace(static_cast<unsigned char>(clean[p]))) ++p;
        int dimensions[2] = {0, 0};
        bool ok = true;
        for (int dim = 0; dim < 2; ++dim) {
            if (p >= clean.size() || clean[p] != '[') { ok = false; break; }
            const std::size_t close = clean.find(']', p + 1);
            if (close == std::string::npos ||
                !parseSimpleGeometryShader4Integer(
                    std::string_view(clean).substr(p + 1, close - p - 1),
                    dimensions[dim])) {
                ok = false;
                break;
            }
            p = close + 1;
            while (p < clean.size() && std::isspace(static_cast<unsigned char>(clean[p]))) ++p;
        }
        if (ok) {
            result.present = true;
            result.storagePos = inPos;
            result.outerSize = dimensions[0];
            result.innerSize = dimensions[1];
        }
        return result;
    }
    return result;
}

bool validateImplicitGeometryShader4ClipDistanceAccess(
    const std::string& source, std::string& diagnostic)
{
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find("gl_ClipDistanceIn", pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, "gl_ClipDistanceIn")) {
            ++pos;
            continue;
        }
        std::size_t p = pos + std::strlen("gl_ClipDistanceIn");
        while (p < clean.size() && std::isspace(static_cast<unsigned char>(clean[p]))) ++p;
        if (p >= clean.size() || clean[p] != '[') {
            diagnostic = "implicit gl_ClipDistanceIn requires constant two-dimensional indexing";
            return false;
        }
        const std::size_t outerClose = clean.find(']', p + 1);
        if (outerClose == std::string::npos) return false;
        p = outerClose + 1;
        while (p < clean.size() && std::isspace(static_cast<unsigned char>(clean[p]))) ++p;
        if (p >= clean.size() || clean[p] != '[') {
            diagnostic = "implicit gl_ClipDistanceIn has an unsized inner array";
            return false;
        }
        const std::size_t innerClose = clean.find(']', p + 1);
        int innerIndex = 0;
        if (innerClose == std::string::npos ||
            !parseSimpleGeometryShader4Integer(
                std::string_view(clean).substr(p + 1, innerClose - p - 1),
                innerIndex)) {
            diagnostic = "implicit gl_ClipDistanceIn requires a constant inner index";
            return false;
        }
        if (innerIndex < 0 || innerIndex >= 8) {
            diagnostic = "gl_ClipDistanceIn inner index exceeds gl_MaxClipDistances";
            return false;
        }
        pos = innerClose + 1;
    }
    return true;
}

}  // namespace

bool glslSourceEnablesExtension(const std::string& source,
                                std::string_view name)
{
    return effectiveExtensionEnabled(source, name, false);
}

GeometryShader4DirectiveState scanGeometryShader4Directive(
    std::string_view source)
{
    GeometryShader4DirectiveState result;
    for (const auto& record : collectGeometryShader4Directives(source)) {
        result.present = true;
        result.mode = record.mode;
    }
    return result;
}

GeometryShader4SourceLayout parseGeometryShader4SourceLayout(
    std::string_view source)
{
    GeometryShader4SourceLayout result;
    const std::string clean = maskCommentsAndStrings(source);
    auto fail = [&](const std::string& message) {
        result.valid = false;
        result.diagnostic = message;
    };
    auto setInput = [&](GLenum value) {
        if (result.hasInputType && result.inputType != value) {
            fail("conflicting geometry shader input layout declarations");
        } else {
            result.hasInputType = true;
            result.inputType = value;
        }
    };
    auto setOutput = [&](GLenum value) {
        if (result.hasOutputType && result.outputType != value) {
            fail("conflicting geometry shader output layout declarations");
        } else {
            result.hasOutputType = true;
            result.outputType = value;
        }
    };
    std::size_t pos = 0;
    while (result.valid &&
           (pos = clean.find("layout", pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, "layout")) {
            ++pos;
            continue;
        }
        std::size_t open = pos + std::strlen("layout");
        while (open < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[open]))) ++open;
        if (open >= clean.size() || clean[open] != '(') {
            pos += std::strlen("layout");
            continue;
        }
        int depth = 1;
        std::size_t close = open + 1;
        while (close < clean.size() && depth > 0) {
            if (clean[close] == '(') ++depth;
            else if (clean[close] == ')') --depth;
            ++close;
        }
        if (depth != 0) {
            fail("unterminated geometry shader layout declaration");
            break;
        }
        const std::size_t closeParen = close - 1;
        std::size_t storage = close;
        while (storage < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[storage]))) ++storage;
        const bool isInput = sourceHasWordAt(clean, storage, "in");
        const bool isOutput = sourceHasWordAt(clean, storage, "out");
        if (!isInput && !isOutput) {
            pos = close;
            continue;
        }
        std::string_view inner(clean.data() + open + 1,
                               closeParen - open - 1);
        std::size_t itemStart = 0;
        while (itemStart <= inner.size() && result.valid) {
            const std::size_t comma = inner.find(',', itemStart);
            std::string_view item = trimAscii(inner.substr(
                itemStart, comma == std::string_view::npos
                    ? inner.size() - itemStart : comma - itemStart));
            const std::size_t equals = item.find('=');
            const std::string_view name = trimAscii(item.substr(0, equals));
            if (isInput) {
                if (name == "points") setInput(GL_POINTS);
                else if (name == "lines") setInput(GL_LINES);
                else if (name == "lines_adjacency") setInput(GL_LINES_ADJACENCY);
                else if (name == "triangles") setInput(GL_TRIANGLES);
                else if (name == "triangles_adjacency") setInput(GL_TRIANGLES_ADJACENCY);
            }
            if (isOutput) {
                if (name == "points") setOutput(GL_POINTS);
                else if (name == "line_strip") setOutput(GL_LINE_STRIP);
                else if (name == "triangle_strip") setOutput(GL_TRIANGLE_STRIP);
                else if (name == "max_vertices") {
                    int parsed = 0;
                    if (equals == std::string_view::npos ||
                        !parseSimpleGeometryShader4Integer(
                            item.substr(equals + 1), parsed) || parsed <= 0) {
                        fail("invalid geometry shader max_vertices layout");
                    } else if (result.hasVerticesOut &&
                               result.verticesOut != parsed) {
                        fail("conflicting geometry shader max_vertices declarations");
                    } else {
                        result.hasVerticesOut = true;
                        result.verticesOut = parsed;
                    }
                }
            }
            if (comma == std::string_view::npos) break;
            itemStart = comma + 1;
        }
        pos = close;
    }
    return result;
}

GeometryShader4RewriteResult rewriteGeometryShader4Source(
    std::string_view source,
    const GeometryShader4LinkPlan& plan)
{
    GeometryShader4RewriteResult result;
    result.source.assign(source.begin(), source.end());
    result.directive = scanGeometryShader4Directive(source);
    if (!result.directive.active() || !plan.active) {
        return result;
    }
    if (plan.verticesIn <= 0 || plan.verticesOut <= 0) {
        result.valid = false;
        result.diagnostic = "ARB geometry shader link plan has zero effective vertices";
        return result;
    }
    int effectiveVerticesIn = plan.verticesIn;
    GLenum effectiveInputType = plan.inputType;
    if (plan.materializedInputCapacity > plan.verticesIn &&
        !plan.inputFromSource) {
        effectiveVerticesIn = provisionalGeometryShader4VerticesIn(source);
        effectiveInputType = geometryShader4InputTypeForVertexCount(
            effectiveVerticesIn);
    }
    const int materializedInputCapacity =
        plan.materializedInputCapacity > 0
            ? plan.materializedInputCapacity
            : effectiveVerticesIn;

    const GeometryShader4SourceLayout layout =
        parseGeometryShader4SourceLayout(source);
    if (!layout.valid) {
        result.valid = false;
        result.diagnostic = layout.diagnostic;
        return result;
    }

    for (const auto& record : collectGeometryShader4Directives(result.source)) {
        if (record.hash + 1 < record.lineEnd) {
            result.source[record.hash] = '/';
            result.source[record.hash + 1] = '/';
        }
    }

    const std::string masked = maskCommentsAndStrings(result.source);
    std::size_t version = 0;
    bool replacedVersion = false;
    while ((version = masked.find('#', version)) != std::string::npos) {
        std::size_t p = version + 1;
        while (p < masked.size() &&
               (masked[p] == ' ' || masked[p] == '\t')) ++p;
        if (sourceHasWordAt(masked, p, "version")) {
            const std::size_t eol = result.source.find('\n', version);
            const std::size_t end = eol == std::string::npos
                ? result.source.size() : eol;
            result.source.replace(version, end - version, "#version 460 core");
            replacedVersion = true;
            break;
        }
        ++version;
    }
    if (!replacedVersion) {
        result.source.insert(0, "#version 460 core\n");
    }

    replaceGeometryShader4VaryingStorage(result.source);
    replaceCodeIdentifier(result.source, "gl_VerticesIn",
                          std::to_string(effectiveVerticesIn));

    const bool usesPositionIn =
        containsCodeIdentifier(result.source, "gl_PositionIn");
    const bool usesPointSizeIn =
        containsCodeIdentifier(result.source, "gl_PointSizeIn");
    const bool usesClipVertexIn =
        containsCodeIdentifier(result.source, "gl_ClipVertexIn");
    const bool usesFrontColorIn =
        containsCodeIdentifier(result.source, "gl_FrontColorIn");
    const bool usesBackColorIn =
        containsCodeIdentifier(result.source, "gl_BackColorIn");
    const bool usesFrontSecondaryColorIn =
        containsCodeIdentifier(result.source, "gl_FrontSecondaryColorIn");
    const bool usesBackSecondaryColorIn =
        containsCodeIdentifier(result.source, "gl_BackSecondaryColorIn");
    const bool usesTexCoordIn =
        containsCodeIdentifier(result.source, "gl_TexCoordIn");
    const bool usesFogFragCoordIn =
        containsCodeIdentifier(result.source, "gl_FogFragCoordIn");
    const bool usesClipDistanceIn =
        containsCodeIdentifier(result.source, "gl_ClipDistanceIn");
    result.legacyInputs.clipVertex = usesClipVertexIn;
    result.legacyInputs.frontColor = usesFrontColorIn;
    result.legacyInputs.backColor = usesBackColorIn;
    result.legacyInputs.frontSecondaryColor = usesFrontSecondaryColorIn;
    result.legacyInputs.backSecondaryColor = usesBackSecondaryColorIn;
    result.legacyInputs.texCoord = usesTexCoordIn;
    result.legacyInputs.fogFragCoord = usesFogFragCoordIn;

    const GeometryShader4ClipDistanceDecl clipDecl =
        findGeometryShader4ClipDistanceDecl(result.source);
    int clipDistanceWidth = 8;
    if (clipDecl.present) {
        clipDistanceWidth = clipDecl.innerSize;
        if (clipDecl.outerSize != effectiveVerticesIn) {
            result.valid = false;
            result.diagnostic =
                "gl_ClipDistanceIn outer dimension differs from gl_VerticesIn";
            return result;
        }
        if (clipDistanceWidth <= 0 || clipDistanceWidth > 8) {
            result.valid = false;
            result.diagnostic =
                "gl_ClipDistanceIn width exceeds gl_MaxClipDistances";
            return result;
        }
        result.source.replace(clipDecl.storagePos, 2, "  ");
    } else if (usesClipDistanceIn &&
               !validateImplicitGeometryShader4ClipDistanceAccess(
                   result.source, result.diagnostic)) {
        result.valid = false;
        return result;
    }

    if (usesClipDistanceIn) {
        eraseGlobalStorageDeclaration(result.source, "gl_ClipDistance");
    }
    if (usesTexCoordIn) {
        eraseGlobalStorageDeclaration(result.source, "gl_TexCoordIn");
    }

    if (usesPositionIn) {
        replaceCodeIdentifier(result.source, "gl_PositionIn",
                              "appgl_PositionIn");
    }
    if (usesPointSizeIn) {
        replaceCodeIdentifier(result.source, "gl_PointSizeIn",
                              "appgl_PointSizeIn");
    }
    if (usesClipDistanceIn) {
        replaceCodeIdentifier(result.source, "gl_ClipDistanceIn",
                              "appgl_ClipDistanceIn");
    }
    if (usesClipVertexIn) {
        replaceCodeIdentifier(result.source, "gl_ClipVertexIn",
                              "appgl_ClipVertexIn");
    }
    if (usesFrontColorIn) {
        replaceCodeIdentifier(result.source, "gl_FrontColorIn",
                              "appgl_FrontColorIn");
    }
    if (usesBackColorIn) {
        replaceCodeIdentifier(result.source, "gl_BackColorIn",
                              "appgl_BackColorIn");
    }
    if (usesFrontSecondaryColorIn) {
        replaceCodeIdentifier(result.source, "gl_FrontSecondaryColorIn",
                              "appgl_FrontSecondaryColorIn");
    }
    if (usesBackSecondaryColorIn) {
        replaceCodeIdentifier(result.source, "gl_BackSecondaryColorIn",
                              "appgl_BackSecondaryColorIn");
    }
    if (usesTexCoordIn) {
        replaceCodeIdentifier(result.source, "gl_TexCoordIn",
                              "appgl_TexCoordIn");
    }
    if (usesFogFragCoordIn) {
        replaceCodeIdentifier(result.source, "gl_FogFragCoordIn",
                              "appgl_FogFragCoordIn");
    }

    // Legacy extension texture entry points became the unified core texture
    // family. Keep this list explicit so only code tokens in ARB geometry
    // sources are changed; comments and similarly named helpers stay intact.
    constexpr std::pair<const char*, const char*> textureAliases[] = {
        {"texture1DGradARB", "textureGrad"},
        {"texture1DProjGradARB", "textureProjGrad"},
        {"texture2DGradARB", "textureGrad"},
        {"texture2DProjGradARB", "textureProjGrad"},
        {"texture3DGradARB", "textureGrad"},
        {"texture3DProjGradARB", "textureProjGrad"},
        {"textureCubeGradARB", "textureGrad"},
        {"shadow1DGradARB", "textureGrad"},
        {"shadow1DProjGradARB", "textureProjGrad"},
        {"shadow2DGradARB", "textureGrad"},
        {"shadow2DProjGradARB", "textureProjGrad"},
        {"texture2DRect", "texture"},
        {"texture2DRectProj", "textureProj"},
        {"shadow2DRect", "texture"},
        {"shadow2DRectProj", "textureProj"},
        {"texture1DArray", "texture"},
        {"texture1DArrayLod", "textureLod"},
        {"texture2DArray", "texture"},
        {"texture2DArrayLod", "textureLod"},
        {"shadow1DArray", "texture"},
        {"shadow1DArrayLod", "textureLod"},
        {"shadow2DArray", "texture"},
    };
    for (const auto& [legacyName, coreName] : textureAliases) {
        replaceCodeIdentifier(result.source, legacyName, coreName);
    }
    replaceCodeIdentifier(result.source, "gl_MaxVaryingFloats", "128");

    // Core GLSL removed several fixed-function uniforms that were legal in
    // ARB geometry shaders. Existing matrix/fog/light-source names flow
    // through rewriteCompatShader; declare the remaining aggregate surfaces
    // only when this geometry source actually references them.
    std::string geometryCompatibilityPreamble;
    appendFixedFunctionAggregateBridges(result.source,
                                        geometryCompatibilityPreamble);

    auto inputToken = [](GLenum type) -> const char* {
        switch (type) {
            case GL_POINTS: return "points";
            case GL_LINES: return "lines";
            case GL_LINES_ADJACENCY: return "lines_adjacency";
            case GL_TRIANGLES: return "triangles";
            case GL_TRIANGLES_ADJACENCY: return "triangles_adjacency";
            default: return nullptr;
        }
    };
    auto outputToken = [](GLenum type) -> const char* {
        switch (type) {
            case GL_POINTS: return "points";
            case GL_LINE_STRIP: return "line_strip";
            case GL_TRIANGLE_STRIP: return "triangle_strip";
            default: return nullptr;
        }
    };
    const char* inToken = inputToken(effectiveInputType);
    const char* outToken = outputToken(plan.outputType);
    if (inToken == nullptr || outToken == nullptr) {
        result.valid = false;
        result.diagnostic = "invalid ARB geometry shader primitive request";
        return result;
    }

    std::string preamble = std::move(geometryCompatibilityPreamble);
    if (!layout.hasInputType) {
        preamble += "layout(" + std::string(inToken) + ") in;\n";
    }
    if (!layout.hasOutputType) {
        preamble += "layout(" + std::string(outToken) + ") out;\n";
    }
    if (!layout.hasVerticesOut) {
        preamble += "layout(max_vertices = " +
                    std::to_string(plan.verticesOut) + ") out;\n";
    }
    if (usesClipDistanceIn) {
        preamble += "in gl_PerVertex {\n";
        preamble += "    vec4 gl_Position;\n";
        preamble += "    float gl_PointSize;\n";
        preamble += "    float gl_ClipDistance[" +
                    std::to_string(clipDistanceWidth) + "];\n";
        preamble += "} gl_in[];\n";
        preamble += "out gl_PerVertex {\n";
        preamble += "    vec4 gl_Position;\n";
        preamble += "    float gl_PointSize;\n";
        preamble += "    float gl_ClipDistance[" +
                    std::to_string(clipDistanceWidth) + "];\n";
        preamble += "};\n";
    }
    if (usesPositionIn) {
        preamble += "vec4 appgl_PositionIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesPointSizeIn) {
        preamble += "float appgl_PointSizeIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesClipDistanceIn && !clipDecl.present) {
        preamble += "float appgl_ClipDistanceIn[" +
                    std::to_string(effectiveVerticesIn) + "][" +
                    std::to_string(clipDistanceWidth) + "];\n";
    }
    if (usesClipVertexIn) {
        preamble += "in vec4 appgl_ClipVertexFromVS[];\n";
        preamble += "vec4 appgl_ClipVertexIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesFrontColorIn) {
        preamble += "in vec4 appgl_FrontColorFromVS[];\n";
        preamble += "vec4 appgl_FrontColorIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesBackColorIn) {
        preamble += "in vec4 appgl_BackColorFromVS[];\n";
        preamble += "vec4 appgl_BackColorIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesFrontSecondaryColorIn) {
        preamble += "in vec4 appgl_FrontSecondaryColorFromVS[];\n";
        preamble += "vec4 appgl_FrontSecondaryColorIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesBackSecondaryColorIn) {
        preamble += "in vec4 appgl_BackSecondaryColorFromVS[];\n";
        preamble += "vec4 appgl_BackSecondaryColorIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }
    if (usesTexCoordIn) {
        preamble += "in vec4 appgl_TexCoordFromVS[][8];\n";
        preamble += "vec4 appgl_TexCoordIn[" +
                    std::to_string(materializedInputCapacity) + "][8];\n";
    }
    if (usesFogFragCoordIn) {
        preamble += "in float appgl_FogFragCoordFromVS[];\n";
        preamble += "float appgl_FogFragCoordIn[" +
                    std::to_string(materializedInputCapacity) + "];\n";
    }

    result.source.insert(geometryShader4PreambleOffset(result.source), preamble);

    if (usesPositionIn || usesPointSizeIn || usesClipDistanceIn ||
        usesClipVertexIn || usesFrontColorIn || usesBackColorIn ||
        usesFrontSecondaryColorIn || usesBackSecondaryColorIn ||
        usesTexCoordIn || usesFogFragCoordIn) {
        if (!replaceCodeFunctionIdentifier(
                result.source, "main", "appgl_ArbGeometryShader4Main")) {
            result.valid = false;
            result.diagnostic = "ARB geometry shader has no main entry point";
            return result;
        }
        result.source += "\nvoid main() {\n";
        result.source += "    for (int appgl_i = 0; appgl_i < " +
                         std::to_string(effectiveVerticesIn) + "; ++appgl_i) {\n";
        if (usesPositionIn) {
            result.source +=
                "        appgl_PositionIn[appgl_i] = gl_in[appgl_i].gl_Position;\n";
        }
        if (usesPointSizeIn) {
            result.source +=
                "        appgl_PointSizeIn[appgl_i] = gl_in[appgl_i].gl_PointSize;\n";
        }
        if (usesClipDistanceIn) {
            result.source += "        for (int appgl_j = 0; appgl_j < " +
                             std::to_string(clipDistanceWidth) +
                             "; ++appgl_j) {\n";
            result.source +=
                "            appgl_ClipDistanceIn[appgl_i][appgl_j] = "
                "gl_in[appgl_i].gl_ClipDistance[appgl_j];\n";
            result.source += "        }\n";
        }
        if (usesClipVertexIn) {
            result.source +=
                "        appgl_ClipVertexIn[appgl_i] = "
                "appgl_ClipVertexFromVS[appgl_i];\n";
        }
        if (usesFrontColorIn) {
            result.source +=
                "        appgl_FrontColorIn[appgl_i] = "
                "appgl_FrontColorFromVS[appgl_i];\n";
        }
        if (usesBackColorIn) {
            result.source +=
                "        appgl_BackColorIn[appgl_i] = "
                "appgl_BackColorFromVS[appgl_i];\n";
        }
        if (usesFrontSecondaryColorIn) {
            result.source +=
                "        appgl_FrontSecondaryColorIn[appgl_i] = "
                "appgl_FrontSecondaryColorFromVS[appgl_i];\n";
        }
        if (usesBackSecondaryColorIn) {
            result.source +=
                "        appgl_BackSecondaryColorIn[appgl_i] = "
                "appgl_BackSecondaryColorFromVS[appgl_i];\n";
        }
        if (usesTexCoordIn) {
            result.source +=
                "        for (int appgl_tc = 0; appgl_tc < 8; ++appgl_tc) {\n";
            result.source +=
                "            appgl_TexCoordIn[appgl_i][appgl_tc] = "
                "appgl_TexCoordFromVS[appgl_i][appgl_tc];\n";
            result.source += "        }\n";
        }
        if (usesFogFragCoordIn) {
            result.source +=
                "        appgl_FogFragCoordIn[appgl_i] = "
                "appgl_FogFragCoordFromVS[appgl_i];\n";
        }
        result.source += "    }\n";
        result.source += "    appgl_ArbGeometryShader4Main();\n";
        result.source += "}\n";
    }
    result.didRewrite = true;
    return result;
}

std::string rewriteGeometryShader4VertexTransport(
    std::string_view normalizedVertexSource,
    const GeometryShader4LegacyInputUsage& usage)
{
    std::string result(normalizedVertexSource);
    if (usage.clipVertex) {
        replaceIdentifier(result, "appgl_ClipVertex",
                          "appgl_ClipVertexFromVS");
    }
    if (usage.frontColor) {
        replaceIdentifier(result, "appgl_FrontColor",
                          "appgl_FrontColorFromVS");
    }
    if (usage.backColor) {
        replaceIdentifier(result, "appgl_BackColor",
                          "appgl_BackColorFromVS");
    }
    if (usage.frontSecondaryColor) {
        replaceIdentifier(result, "appgl_FrontSecondaryColor",
                          "appgl_FrontSecondaryColorFromVS");
    }
    if (usage.backSecondaryColor) {
        replaceIdentifier(result, "appgl_BackSecondaryColor",
                          "appgl_BackSecondaryColorFromVS");
    }
    if (usage.texCoord) {
        replaceIdentifier(result, "appgl_TexCoord",
                          "appgl_TexCoordFromVS");
    }
    if (usage.fogFragCoord) {
        replaceIdentifier(result, "appgl_FogFragCoord",
                          "appgl_FogFragCoordFromVS");
    }
    return result;
}

namespace {

bool findCompatColorOutputDeclaration(std::string& source,
                                      const char* name,
                                      std::size_t& statementStart,
                                      std::size_t& semicolon)
{
    const std::string clean = maskCommentsAndStrings(source);
    std::size_t pos = 0;
    while ((pos = clean.find(name, pos)) != std::string::npos) {
        if (!sourceHasWordAt(clean, pos, name)) {
            ++pos;
            continue;
        }
        if (!findGlobalStorageDeclaration(clean, pos, statementStart,
                                          semicolon)) {
            pos += std::strlen(name);
            continue;
        }
        const std::string_view statement(
            clean.data() + statementStart, semicolon - statementStart);
        if (containsIdentifier(statement, "out")) {
            return true;
        }
        pos += std::strlen(name);
    }
    return false;
}

void ensureCompatColorProducerOutputsImpl(
    std::string& rewrittenProducerSource,
    bool primary,
    bool secondary,
    std::string_view primaryInterpolationQualifier,
    std::string_view secondaryInterpolationQualifier,
    const CompatColorInterfaceLocations& locations)
{
    std::string declarations;
    auto ensureOutput = [&](std::string_view qualifier,
                            const char* name,
                            int location) {
        std::size_t statementStart = 0;
        std::size_t semicolon = 0;
        if (findCompatColorOutputDeclaration(
                rewrittenProducerSource, name, statementStart, semicolon)) {
            if (location >= 0) {
                const std::string clean =
                    maskCommentsAndStrings(rewrittenProducerSource);
                const std::string_view statement(
                    clean.data() + statementStart,
                    semicolon - statementStart);
                if (!containsIdentifier(statement, "location")) {
                    std::size_t insertAt = statementStart;
                    while (insertAt < semicolon &&
                           std::isspace(static_cast<unsigned char>(
                               rewrittenProducerSource[insertAt]))) {
                        ++insertAt;
                    }
                    rewrittenProducerSource.insert(
                        insertAt,
                        "layout(location = " + std::to_string(location) +
                            ") ");
                }
            }
            return;
        }
        if (location >= 0) {
            declarations.append("layout(location = ")
                .append(std::to_string(location))
                .append(") ");
        }
        if (!qualifier.empty()) {
            declarations.append(qualifier).append(" ");
        }
        declarations.append("out vec4 ").append(name).append(";\n");
    };
    if (primary) {
        ensureOutput(primaryInterpolationQualifier, "appgl_FrontColor",
                     locations.frontColor);
        ensureOutput(primaryInterpolationQualifier, "appgl_BackColor",
                     locations.backColor);
    }
    if (secondary) {
        ensureOutput(secondaryInterpolationQualifier,
                     "appgl_FrontSecondaryColor",
                     locations.frontSecondaryColor);
        ensureOutput(secondaryInterpolationQualifier,
                     "appgl_BackSecondaryColor",
                     locations.backSecondaryColor);
    }
    if (declarations.empty()) {
        return;
    }
    rewrittenProducerSource.insert(
        geometryShader4PreambleOffset(rewrittenProducerSource), declarations);
}

} // namespace

void ensureCompatColorProducerOutputs(
    std::string& rewrittenProducerSource,
    bool primary,
    bool secondary,
    std::string_view primaryInterpolationQualifier,
    std::string_view secondaryInterpolationQualifier,
    const CompatColorInterfaceLocations& locations)
{
    ensureCompatColorProducerOutputsImpl(
        rewrittenProducerSource, primary, secondary,
        primaryInterpolationQualifier,
        secondaryInterpolationQualifier, locations);
}

// The compatibility profile's built-in aggregate types (GLSL 1.20 §7.5,
// kept by every compatibility profile and by GL_ARB_compatibility). A
// user variable or parameter may be declared with them; the front end
// declares none, so the preamble does, for the ones the code names.
struct CompatStructType {
    const char* name;
    const char* definition;
};
constexpr CompatStructType kCompatStructTypes[] = {
    {"gl_PointParameters",
     "struct gl_PointParameters { float size; float sizeMin; float sizeMax; "
     "float fadeThresholdSize; float distanceConstantAttenuation; "
     "float distanceLinearAttenuation; float distanceQuadraticAttenuation; };\n"},
    {"gl_MaterialParameters",
     "struct gl_MaterialParameters { vec4 emission; vec4 ambient; vec4 diffuse; "
     "vec4 specular; float shininess; };\n"},
    {"gl_LightSourceParameters",
     "struct gl_LightSourceParameters { vec4 ambient; vec4 diffuse; vec4 specular; "
     "vec4 position; vec4 halfVector; vec3 spotDirection; float spotExponent; "
     "float spotCutoff; float spotCosCutoff; float constantAttenuation; "
     "float linearAttenuation; float quadraticAttenuation; };\n"},
    {"gl_LightModelParameters",
     "struct gl_LightModelParameters { vec4 ambient; };\n"},
    {"gl_LightModelProducts",
     "struct gl_LightModelProducts { vec4 sceneColor; };\n"},
    {"gl_LightProducts",
     "struct gl_LightProducts { vec4 ambient; vec4 diffuse; vec4 specular; };\n"},
    {"gl_FogParameters",
     "struct gl_FogParameters { vec4 color; float density; float start; "
     "float end; float scale; };\n"},
};
constexpr std::size_t kCompatStructTypeCount =
    sizeof(kCompatStructTypes) / sizeof(kCompatStructTypes[0]);

CompatShaderRewriteResult rewriteCompatShader(std::string_view source,
                                              GLenum stage,
                                              CompatShaderRewriteMode mode) {
    CompatShaderRewriteResult result;
    result.source.assign(source.begin(), source.end());
    normalizeDuplicatedEsVersionPreamble(result.source);
    qualifyEsOpaqueUniforms(result.source);

    // Preprocessor-level rewrite: `#define NAME defined(OTHER)` is a
    // glslang-error ("'defined' : cannot use in preprocessor expression
    // when expanded from macros") even though some drivers accept the
    // pattern. CTS
    // `shaders.preprocessor.conditional_inclusion.basic_2_{vertex,
    // fragment}` submits exactly this pattern and expects the shader
    // to compile. We pre-evaluate `defined(OTHER)` by scanning the rest
    // of the source for a matching `#define OTHER` (with no value or
    // any value). Result: `#define NAME 1` (OTHER defined anywhere in
    // source) or `#define NAME 0` (not defined). This matches the
    // implementation-defined semantics real GL drivers typically use.
    {
        std::string& src = result.source;
        std::size_t scan = 0;
        while (scan < src.size()) {
            std::size_t hash = src.find("#define", scan);
            if (hash == std::string::npos) break;
            // Skip the "#define" token + whitespace
            std::size_t p = hash + 7;
            while (p < src.size() && (src[p] == ' ' || src[p] == '\t')) ++p;
            // Parse the macro NAME
            std::size_t nameStart = p;
            while (p < src.size() &&
                   (std::isalnum(static_cast<unsigned char>(src[p])) || src[p] == '_')) {
                ++p;
            }
            if (p == nameStart) { scan = hash + 1; continue; }
            // Skip whitespace between NAME and replacement
            std::size_t bodyStart = p;
            while (bodyStart < src.size() && (src[bodyStart] == ' ' || src[bodyStart] == '\t')) {
                ++bodyStart;
            }
            // End of line = end of #define body
            std::size_t bodyEnd = bodyStart;
            while (bodyEnd < src.size() && src[bodyEnd] != '\n' && src[bodyEnd] != '\r') {
                ++bodyEnd;
            }
            std::string body = src.substr(bodyStart, bodyEnd - bodyStart);
            // Look for `defined(IDENT)` or `defined IDENT` (no parens) in body
            auto matchDefined = [](const std::string& b, std::string& other) -> bool {
                std::size_t dp = b.find("defined");
                if (dp == std::string::npos) return false;
                // Word-boundary
                if (dp > 0) {
                    char prev = b[dp - 1];
                    if (std::isalnum(static_cast<unsigned char>(prev)) || prev == '_') return false;
                }
                std::size_t ep = dp + 7;
                if (ep < b.size() &&
                    (std::isalnum(static_cast<unsigned char>(b[ep])) || b[ep] == '_')) {
                    return false;
                }
                // Skip whitespace
                while (ep < b.size() && (b[ep] == ' ' || b[ep] == '\t')) ++ep;
                // Optional `(`
                bool openParen = (ep < b.size() && b[ep] == '(');
                if (openParen) {
                    ++ep;
                    while (ep < b.size() && (b[ep] == ' ' || b[ep] == '\t')) ++ep;
                }
                // Identifier
                std::size_t idStart = ep;
                while (ep < b.size() &&
                       (std::isalnum(static_cast<unsigned char>(b[ep])) || b[ep] == '_')) {
                    ++ep;
                }
                if (ep == idStart) return false;
                other = b.substr(idStart, ep - idStart);
                return true;
            };
            std::string other;
            if (matchDefined(body, other)) {
                // Determine if `other` is defined elsewhere in source.
                // Simple scan: look for `#define OTHER` as a whole word.
                auto isOtherDefined = [&](const std::string& s) {
                    std::size_t cursor = 0;
                    while (cursor < s.size()) {
                        std::size_t dp = s.find("#define", cursor);
                        if (dp == std::string::npos) return false;
                        std::size_t q = dp + 7;
                        while (q < s.size() && (s[q] == ' ' || s[q] == '\t')) ++q;
                        std::size_t nameStart2 = q;
                        while (q < s.size() &&
                               (std::isalnum(static_cast<unsigned char>(s[q])) || s[q] == '_')) {
                            ++q;
                        }
                        std::string name2 = s.substr(nameStart2, q - nameStart2);
                        if (name2 == other) return true;
                        cursor = dp + 1;
                    }
                    return false;
                };
                const char* replacement = isOtherDefined(src) ? "1" : "0";
                // Rewrite the body in-place.
                src.replace(bodyStart, bodyEnd - bodyStart, replacement);
                result.didRewrite = true;
                scan = bodyStart + std::strlen(replacement);
                continue;
            }
            scan = bodyEnd;
        }
    }

    const bool isVertex = (stage == GL_VERTEX_SHADER);
    const bool isFragment = (stage == GL_FRAGMENT_SHADER);
    // The stages where a texture lookup computes its level of detail from
    // derivatives and so takes the optional bias: a fragment stage, and a
    // compute stage that enables GL_NV_compute_shader_derivatives ("use of
    // the optional LOD bias parameter to adjust the computed level of detail
    // values in texture lookup functions" in compute shaders).
    const bool implicitLodStage =
        isFragment ||
        (stage == GL_COMPUTE_SHADER &&
         effectiveExtensionEnabled(std::string(source),
                                   "GL_NV_compute_shader_derivatives", false));
    const bool isGeometry = (stage == GL_GEOMETRY_SHADER);
    const bool isTessControl = (stage == GL_TESS_CONTROL_SHADER);
    const bool isTessEvaluation = (stage == GL_TESS_EVALUATION_SHADER);
    const bool isArbGeometryShader4LinkView =
        mode == CompatShaderRewriteMode::ArbGeometryShader4LinkView;
    const bool isArbGeometryStage =
        isGeometry && isArbGeometryShader4LinkView;
    const bool isStandardGeometryStage =
        isGeometry && !isArbGeometryShader4LinkView;
    const bool hasGpuShader4Directive =
        result.source.find("GL_EXT_gpu_shader4") != std::string::npos;
    // GL_EXT_gpu_shader4 as the source's own #extension directives leave it,
    // read on the text as handed over: step 2b below turns the directive
    // into a comment, since the front end does not know the name.
    const bool gpuShader4Enabled =
        effectiveExtensionEnabled(std::string(source), "GL_EXT_gpu_shader4",
                                  false);
    // The directive scan, not a substring test: a source that must fail to
    // compile can still spell the extension's name in a comment.
    const bool hasShaderTextureLodDirective =
        hasExtensionDirective(result.source, "GL_ARB_shader_texture_lod");
    const bool legacyColorBuiltinsLegal =
        isArbGeometryStage || usesLegacyColorBuiltinProfile(result.source);
    // The version line as the application wrote it (section 2 below may
    // replace it): `#version 150 compatibility` or later.
    const bool respellsCompatibilityProfileMacro = [&]() {
        std::size_t lineStart = std::string::npos;
        const std::size_t lineEnd =
            findVersionLineEnd(result.source, &lineStart);
        if (lineEnd == std::string::npos) {
            return false;
        }
        const std::string_view versionLine(result.source.data() + lineStart,
                                           lineEnd - lineStart);
        return parseVersionNumber(versionLine) >= 150 &&
               containsIdentifier(versionLine, "compatibility") &&
               containsIdentifier(result.source, "GL_compatibility_profile");
    }();

    // ---- 1. Identifier scan (against the ORIGINAL, unrewritten source) ---
    // Scan the original source for matrix-family fixed-function builtins.
    // Word-boundary matching means a shader that uses both
    // `gl_ModelViewMatrix` AND `gl_ModelViewMatrixInverse` correctly sets
    // both flags (the bare form is detected at its standalone occurrence,
    // the Inverse form at its own).
    result.usage.modelView =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ModelViewMatrix");
    result.usage.projection =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ProjectionMatrix");
    result.usage.modelViewProjection =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ModelViewProjectionMatrix");
    result.usage.modelViewInverse =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ModelViewMatrixInverse");
    result.usage.projectionInverse =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ProjectionMatrixInverse");
    result.usage.modelViewProjectionInverse =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ModelViewProjectionMatrixInverse");
    result.usage.normal =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_NormalMatrix");
    result.usage.texture =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_TextureMatrix");

    // Phase 8X Group 4d follow-up¹⁹ — legacy compat feature scans. Each
    // scan operates on the original source (pre-rewrite) so the later
    // source-text rewrites don't race the detection.
    LegacyCompatUsage& legacy = result.legacy;
    // Fixed-function uniform aggregates (gl_FrontMaterial, gl_Point,
    // gl_TextureMatrixTranspose, texgen planes, ...) historically bridged
    // only on the ARB_geometry_shader4 path. Version/profile-gated: bare
    // 1.40+ core sources must keep failing to compile on these names
    // (the glsl-1.40 expected-FAIL parser rows rely on it). Every other
    // compatibility-only bridge in this scan -- matrices, ftransform, the
    // legacy attributes, gl_ClipVertex, gl_TexCoord, fog, light state and
    // gl_NormalScale -- takes the same gate through legacyColorBuiltinsLegal,
    // which also admits the ARB_geometry_shader4 view (rewritten to 460 core
    // before this runs). Core names such as gl_DepthRange, gl_FragColor and
    // gl_FragData stay ungated.
    const bool usesFfAggregates =
        usesLegacyColorBuiltinProfile(result.source) &&
        sourceReferencesFixedFunctionAggregates(result.source);
    legacy.hadVarying = containsIdentifier(source, "varying");
    legacy.usesFtransform =
        isVertex && legacyColorBuiltinsLegal &&
        containsCodeFunctionIdentifier(result.source, "ftransform");
    if (legacy.usesFtransform) {
        result.usage.modelViewProjection = true;
    }
    if (isVertex || isArbGeometryStage) {
        std::size_t originalVersionStart = std::string::npos;
        const std::size_t originalVersionEnd =
            findVersionLineEnd(result.source, &originalVersionStart);
        const int originalVersion =
            originalVersionEnd == std::string::npos
                ? -1
                : parseVersionNumber(std::string_view(result.source).substr(
                      originalVersionStart,
                      originalVersionEnd - originalVersionStart));
        const bool writesClipVertex =
            legacyColorBuiltinsLegal &&
            containsCodeIdentifier(result.source, "gl_ClipVertex");
        const bool writesClipDistance =
            containsCodeIdentifier(result.source, "gl_ClipDistance");
        // GL 4.6 compat §13.5: the user clip planes test gl_ClipVertex when
        // the vertex shader writes it, whatever its version; GLSL 1.30 §7.1
        // falls back to gl_Position when neither clip output is written. A
        // shader writing gl_ClipDistance[] owns its own clipping.
        legacy.writesClipVertex = isVertex && writesClipVertex;
        legacy.synthesizesLegacyClipPlanes =
            appglCompatProfileEnabled() && !writesClipDistance &&
            (isVertex ? (originalVersion == 130 || writesClipVertex)
                      : (originalVersion == 130 && !writesClipVertex));
        if (isVertex) {
            legacy.attrVertex =
                legacy.usesFtransform ||
                (legacyColorBuiltinsLegal && containsIdentifier(source, "gl_Vertex"));
            legacy.attrNormal =
                legacyColorBuiltinsLegal && containsIdentifier(source, "gl_Normal");
            legacy.attrColor =
                legacyColorBuiltinsLegal &&
                containsCodeIdentifier(result.source, "gl_Color");
            legacy.attrSecondaryColor =
                legacyColorBuiltinsLegal &&
                containsCodeIdentifier(result.source, "gl_SecondaryColor");
            // GLSL 1.10 section 7.3 (1.40 section 7.3 under
            // ARB_compatibility, and the compatibility profile after it):
            // the fog coordinate attribute, `attribute float gl_FogCoord`.
            legacy.attrFogCoord =
                legacyColorBuiltinsLegal &&
                containsIdentifier(source, "gl_FogCoord");
            if (legacyColorBuiltinsLegal) {
                scanMultiTexCoord(source, legacy.attrMultiTexCoord);
            }
        }
        legacy.usesClipVertex =
            legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ClipVertex");
    }
    if (isStandardGeometryStage || isTessControl || isTessEvaluation) {
        // GL 4.6 compat §13.5 through later vertex-processing stages: the
        // value travels as a legacy transport (like the colours), the TCS
        // passes it through gl_out[], and the last stage before
        // rasterization (GS or TES) synthesizes gl_ClipDistance[] from it.
        const bool writesClipDistance =
            containsCodeIdentifier(result.source, "gl_ClipDistance");
        legacy.usesClipVertexInput =
            legacyColorBuiltinsLegal && containsIndexedInterfaceMemberAccess(
                       result.source, "gl_in", "gl_ClipVertex");
        if (isTessControl) {
            legacy.usesClipVertex =
                legacyColorBuiltinsLegal && containsIndexedInterfaceMemberAccess(
                           result.source, "gl_out", "gl_ClipVertex");
        } else {
            legacy.writesClipVertex =
                legacyColorBuiltinsLegal && containsUnqualifiedCodeIdentifier(
                           result.source, "gl_ClipVertex");
            legacy.usesClipVertex = legacy.writesClipVertex;
            legacy.synthesizesLegacyClipPlanes =
                appglCompatProfileEnabled() && legacy.writesClipVertex &&
                !writesClipDistance;
        }
    }
    // Whether the text names the built-in colour outputs at all; the
    // explicit-location version floor below keys on it.
    bool namesFragmentBuiltinOutput = false;
    if (isFragment) {
        legacy.fragColor = containsCodeIdentifier(result.source, "gl_FragColor");
        legacy.fragDataMax = scanFragDataMax(source);
        namesFragmentBuiltinOutput = legacy.fragColor || legacy.fragDataMax >= 0;
        // GLSL 1.10 section 7.2 and 1.30 section 3.8: what a shader uses is
        // judged after preprocessing. A built-in colour output the text names
        // only in a comment, in a region a false conditional removes, or as a
        // macro standing for another variable ('#define gl_FragColor
        // out_Color') is neither declared nor renamed: its declaration at
        // colour location 0 would push the shader's own output to the next
        // location, where the link places it, or collide with an output the
        // shader puts at location 0 itself.
        if (namesFragmentBuiltinOutput) {
            const GlslFragmentBuiltinOutputUse builtinOutputUse =
                scanGlslFragmentBuiltinOutputUse(result.source);
            if (!builtinOutputUse.fragColor) {
                legacy.fragColor = false;
            }
            if (!builtinOutputUse.fragData) {
                legacy.fragDataMax = -1;
            }
        }
        legacy.usesFragmentColor =
            legacyColorBuiltinsLegal &&
            containsCodeIdentifier(result.source, "gl_Color");
        legacy.usesFragmentSecondaryColor =
            legacyColorBuiltinsLegal &&
            containsCodeIdentifier(result.source, "gl_SecondaryColor");
        if (legacy.usesFragmentColor) {
            legacy.fragmentColorInterpolationQualifier =
                globalStorageInterpolationQualifier(result.source,
                                                    "gl_Color");
        }
        if (legacy.usesFragmentSecondaryColor) {
            legacy.fragmentSecondaryColorInterpolationQualifier =
                globalStorageInterpolationQualifier(result.source,
                                                    "gl_SecondaryColor");
        }
        legacy.fragmentColorStaticallyUsed =
            legacy.usesFragmentColor &&
            identifierUsedOutsideGlobalDeclaration(result.source, "gl_Color");
        legacy.fragmentSecondaryColorStaticallyUsed =
            legacy.usesFragmentSecondaryColor &&
            identifierUsedOutsideGlobalDeclaration(result.source,
                                                   "gl_SecondaryColor");
    }
    // A shader may redeclare gl_TexCoord (GLSL 1.10 §7.6, and the
    // compatibility profiles after it). The bridge declared below replaces
    // a legal redeclaration, so size the bridge from the uses outside it: a
    // redeclaration that nothing reads or writes needs no bridge at all.
    legacy.texCoordMax = -1;
    if (legacyColorBuiltinsLegal) {
        std::string uses(source);
        while (eraseLegalTexCoordRedeclaration(uses)) {
            legacy.redeclaresTexCoord = true;
        }
        // A redeclared gl_PerVertex block may list gl_TexCoord as a member
        // (GLSL 1.50 compatibility); the member goes the way of a plain
        // redeclaration and the bridge stands in for it.
        {
            const std::string before = uses;
            stripPerVertexBlockMember(uses, "gl_TexCoord");
            if (uses != before) {
                legacy.redeclaresTexCoord = true;
            }
        }
        legacy.usesTexCoordInput =
            (isStandardGeometryStage || isTessControl || isTessEvaluation) &&
            containsIndexedInterfaceMemberAccess(uses, "gl_in", "gl_TexCoord");
        legacy.texCoordMax = scanTexCoordMax(uses);
        if (legacy.texCoordMax < 0 &&
            containsCodeIdentifier(uses, "gl_TexCoord")) {
            // A use with no subscript (a whole-array assignment, a
            // `.length()` query) needs the whole bridge.
            legacy.texCoordMax = 7;
        }
    }
    // gl_Fog.* field accesses — individual scan per field so the
    // preamble declares only what's used.
    legacy.usesFogColor   = legacyColorBuiltinsLegal && (source.find("gl_Fog.color")   != std::string_view::npos);
    legacy.usesFogDensity = legacyColorBuiltinsLegal && (source.find("gl_Fog.density") != std::string_view::npos);
    legacy.usesFogStart   = legacyColorBuiltinsLegal && (source.find("gl_Fog.start")   != std::string_view::npos);
    legacy.usesFogEnd     = legacyColorBuiltinsLegal && (source.find("gl_Fog.end")     != std::string_view::npos);
    legacy.usesFogScale   = legacyColorBuiltinsLegal && (source.find("gl_Fog.scale")   != std::string_view::npos);
    legacy.compatStructTypes = 0;
    if (legacyColorBuiltinsLegal) {
        for (std::size_t i = 0; i < kCompatStructTypeCount; ++i) {
            if (containsCodeIdentifier(result.source, kCompatStructTypes[i].name)) {
                legacy.compatStructTypes |= 1u << i;
            }
        }
    }
    legacy.usesFogFragCoord =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_FogFragCoord");
    legacy.usesFogFragCoordInput =
        legacyColorBuiltinsLegal && isGeometry && containsFogFragCoordInputAccess(source);
    if (legacyColorBuiltinsLegal &&
        (isStandardGeometryStage || isTessControl || isTessEvaluation)) {
        legacy.usesFrontColorInput = containsIndexedInterfaceMemberAccess(
            result.source, "gl_in", "gl_FrontColor");
        legacy.usesBackColorInput = containsIndexedInterfaceMemberAccess(
            result.source, "gl_in", "gl_BackColor");
        legacy.usesFrontSecondaryColorInput =
            containsIndexedInterfaceMemberAccess(
                result.source, "gl_in", "gl_FrontSecondaryColor");
        legacy.usesBackSecondaryColorInput =
            containsIndexedInterfaceMemberAccess(
                result.source, "gl_in", "gl_BackSecondaryColor");
    }
    if (legacyColorBuiltinsLegal && isTessControl) {
        legacy.usesFrontColor = containsIndexedInterfaceMemberAccess(
            result.source, "gl_out", "gl_FrontColor");
        legacy.usesBackColor = containsIndexedInterfaceMemberAccess(
            result.source, "gl_out", "gl_BackColor");
        legacy.usesFrontSecondaryColor =
            containsIndexedInterfaceMemberAccess(
                result.source, "gl_out", "gl_FrontSecondaryColor");
        legacy.usesBackSecondaryColor =
            containsIndexedInterfaceMemberAccess(
                result.source, "gl_out", "gl_BackSecondaryColor");
    } else if (legacyColorBuiltinsLegal &&
               (isVertex || isArbGeometryStage ||
                isStandardGeometryStage || isTessEvaluation)) {
        legacy.usesFrontColor = containsUnqualifiedCodeIdentifier(
            result.source, "gl_FrontColor");
        legacy.usesBackColor = containsUnqualifiedCodeIdentifier(
            result.source, "gl_BackColor");
        legacy.usesFrontSecondaryColor = containsUnqualifiedCodeIdentifier(
            result.source, "gl_FrontSecondaryColor");
        legacy.usesBackSecondaryColor = containsUnqualifiedCodeIdentifier(
            result.source, "gl_BackSecondaryColor");
    }
    if (legacy.usesFrontColor || legacy.usesBackColor ||
        legacy.usesFrontSecondaryColor || legacy.usesBackSecondaryColor) {
        if (legacy.usesFrontColor) {
            legacy.frontColorInterpolationQualifier =
                globalStorageInterpolationQualifier(result.source,
                                                    "gl_FrontColor");
        }
        if (legacy.usesBackColor) {
            legacy.backColorInterpolationQualifier =
                globalStorageInterpolationQualifier(result.source,
                                                    "gl_BackColor");
        }
        if (legacy.usesFrontSecondaryColor) {
            legacy.frontSecondaryColorInterpolationQualifier =
                globalStorageInterpolationQualifier(
                    result.source, "gl_FrontSecondaryColor");
        }
        if (legacy.usesBackSecondaryColor) {
            legacy.backSecondaryColorInterpolationQualifier =
                globalStorageInterpolationQualifier(
                    result.source, "gl_BackSecondaryColor");
        }
        legacy.frontColorStaticallyUsed =
            legacy.usesFrontColor &&
            identifierUsedOutsideGlobalDeclaration(result.source,
                                                   "gl_FrontColor");
        legacy.backColorStaticallyUsed =
            legacy.usesBackColor &&
            identifierUsedOutsideGlobalDeclaration(result.source,
                                                   "gl_BackColor");
        legacy.frontSecondaryColorStaticallyUsed =
            legacy.usesFrontSecondaryColor &&
            identifierUsedOutsideGlobalDeclaration(
                result.source, "gl_FrontSecondaryColor");
        legacy.backSecondaryColorStaticallyUsed =
            legacy.usesBackSecondaryColor &&
            identifierUsedOutsideGlobalDeclaration(
                result.source, "gl_BackSecondaryColor");
    }
    legacy.usesTextureEnvColor =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_TextureEnvColor");
    legacy.usesLightModelAmbient =
        legacyColorBuiltinsLegal &&
        (source.find("gl_LightModel.ambient") != std::string_view::npos);
    if (legacyColorBuiltinsLegal) {
        scanLightSourceFields(source, legacy);
    }
    const bool usesLightSourceElement =
        legacyColorBuiltinsLegal &&
        containsLightSourceElementUse(maskCommentsAndStrings(source));
    if (usesLightSourceElement) {
        legacy.usesLightAmbient = true;
        legacy.usesLightDiffuse = true;
        legacy.usesLightSpecular = true;
        legacy.usesLightPosition = true;
        legacy.usesLightHalfVector = true;
        legacy.usesLightSpotDirection = true;
        legacy.usesLightSpotExponent = true;
        legacy.usesLightSpotCutoff = true;
        legacy.usesLightSpotCosCutoff = true;
        legacy.usesLightConstantAttenuation = true;
        legacy.usesLightLinearAttenuation = true;
        legacy.usesLightQuadraticAttenuation = true;
        for (std::size_t i = 0; i < kCompatStructTypeCount; ++i) {
            if (std::strcmp(kCompatStructTypes[i].name,
                            "gl_LightSourceParameters") == 0) {
                legacy.compatStructTypes |= 1u << i;
            }
        }
    }
    legacy.rewroteTexture2D = containsIdentifier(source, "texture2D");
    legacy.rewroteTextureCube = containsIdentifier(source, "textureCube");
    legacy.rewroteShadow2DProj = containsIdentifier(source, "shadow2DProj");
    legacy.rewroteShadow1DProj = containsIdentifier(source, "shadow1DProj");
    // gl_DepthRange.* field accesses — literal-substring scans, matching
    // the `gl_Fog.*` treatment above: `gl_DepthRange` alone is not a
    // meaningful reference, the dot suffix is what makes it one.
    legacy.usesDepthRangeNear =
        (source.find("gl_DepthRange.near") != std::string_view::npos);
    legacy.usesDepthRangeFar =
        (source.find("gl_DepthRange.far") != std::string_view::npos);
    legacy.usesDepthRangeDiff =
        (source.find("gl_DepthRange.diff") != std::string_view::npos);
    legacy.usesNormalScale =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_NormalScale");
    // Transposed matrix-family builtins. Core GLSL dropped them, but each
    // is exactly `transpose()` of a matrix the synthesized-uniform path
    // already mirrors — so route the identifier through that path and let
    // section 4 rewrite the reference. The usage flags must be OR-ed in
    // HERE (not at the rewrite site) because section 5a builds the
    // preamble from `result.usage`, and `containsIdentifier` matches whole
    // identifiers: `gl_ModelViewMatrixTranspose` does NOT set
    // `usage.modelView` on its own.
    const bool usesModelViewTranspose =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ModelViewMatrixTranspose");
    const bool usesProjectionTranspose =
        legacyColorBuiltinsLegal && containsIdentifier(source, "gl_ProjectionMatrixTranspose");
    const bool usesModelViewProjectionTranspose =
        legacyColorBuiltinsLegal &&
        containsIdentifier(source, "gl_ModelViewProjectionMatrixTranspose");
    const bool usesModelViewInverseTranspose =
        legacyColorBuiltinsLegal &&
        containsIdentifier(source, "gl_ModelViewMatrixInverseTranspose");
    const bool usesProjectionInverseTranspose =
        legacyColorBuiltinsLegal &&
        containsIdentifier(source, "gl_ProjectionMatrixInverseTranspose");
    const bool usesModelViewProjectionInverseTranspose =
        legacyColorBuiltinsLegal &&
        containsIdentifier(source,
                           "gl_ModelViewProjectionMatrixInverseTranspose");
    result.usage.modelView |= usesModelViewTranspose;
    result.usage.projection |= usesProjectionTranspose;
    result.usage.modelViewProjection |= usesModelViewProjectionTranspose;
    result.usage.modelViewInverse |= usesModelViewInverseTranspose;
    result.usage.projectionInverse |= usesProjectionInverseTranspose;
    result.usage.modelViewProjectionInverse |=
        usesModelViewProjectionInverseTranspose;
    const bool anyTransposeMatrix =
        usesModelViewTranspose || usesProjectionTranspose ||
        usesModelViewProjectionTranspose || usesModelViewInverseTranspose ||
        usesProjectionInverseTranspose ||
        usesModelViewProjectionInverseTranspose;
    const bool needsExplicitLocationPreamble =
        (isVertex &&
         (legacy.attrVertex || legacy.attrNormal || legacy.attrColor ||
          legacy.attrSecondaryColor || legacy.attrFogCoord ||
          legacy.attrMultiTexCoord[0] || legacy.attrMultiTexCoord[1] ||
          legacy.attrMultiTexCoord[2] || legacy.attrMultiTexCoord[3] ||
          legacy.attrMultiTexCoord[4] || legacy.attrMultiTexCoord[5] ||
          legacy.attrMultiTexCoord[6] || legacy.attrMultiTexCoord[7])) ||
        (isFragment && namesFragmentBuiltinOutput);

    // ---- 2. Version line — compat/pre-140 → core 330 rewrite -------------
    std::size_t versionStart = std::string::npos;
    std::size_t versionEol = findVersionLineEnd(result.source, &versionStart);
    // Set when the rewrite gives a source without #version the line.
    bool versionLineInserted = false;
    if (versionEol != std::string::npos) {
        const std::string_view versionLine(
            result.source.data() + versionStart, versionEol - versionStart);
        const int versionNumber = parseVersionNumber(versionLine);
        const bool isCompat = containsIdentifier(versionLine, "compatibility");
        // fw¹⁹ version-floor upgrade: glslang's Vulkan client front-end
        // rejects any desktop shader below `#version 140`. Separately,
        // the synthesized legacy attribute / fragment-output preamble
        // uses explicit `layout(location=...)` qualifiers, which desktop
        // GLSL accepts as core at 330. Upgrade only when the emitted
        // preamble actually needs those qualifiers so unrelated #version
        // 140/150 shaders keep their original frontend surface.
        // The legacy-colour condition below keeps unrelated #version 140/150
        // shaders on their original frontend surface. A tessellation stage is
        // exempt from that concern -- nothing drove one through here until
        // GL_ARB_tessellation_shader was advertised -- and piglit's
        // compatibility TES in tests/spec/gl-2.0/vertex-program-two-side.c
        // uses a line-continued #define while referencing the legacy colours
        // only through its *_builtins tail, which the scanner does not always
        // attribute to this stage. Upgrading the version is the only lever that
        // works: glslang decides line-continuation support from the deduced
        // version before any preamble exists, so an #extension line cannot
        // reach it (measured: 1 error before, 1 after).
        const bool lineContinuationPresent =
            versionNumber > 0 && versionNumber < 420 &&
            result.source.find("\\\n") != std::string::npos;
        const bool needsLineContinuationFloor =
            lineContinuationPresent &&
            // Compatibility-profile tess stages only. Widening this to ALL tess
            // stages over-fires: CTS
            // shading_language_420pack.line_continuation_case_inside_comment_*
            // are core-profile shaders whose whole point is the pre-420
            // continuation semantics, and upgrading them to 420 changes the
            // behaviour under test (measured: 2 new CTS failures). Piglit's
            // vertex-program-two-side TES is `#version 150 compatibility`, so
            // the compat gate covers it and leaves core shaders untouched.
            // NB the outer parens: `&&` binds tighter than `||`, so without them
            // the legacy-colour group escapes `lineContinuationPresent` and every
            // gl_Color shader gets floor-upgraded whether or not it contains a
            // continuation (measured: 12 pass->fail across nv_primitive_restart
            // and ext_transform_feedback builtin-varyings).
            (((isTessControl || isTessEvaluation) && isCompat) ||
             legacy.usesFrontColor || legacy.usesBackColor ||
             legacy.usesFrontSecondaryColor ||
             legacy.usesBackSecondaryColor ||
             legacy.usesFrontColorInput || legacy.usesBackColorInput ||
             legacy.usesFrontSecondaryColorInput ||
             legacy.usesBackSecondaryColorInput);
        // Glslang refuses a tessellation stage below GLSL 150 outright, at
        // #version processing time ("tessellation shaders require ... non-es
        // profile with version 150 or above", ShaderLang.cpp:621). The floor
        // rules above start at 140, so a TCS/TES declared at 140 fell through
        // every one of them and hit that gate. Nothing drove a tess stage
        // through here until GL_ARB_tessellation_shader was advertised:
        // piglit's built-in-constants test gates tessellation on the extension
        // string alone, with no version condition, and enumerates every stage
        // at the shader's own #version.
        const bool isTessStage =
            stage == GL_TESS_CONTROL_SHADER || stage == GL_TESS_EVALUATION_SHADER;
        // A compute stage below GLSL 4.20 never reaches an #extension line:
        // glslang refuses the stage at #version processing time ("compute
        // shaders require ... non-es profile with version 420 or above",
        // ShaderLang.cpp). GL_ARB_compute_shader admits compute from 3.30
        // with the directive, and piglit's arb_compute_shader corpus is
        // written that way. Raise to 420 EXACTLY, not 430: a 4.20 kernel
        // that omits the directive must still fail to compile
        // (compute_shader.glsl-compile-time-errors expects that error, and
        // glslang gates the built-ins on 430-or-directive from 420). ES
        // sources are left alone: `#version 310 es` is below 420 but is
        // already the ES compute floor (es_31_compatibility kernels).
        const bool needsComputeFloor =
            stage == GL_COMPUTE_SHADER && versionNumber > 0 &&
            versionNumber < 420 && !containsIdentifier(versionLine, "es");
        // A source written against GL_ARB_shader_atomic_counters (or the
        // _ops extension) below GLSL 4.20 cannot compile through the
        // Vulkan-relaxed front end at its own version: the front end remaps
        // atomicCounterIncrement/Decrement by name onto atomicAdd, which its
        // built-in table declares from desktop 4.00 only (the SSBO atomics
        // the same corpus pairs them with likewise), and it declares the
        // gl_Max*AtomicCounters constants from 4.20 only. Real GL drivers
        // accept these shaders at 1.40 with the extension. Raise to 4.20,
        // the version at which the extension became core, so the same
        // built-ins the 4.20+ conformance shaders use are available; the
        // preamble's extension directives keep the layout qualifiers legal.
        // Keyed on the `#extension` DIRECTIVE, not on a code mention: the
        // directive is the only place these sources name the extension, and
        // the code scanner skips preprocessor lines. A 4.00/4.10 source that
        // merely declares atomic_uint without the directive is untouched.
        // ES sources are left alone.
        const bool needsAtomicCounterFloor =
            versionNumber > 0 && versionNumber < 420 &&
            !containsIdentifier(versionLine, "es") &&
            (hasExtensionDirective(result.source, "GL_ARB_shader_atomic_counters") ||
             hasExtensionDirective(result.source, "GL_ARB_shader_atomic_counter_ops"));
        // A source that enables GL_AMD_gpu_shader_half_float below GLSL 4.50
        // cannot compile through the front end at its own version: the
        // front end registers its float16 types and built-ins for desktop
        // profiles from 4.50 only, while the corpus written against the
        // extension declares `#version 400`. Raise to 4.50 -- keyed on the
        // `#extension` directive, the only place these sources name the
        // extension. ES sources are left alone.
        const bool needsHalfFloatFloor =
            versionNumber > 0 && versionNumber < 450 &&
            !containsIdentifier(versionLine, "es") &&
            hasExtensionDirective(result.source, "GL_AMD_gpu_shader_half_float");
        // GL_EXT_gpu_shader4's shadow2DArrayOffset becomes the core
        // textureOffset on a sampler2DArrayShadow (kGpuShader4OffsetShadowForms
        // above), a GLSL 4.30 lookup the front end refuses below 4.30. Raise a
        // source that enables the extension and names the function, in code or
        // in a #define body, to 4.30. ES and compute sources are left alone.
        const bool needsGpuShader4ShadowArrayOffsetFloor =
            hasGpuShader4Directive && versionNumber > 0 &&
            versionNumber < 430 && stage != GL_COMPUTE_SHADER &&
            !containsIdentifier(versionLine, "es") &&
            containsIdentifier(maskCommentsAndStrings(result.source),
                               "shadow2DArrayOffset");
        const bool needsFloorUpgrade =
            versionNumber > 0 &&
            ((versionNumber < 140 && !isCompat) ||
             (isTessStage && versionNumber < 150) ||
             (hasGpuShader4Directive && versionNumber < 150) ||
             (needsExplicitLocationPreamble && versionNumber < 330) ||
             needsLineContinuationFloor || needsComputeFloor ||
             needsAtomicCounterFloor || needsHalfFloatFloor ||
             needsGpuShader4ShadowArrayOffsetFloor);
        if (needsFloorUpgrade) {
            legacy.upgradedVersion = true;
            // Glslang exposes preprocessor line continuations to its Vulkan
            // frontend only at GLSL 4.20+. Piglit's compatibility TES uses
            // a multiline INTERP_QUAD macro, so select that frontend floor
            // when legacy colors and a continued directive occur together;
            // ordinary legacy inputs continue to use the 3.30 floor.
            const std::string_view replacement =
                needsHalfFloatFloor
                    ? "#version 450 core"
                    : needsGpuShader4ShadowArrayOffsetFloor
                          ? "#version 430 core"
                          : (needsLineContinuationFloor || needsComputeFloor ||
                             needsAtomicCounterFloor)
                                ? "#version 420 core"
                                : "#version 330 core";
            const std::size_t lineLen = versionEol - versionStart;
            result.source.replace(versionStart, lineLen, replacement);
            versionEol = versionStart + replacement.size();
        } else if (isCompat) {
            result.wasCompatProfile = true;
            // Replace `compatibility` with `core` in-place. Same physical
            // line, so glslang error messages on line 1 still point at
            // the version directive correctly.
            const std::size_t compatPos =
                result.source.find("compatibility", versionStart);
            constexpr std::size_t kCompatLen =
                sizeof("compatibility") - 1;
            constexpr std::size_t kCoreLen = sizeof("core") - 1;
            if (compatPos != std::string::npos && compatPos < versionEol) {
                result.source.replace(compatPos, kCompatLen, "core");
                // The string shrank by (kCompatLen - kCoreLen) bytes,
                // so the EOL index moves back by the same amount.
                versionEol -= (kCompatLen - kCoreLen);
            }
        }
        // The Vulkan front end accepts ES sources from 3.10 only ("ES
        // shaders for SPIR-V require version 310 or above"). Desktop GL
        // admits an ES 3.00 source through GL_ARB_ES3_compatibility; raise
        // it to 3.10, whose language is a superset of 3.00. The __VERSION__
        // fidelity step (3c) restores 300 in the macro's references.
        {
            const std::string_view currentLine(
                result.source.data() + versionStart, versionEol - versionStart);
            if (parseVersionNumber(currentLine) == 300 && isEsVersionLine(currentLine)) {
                legacy.upgradedVersion = true;
                const std::string_view replacement = "#version 310 es";
                result.source.replace(versionStart, currentLine.size(), replacement);
                versionEol = versionStart + replacement.size();
            }
        }
    } else if (hasGpuShader4Directive && stage != GL_COMPUTE_SHADER &&
               containsIdentifier(maskCommentsAndStrings(result.source),
                                  "shadow2DArrayOffset")) {
        // A source without #version is compiled at the version its caller
        // hands the front end, 3.30. One that enables GL_EXT_gpu_shader4
        // and names shadow2DArrayOffset needs 4.30, as above, so it is
        // given the line; section 6 keeps the source's own line numbers.
        static constexpr std::string_view kVersion430Line =
            "#version 430 core\n";
        result.source.insert(0, kVersion430Line);
        legacy.upgradedVersion = true;
        versionLineInserted = true;
        versionStart = 0;
        versionEol = kVersion430Line.size() - 1;
    }
    if (legacy.attrColor || legacy.attrSecondaryColor ||
        legacy.usesFrontColor || legacy.usesBackColor ||
        legacy.usesFrontSecondaryColor || legacy.usesBackSecondaryColor ||
        legacy.usesFrontColorInput || legacy.usesBackColorInput ||
        legacy.usesFrontSecondaryColorInput ||
        legacy.usesBackSecondaryColorInput ||
        legacy.usesFragmentColor || legacy.usesFragmentSecondaryColor) {
        (void)stripArbCompatibilityDirectives(result.source);
    }

    // GLSL 1.30 compatibility exposes gl_MaxClipPlanes, but glslang's
    // Vulkan front-end reports the legacy constant as zero. AppGL exposes
    // eight legacy clip planes, matching its clip-distance capacity.
    if (legacyColorBuiltinsLegal &&
        containsIdentifier(source, "gl_MaxClipPlanes") &&
        result.source.find("#define gl_MaxClipPlanes") == std::string::npos) {
        const std::string compatDefine = "#define gl_MaxClipPlanes 8\n";
        const std::size_t versionPos = result.source.find("#version");
        if (versionPos != std::string::npos) {
            const std::size_t eol = result.source.find('\n', versionPos);
            const std::size_t insertAt =
                eol == std::string::npos ? result.source.size() : eol + 1;
            result.source.insert(insertAt, compatDefine);
        } else {
            result.source.insert(0, compatDefine);
        }
        result.didRewrite = true;
    }
    // glslang declares these four compatibility-only limits for every
    // desktop version and profile, and this rewrite has already erased the
    // signals it would need to tell core from compatibility (legacy versions
    // floored to 330 core, the compatibility token swapped for core, no
    // GL_ARB_compatibility knowledge). Outside the compatibility gate a use
    // becomes an undeclared identifier, as the GLSL 1.40+ core languages
    // require.
    if (!legacyColorBuiltinsLegal) {
        std::string undeclaredLimits;
        for (const char* limit : {"gl_MaxLights", "gl_MaxClipPlanes",
                                  "gl_MaxTextureUnits",
                                  "gl_MaxTextureCoords"}) {
            if (containsIdentifier(source, limit)) {
                undeclaredLimits += std::string("#define ") + limit +
                                    " appgl_core_undeclared_" + limit + "\n";
            }
        }
        if (!undeclaredLimits.empty()) {
            std::size_t limitsVersionStart = std::string::npos;
            const std::size_t limitsVersionEol =
                findVersionLineEnd(result.source, &limitsVersionStart);
            if (limitsVersionEol == std::string::npos) {
                result.source.insert(0, undeclaredLimits);
            } else if (limitsVersionEol >= result.source.size()) {
                result.source.append("\n" + undeclaredLimits);
            } else {
                result.source.insert(limitsVersionEol + 1, undeclaredLimits);
            }
            result.didRewrite = true;
        }
    }

    // ---- 2b. Strip extension directives unknown to glslang ----------------
    // Under Vulkan-targeted compilation, some GL_ARB extensions exist as
    // core features in Vulkan/SPIR-V but glslang's Vulkan front-end
    // doesn't register them as known extension names. The `#extension`
    // directive then fails with "extension not supported." Comment out
    // only those directives — extensions that glslang DOES recognize
    // (like GL_ARB_compute_shader, GL_ARB_shader_image_load_store) must
    // be kept so glslang enables the corresponding functionality.
    {
        // The shader subroutine extension is not in this list: the runtime hands
        // the front end the names it advertises that the front end's table does
        // not register, and the front end takes a directive for one of them and
        // keeps its behaviour. The directive must reach it, because the extension
        // makes `subroutine` a keyword below GLSL 4.00 (its change to section
        // 3.6), which the front end applies when the directive turns it on.
        static const char* const kUnknownExtensions[] = {
            "GL_ARB_arrays_of_arrays",
            "GL_ARB_cull_distance",
            "GL_ARB_texture_query_levels",
            "GL_EXT_gpu_shader4",
        };
        bool strippedArraysOfArrays = false;
        bool strippedCullDistance = false;
        bool strippedTextureQueryLevels = false;
        bool strippedGpuShader4 = false;
        for (const char* ext : kUnknownExtensions) {
            std::string needle = std::string("#extension ") + ext;
            std::size_t pos = 0;
            while ((pos = result.source.find(needle, pos)) != std::string::npos) {
                // Comment out the entire line by replacing `#extension`
                // with `// xtension` (same length to preserve offsets).
                result.source.replace(pos, 10, "// xtensio");
                result.didRewrite = true;
                pos += 10;
                if (std::string(ext) == "GL_ARB_arrays_of_arrays") {
                    strippedArraysOfArrays = true;
                } else if (std::string(ext) == "GL_ARB_cull_distance") {
                    strippedCullDistance = true;
                } else if (std::string(ext) == "GL_ARB_texture_query_levels") {
                    strippedTextureQueryLevels = true;
                } else if (std::string(ext) == "GL_EXT_gpu_shader4") {
                    strippedGpuShader4 = true;
                }
            }
        }
        (void)strippedGpuShader4;
        // The gl_TexCoord input transport of a standard geometry stage is an
        // array of arrays too; it takes the same front-end view.
        const bool declaresArraysOfArrays =
            legacy.usesTexCoordInput && isStandardGeometryStage;
        if (strippedArraysOfArrays || declaresArraysOfArrays) {
            // The 4.30 view below has no `attribute` keyword; a vertex
            // source written against 1.20 with the extension keeps its
            // inputs under the core spelling.
            if (isVertex && containsIdentifier(result.source, "attribute")) {
                replaceCodeIdentifier(result.source, "attribute", "in");
            }
            // Glslang's Vulkan front-end does not recognize the ARB token,
            // and after we comment out the directive it still gates
            // arrays-of-arrays syntax on GLSL 4.30. Upgrade the frontend
            // view only; AppGL still exposes the original GL extension.
            std::size_t versionPos = result.source.find("#version");
            if (versionPos != std::string::npos) {
                std::size_t eol = result.source.find('\n', versionPos);
                if (eol != std::string::npos) {
                    const std::string_view versionLine(
                        result.source.data() + versionPos,
                        eol - versionPos);
                    const int versionNumber = parseVersionNumber(versionLine);
                    if (versionNumber > 0 && versionNumber < 430) {
                        const std::size_t lineLen = eol - versionPos;
                        const std::string newLine = "#version 430 core";
                        result.source.replace(versionPos, lineLen, newLine);
                    }
                }
            }
        }
        if (strippedTextureQueryLevels) {
            // Glslang's Vulkan front-end does not know the ARB extension
            // token, but textureQueryLevels is accepted as core GLSL 4.30.
            // CTS uses #version 400 + the extension; upgrade that frontend
            // view while preserving the original GL-facing extension advert.
            std::size_t versionPos = result.source.find("#version");
            if (versionPos != std::string::npos) {
                std::size_t eol = result.source.find('\n', versionPos);
                if (eol != std::string::npos) {
                    const std::string_view versionLine(
                        result.source.data() + versionPos,
                        eol - versionPos);
                    const int versionNumber = parseVersionNumber(versionLine);
                    if (versionNumber > 0 && versionNumber < 430) {
                        const std::size_t lineLen = eol - versionPos;
                        const std::string newLine = "#version 430 core";
                        result.source.replace(versionPos, lineLen, newLine);
                    }
                }
            }
        }
        // When we strip #extension GL_ARB_cull_distance, the built-in
        // constants `gl_MaxCullDistances` and `gl_MaxCombinedClipAndCullDistances`
        // that come with the extension also disappear from glslang's known
        // identifiers. CTS's cull_distance.coverage test uses those built-ins
        // directly in its shader body, causing "undeclared identifier" errors.
        // Inject compat const substitutes at the top of the source (after
        // the #version line) so the shader compiles and samples the minimum
        // values the GL 4.5 spec guarantees (both are 8 per §23.4).
        if (strippedCullDistance) {
            // Sprint 17 Day 9+ R13 sub-bank items 7+8: when the source
            // declares `#extension GL_ARB_cull_distance` and we strip
            // it (because glslang's Vulkan front-end doesn't recognize
            // the extension token), the user's `in float gl_CullDistance
            // [N];` / `out float gl_CullDistance[N];` redeclarations
            // and any direct `gl_CullDistance[i]` reads in the shader
            // body lose glslang's built-in identifier — under
            // `#version 150` (or any pre-450) gl_CullDistance is
            // unknown without the extension, so glslang reports
            // "identifiers starting with gl_ are reserved" on the
            // redeclaration line. Upgrade `#version` to 460 so
            // gl_CullDistance is accepted as a core built-in (added
            // GLSL 4.5). The 460 target matches the rest of AppGL's
            // SPIR-V translation context (max GL we advertise) and
            // keeps the Vulkan front-end happy. Surfaces:
            // `cull_distance.functional_test_item_7_*` (24F) +
            // `cull_distance.functional_test_item_8_*_points` (8F).
            std::size_t versionPos = result.source.find("#version");
            if (versionPos != std::string::npos) {
                std::size_t eol = result.source.find('\n', versionPos);
                if (eol != std::string::npos) {
                    const std::string_view versionLine(
                        result.source.data() + versionPos,
                        eol - versionPos);
                    const int versionNumber = parseVersionNumber(versionLine);
                    if (versionNumber > 0 && versionNumber < 450) {
                        // Replace `#version <N>` (and any optional
                        // profile token; the test sources use just
                        // `#version 150`) with `#version 460 core`.
                        const std::size_t lineLen = eol - versionPos;
                        const std::string newLine = "#version 460 core";
                        result.source.replace(versionPos, lineLen, newLine);
                        // Adjust eol to the new line length so the
                        // `compatDefines` insert below lands at the
                        // right offset.
                        eol = versionPos + newLine.size();
                    }
                }
            }
            // Use #define rather than `const int` declarations — the shader
            // still has subsequent `#extension` directives (GL_ARB_compute_shader
            // etc.), and GLSL requires all #extensions to precede any regular
            // declarations. Preprocessor defines are safe to emit before them.
            // GL 4.5 spec §23.4 guarantees both values are at least 8.
            const std::string compatDefines =
                "\n#define gl_MaxCullDistances 8\n"
                "#define gl_MaxCombinedClipAndCullDistances 8\n";
            std::size_t versionPos2 = result.source.find("#version");
            if (versionPos2 != std::string::npos) {
                std::size_t eol2 = result.source.find('\n', versionPos2);
                if (eol2 != std::string::npos) {
                    result.source.insert(eol2 + 1, compatDefines);
                }
            } else {
                result.source.insert(0, compatDefines);
            }
        }
    }

    // ---- 2c. GL_KHR_blend_equation_advanced front-end shim --------------
    //
    // AppGL implements the extension's draw-time semantics outside SPIR-V:
    // the fragment shader qualifier is metadata for validation, not a value
    // that needs to survive into MSL. Glslang's Vulkan front-end does not
    // reliably accept the KHR directive/layout vocabulary, so keep the GLSL
    // preprocessor contract (`GL_KHR_blend_equation_advanced == 1`) and strip
    // the extension-only declarations before translation.
    bool didAdvancedBlendFixup = false;
    const bool hasAdvancedBlendSyntax =
        result.source.find("GL_KHR_blend_equation_advanced") !=
            std::string::npos ||
        result.source.find("blend_support_") != std::string::npos;
    if (hasAdvancedBlendSyntax) {
        const std::string defineLine =
            "#ifndef GL_KHR_blend_equation_advanced\n"
            "#define GL_KHR_blend_equation_advanced 1\n"
            "#endif\n";
        if (result.source.find("#define GL_KHR_blend_equation_advanced") ==
            std::string::npos) {
            std::size_t insertAt = 0;
            const std::size_t versionPos = result.source.find("#version");
            if (versionPos != std::string::npos) {
                const std::size_t eol = result.source.find('\n', versionPos);
                insertAt = (eol == std::string::npos) ? result.source.size() : eol + 1;
            }
            result.source.insert(insertAt, defineLine);
            didAdvancedBlendFixup = true;
        }

        std::size_t pos = 0;
        while ((pos = result.source.find("#extension GL_KHR_blend_equation_advanced", pos)) !=
               std::string::npos) {
            result.source.replace(pos, 10, "// xtensio");
            didAdvancedBlendFixup = true;
            pos += 10;
        }

        pos = 0;
        while ((pos = result.source.find("blend_support_", pos)) != std::string::npos) {
            std::size_t lineStart = result.source.rfind('\n', pos);
            lineStart = (lineStart == std::string::npos) ? 0 : lineStart + 1;
            std::size_t lineEnd = result.source.find('\n', pos);
            if (lineEnd == std::string::npos) lineEnd = result.source.size();
            const std::string_view line(
                result.source.data() + lineStart, lineEnd - lineStart);
            if (line.find("layout") != std::string_view::npos &&
                line.find("out") != std::string_view::npos) {
                result.source.insert(lineStart, "//");
                didAdvancedBlendFixup = true;
                pos = lineEnd + 2;
            } else {
                pos += sizeof("blend_support_") - 1;
            }
        }
    }

    // ---- 3. Decide whether to inject preamble ----------------------------
    // We inject when EITHER the original source was compat profile, OR
    // the fw¹⁹ version-floor upgrade triggered, OR any matrix identifier
    // was used, OR any legacy compat feature was exercised. All four
    // paths mean the preamble has something to contribute.
    const bool needPreamble = result.usage.any() || legacy.any();
    const bool didAnyRewrite =
        result.wasCompatProfile || legacy.upgradedVersion || needPreamble ||
        didAdvancedBlendFixup || usesFfAggregates;
    // ---- 3b. Unconditional CTS fixups — run before early-return ----------
    // `sampler` is used as a plain variable name in CTS shaders (e.g.
    // `uniform usampler2DArray sampler;`). glslang rejects it as a
    // reserved word. Rename unconditionally regardless of compat rewrite.
    bool didSamplerFixup = false;
    if (containsIdentifier(result.source, "sampler")) {
        replaceIdentifier(result.source, "sampler", "_appgl_sampler");
        didSamplerFixup = true;
    }
    // RC-D23: strip ESSL precision qualifiers on sampler types.
    {
        std::size_t searchPos = 0;
        while (true) {
            const std::size_t pIdx = result.source.find("precision", searchPos);
            if (pIdx == std::string::npos) break;
            if (pIdx > 0 && isIdentChar(result.source[pIdx - 1])) {
                searchPos = pIdx + 1;
                continue;
            }
            std::size_t eol = result.source.find('\n', pIdx);
            if (eol == std::string::npos) eol = result.source.size();
            const std::string_view line(result.source.data() + pIdx, eol - pIdx);
            if (line.find("sampler") != std::string_view::npos ||
                line.find("Sampler") != std::string_view::npos ||
                line.find("_appgl_sampler") != std::string_view::npos) {
                result.source.insert(pIdx, "//");
                searchPos = eol + 2;
                didSamplerFixup = true;
            } else {
                searchPos = eol;
            }
        }
    }

    bool didGpuShader4TruncateFixup = false;
    if (hasGpuShader4Directive && containsIdentifier(result.source, "truncate")) {
        didGpuShader4TruncateFixup =
            replaceFunctionIdentifier(result.source, "truncate", "trunc");
    }
    bool didGpuShader4LexicalFixup = false;
    if (hasGpuShader4Directive) {
        if (isVertex && containsIdentifier(result.source, "attribute")) {
            didGpuShader4LexicalFixup =
                replaceCodeIdentifier(result.source, "attribute", "in");
        }
        if (containsIdentifier(result.source, "unsigned")) {
            didGpuShader4LexicalFixup =
                replaceCodeUnsignedInt(result.source) || didGpuShader4LexicalFixup;
        }
    }
    bool didGpuShader4ShadowFixup = false;
    std::string gpuShader4ShadowPreamble;
    // The legacy view renames every legacy lookup. Any other source calls the
    // lookups of GL_ARB_texture_rectangle and GL_EXT_texture_array while it
    // enables the extension; GL_ARB_texture_rectangle is enabled unless the
    // source disables it (the extension specifies an implicit "#extension
    // GL_ARB_texture_rectangle : require"). ES has neither extension.
    const bool legacyTextureAliasPath =
        result.wasCompatProfile || legacy.upgradedVersion ||
        versionEol == std::string::npos;
    LegacyLookupScope lookupScope;
    lookupScope.legacyView = legacyTextureAliasPath;
    if (!sourceUsesEsProfile(result.source)) {
        lookupScope.textureRectangle = effectiveExtensionEnabled(
            result.source, "GL_ARB_texture_rectangle", true);
        lookupScope.textureArray = effectiveExtensionEnabled(
            result.source, "GL_EXT_texture_array", false);
    }
    if (result.source.find("shadow") != std::string::npos) {
        for (const auto& wrapper : kGpuShader4ShadowWrappers) {
            if (!hasGpuShader4Directive &&
                !wrapper.coreLegacyWithoutGpuShader4 &&
                !lookupScope.extensionFunctionEnabled(wrapper.legacyName)) {
                continue;
            }
            if (!containsIdentifier(result.source, wrapper.legacyName)) {
                continue;
            }
            bool replaced = false;
            if (!hasGpuShader4Directive) {
                // Legacy Piglit shaders commonly route these two builtins
                // through an object-like macro (`#define textureInst
                // shadow1D`). The code-only call rewriter deliberately skips
                // preprocessor lines, so rewrite the complete identifier for
                // this narrowly approved pair before adding the wrapper.
                replaceIdentifier(result.source,
                                  wrapper.legacyName,
                                  wrapper.helperName);
                replaced = true;
            } else {
                // A source may name the function only in a #define body
                // (`#define textureInst shadow1DArray`, then
                // `textureInst(...)`), which the code-only replacer skips:
                // the body is renamed too, as the GL_ARB_shader_texture_lod
                // tables below are.
                const bool inCode = replaceCodeFunctionIdentifier(
                    result.source, wrapper.legacyName, wrapper.helperName);
                const bool inMacro = replaceDefineBodyIdentifier(
                    result.source, wrapper.legacyName, wrapper.helperName);
                replaced = inCode || inMacro;
            }
            if (replaced) {
                gpuShader4ShadowPreamble.append(wrapper.commonSource);
                if (implicitLodStage && wrapper.fragmentSource) {
                    gpuShader4ShadowPreamble.append(wrapper.fragmentSource);
                }
                didGpuShader4ShadowFixup = true;
            }
        }
        if (hasGpuShader4Directive) {
            for (const auto& form : kGpuShader4OffsetShadowForms) {
                if (!containsIdentifier(result.source, form.legacyName)) {
                    continue;
                }
                for (const std::size_t count : renameGpuShader4OffsetShadowUses(
                         result.source, form.legacyName)) {
                    gpuShader4ShadowPreamble.append(
                        gpuShader4OffsetShadowMacro(form, count));
                    didGpuShader4ShadowFixup = true;
                }
            }
        }
    }
    // A legacy lookup this rewrite renames onto a core name the shader
    // declares itself is renamed to its forwarding function instead, here,
    // before the renames below, which then find nothing left of it.
    std::string legacyLookupForwarders;
    {
        const std::string original(source.begin(), source.end());
        for (const auto& forwarder : kLegacyLookupForwarders) {
            const std::string_view name = forwarder.legacyName;
            const bool renamedHere =
                hasGpuShader4Directive || lookupScope.renames(name) ||
                (name == "texture2D" && legacy.rewroteTexture2D) ||
                (name == "textureCube" && legacy.rewroteTextureCube);
            if (!renamedHere || !containsIdentifier(result.source, name) ||
                !sourceDeclaresName(original, forwarder.coreName)) {
                continue;
            }
            replaceIdentifier(result.source, name,
                              legacyLookupForwarderName(name));
            appendLegacyLookupForwarder(legacyLookupForwarders, forwarder,
                                        implicitLodStage, hasGpuShader4Directive);
        }
    }
    bool didGpuShader4TextureAliasFixup = false;
    if (hasGpuShader4Directive &&
        (result.source.find("texture") != std::string::npos ||
         result.source.find("texelFetch") != std::string::npos)) {
        for (const auto& alias : kGpuShader4TextureAliases) {
            if (!containsIdentifier(result.source, alias.legacyName)) {
                continue;
            }
            didGpuShader4TextureAliasFixup =
                replaceCodeFunctionIdentifier(result.source,
                                              alias.legacyName,
                                              alias.coreName) ||
                didGpuShader4TextureAliasFixup;
        }
    }
    // shadow1DLod, shadow2DLod and their Proj forms are also the language's
    // own lookups (GLSL 1.10 section 8.7, in vertex shaders; in every stage
    // from 1.30, deprecated, and in the compatibility profile; the
    // declared-version check refuses them in a fragment shader below 1.30
    // without an extension that allows them there), so the legacy view
    // renames them through the same helpers without the directive.
    if (!hasShaderTextureLodDirective && !hasGpuShader4Directive &&
        (result.wasCompatProfile || legacy.upgradedVersion ||
         versionEol == std::string::npos) &&
        result.source.find("shadow") != std::string::npos) {
        for (const auto& wrapper : kShaderTextureLodShadowWrappers) {
            if (!wrapper.coreLegacyWithoutGpuShader4 ||
                !containsIdentifier(result.source, wrapper.legacyName)) {
                continue;
            }
            const bool inCode = replaceCodeIdentifier(
                result.source, wrapper.legacyName, wrapper.helperName);
            const bool inMacro = replaceDefineBodyIdentifier(
                result.source, wrapper.legacyName, wrapper.helperName);
            if (inCode || inMacro) {
                gpuShader4ShadowPreamble.append(wrapper.commonSource);
                didGpuShader4ShadowFixup = true;
            }
        }
    }
    if (hasShaderTextureLodDirective) {
        // Both replacers: the corpus names these functions through #define
        // bodies as often as at call sites.
        for (const auto& wrapper : kShaderTextureLodShadowWrappers) {
            if (!containsIdentifier(result.source, wrapper.legacyName)) {
                continue;
            }
            const bool inCode = replaceCodeIdentifier(
                result.source, wrapper.legacyName, wrapper.helperName);
            const bool inMacro = replaceDefineBodyIdentifier(
                result.source, wrapper.legacyName, wrapper.helperName);
            if (inCode || inMacro) {
                gpuShader4ShadowPreamble.append(wrapper.commonSource);
                didGpuShader4ShadowFixup = true;
            }
        }
        for (const auto& alias : kShaderTextureLodAliases) {
            if (!containsIdentifier(result.source, alias.legacyName)) {
                continue;
            }
            const bool inCode = replaceCodeIdentifier(
                result.source, alias.legacyName, alias.coreName);
            const bool inMacro = replaceDefineBodyIdentifier(
                result.source, alias.legacyName, alias.coreName);
            didGpuShader4TextureAliasFixup =
                inCode || inMacro || didGpuShader4TextureAliasFixup;
        }
    }
    const bool anyLegacyLookupRenamed =
        lookupScope.legacyView || lookupScope.textureRectangle ||
        lookupScope.textureArray;
    bool didLegacyDesktopTextureAliasFixup = false;
    if (anyLegacyLookupRenamed &&
        result.source.find("texture") != std::string::npos) {
        didLegacyDesktopTextureAliasFixup =
            replaceLegacyDesktopTextureCalls(result.source, lookupScope);
    }
    bool didLegacyTextureAliasMacroFixup = false;
    if (anyLegacyLookupRenamed &&
        result.source.find("#define") != std::string::npos &&
        result.source.find("texture") != std::string::npos) {
        didLegacyTextureAliasMacroFixup =
            rewriteLegacyTextureAliasMacros(result.source, lookupScope);
    }

    // ---- 3b. `centroid` / `invariant` as identifiers at GLSL 1.10 ------
    // Both words are identifiers in 1.10 and keywords from 1.20 on; the
    // front end sees the promoted version and refuses them as names. A
    // 1.10 source (declared, or by default) that names either keeps its
    // meaning under a private spelling. GL_EXT_gpu_shader4 makes
    // `centroid` a keyword at 1.10 and leaves `invariant` a name, so a
    // source that enables it keeps `centroid` (its directive is read on the
    // text as handed over: step 2b has turned it into a comment).
    // Preprocessor lines (`#pragma STDGL invariant(all)`) are never touched.
    bool didLegacyIdentifierFixup = false;
    {
        const std::string declaredSource(source.begin(), source.end());
        std::size_t declaredStart = std::string::npos;
        const std::size_t declaredEol =
            findVersionLineEnd(declaredSource, &declaredStart);
        int declaredVersion = 110;
        bool esProfile = false;
        if (declaredEol != std::string::npos) {
            const std::string_view versionLine(
                declaredSource.data() + declaredStart,
                declaredEol - declaredStart);
            declaredVersion = parseVersionNumber(versionLine);
            esProfile = containsIdentifier(versionLine, "es");
        }
        if (declaredVersion == 110 && !esProfile) {
            for (const char* word : {"centroid", "invariant"}) {
                if (gpuShader4Enabled && std::strcmp(word, "centroid") == 0) {
                    continue;
                }
                if (containsIdentifier(result.source, word)) {
                    didLegacyIdentifierFixup =
                        replaceCodeIdentifier(result.source, word,
                                              std::string("appgl_ident_") + word) ||
                        didLegacyIdentifierFixup;
                }
            }
        }
    }

    // ---- 3c. `__VERSION__` fidelity across a `#version` promotion --------
    // Every version-changing site above (the pre-140 floor upgrade to
    // `#version 330 core`, the 420 line-continuation floor, the
    // stripped-ARB 430/460 upgrades) leaves glslang reporting the
    // REWRITTEN number from `__VERSION__`. Compare the version the shader
    // DECLARED against the version actually present now, and restore the
    // declared one in the macro's ordinary references. This runs last so
    // it sees the final `#version`, whichever site produced it.
    //
    // A source that declared no `#version` at all targets 1.10 (GLSL 4.60
    // §3.3); the front end is handed a default version instead, whether or
    // not a `#version` line was inserted, so the macro's references are
    // restored to 110 for a source that wrote none.
    bool didVersionMacroFixup = false;
    if (result.source.find("__VERSION__") != std::string::npos) {
        const std::string originalSource(source.begin(), source.end());
        std::size_t declaredStart = std::string::npos;
        const std::size_t declaredEol =
            findVersionLineEnd(originalSource, &declaredStart);
        std::size_t currentStart = std::string::npos;
        const std::size_t currentEol =
            findVersionLineEnd(result.source, &currentStart);
        if (declaredEol != std::string::npos &&
            currentEol != std::string::npos) {
            const int declaredVersion = parseVersionNumber(std::string_view(
                originalSource.data() + declaredStart,
                declaredEol - declaredStart));
            const int currentVersion = parseVersionNumber(std::string_view(
                result.source.data() + currentStart,
                currentEol - currentStart));
            if (declaredVersion > 0 && currentVersion > 0 &&
                currentVersion != declaredVersion) {
                didVersionMacroFixup = substituteDeclaredVersionMacro(
                    result.source, declaredVersion);
            }
        } else if (declaredEol == std::string::npos) {
            // No `#version` line anywhere: nothing is inserted, the front
            // end is handed its default number, and only the macro's
            // references carry the 1.10 the source is entitled to.
            didVersionMacroFixup = substituteDeclaredVersionMacro(
                result.source, 110);
        }
    }

    if (!didAnyRewrite && !didSamplerFixup && !didGpuShader4TruncateFixup &&
        !didGpuShader4LexicalFixup && !didGpuShader4ShadowFixup &&
        !didGpuShader4TextureAliasFixup &&
        !didLegacyDesktopTextureAliasFixup &&
        !didLegacyTextureAliasMacroFixup &&
        !didVersionMacroFixup && !didLegacyIdentifierFixup &&
        legacyLookupForwarders.empty()) {
        return result;
    }
    result.didRewrite = true;

    if (respellsCompatibilityProfileMacro) {
        respellCompatibilityProfileMacro(result.source);
    }

    // ---- 4. Source-text rewrites -----------------------------------------
    // Order matters: each identifier replacement must not create text
    // that later passes would recognize as a rewrite target.
    //
    //   - `texture2D(` → `texture(` and `textureCube(` → `texture(`
    //     replace function names. Neither collides with the identifier
    //     rewrites that follow.
    //
    //   - `shadow2DProj(` → `appgl_shadow2DProj(` (Phase 8X Group 4d
    //     follow-up²¹). fw¹⁹ flat-renamed `shadow2DProj` to the core
    //     `textureProj`, which silently broke the return-type contract:
    //     legacy `shadow2DProj(sampler2DShadow, vec4)` returns `vec4`
    //     (the comparison result expanded by GL_DEPTH_TEXTURE_MODE),
    //     but core-3.30 `textureProj(sampler2DShadow, vec4)` returns a
    //     plain `float`. Any chained `.r`/`.x`/`.a` access after the
    //     rename then gets rejected by glslang as "scalar swizzle :
    //     not supported" (fw²⁰-verification §4 pinned it in Spring's
    //     `ModelFragProg.glsl` `USE_SHADOWS == 1` branch). Instead,
    //     fw²¹ routes call sites to a synthesized preamble helper
    //     `appgl_shadow2DProj(sampler2DShadow, vec4) -> vec4` that
    //     wraps `textureProj` and broadcasts the scalar result into a
    //     vec4, preserving the legacy return-type contract end-to-end.
    //     The substitution is routed ahead of `texture2D → texture`
    //     so the prefix-match order stays consistent for anyone
    //     reading the rewrites top-to-bottom.
    //
    //   - `varying` is an unqualified storage class; we rewrite it to
    //     `in` (FS) or `out` (VS) via a word-boundary replace. Non-raster
    //     stages (compute/etc.) leave `varying` alone — they're compile
    //     errors for a different reason and we don't need to second-
    //     guess glslang there.
    //
    //   - `gl_Vertex`/`gl_Normal`/`gl_Color`/`gl_MultiTexCoordN` are
    //     rewritten to their `appgl_*` forms via word-boundary replace.
    //     The preamble will then declare them as `layout(location=N) in`
    //     attributes so Spring's existing `glVertexAttribPointer` calls
    //     bind to the right slot.
    //
    //   - `gl_FragColor`/`gl_FragData[N]` are rewritten to `appgl_*`
    //     forms. The preamble declares matching `out` variables.
    //
    //   - `gl_TexCoord[N]` is left alone at the identifier level; the
    //     preamble `#define gl_TexCoord appgl_TexCoord` expands it.
    //
    //   - `gl_Fog.color` etc. are literal-substring rewrites to
    //     `appgl_FogColor` (etc.). Literal rather than identifier
    //     because `gl_Fog` alone is not meaningful (the dot suffix is
    //     what makes the reference).
    //
    //   - `gl_LightSource[i].field` is parsed and rewritten by
    //     `rewriteLightSourceSubscripts` which handles arbitrary
    //     subscript expressions.
    //
    //   - `gl_ClipVertex` is rewritten to `appgl_ClipVertex` (a
    //     stage-bridged `out` in VS / `in` in FS).
    // fw²¹ — `shadow2DProj` is renamed to the synthesized helper
    // `appgl_shadow2DProj` (emitted in preamble section 5h), NOT the
    // core `textureProj`. See the docblock above for why the flat
    // rename is semantically wrong (return-type contract break on
    // `sampler2DShadow`). Routed first so the substitution is obvious
    // when reading the rewrites top-to-bottom.
    if (legacy.rewroteShadow2DProj) {
        replaceIdentifier(result.source, "shadow2DProj",
                          "appgl_shadow2DProj");
    }
    // Same treatment for the 1D sibling. `replaceIdentifier` (not the
    // code-only `replaceCodeFunctionIdentifier`) because Piglit's
    // tex-miplevel-selection routes the call through an object-like macro
    // — `#define textureInst shadow1DProj` — and the code-only rewriter
    // deliberately skips preprocessor lines.
    if (legacy.rewroteShadow1DProj) {
        replaceIdentifier(result.source, "shadow1DProj",
                          "appgl_shadow1DProj");
    }
    // Transposed matrix builtins → `transpose()` of the mirrored matrix.
    // The `gl_*` operand left behind is itself rewritten by the section-5a
    // `#define gl_ModelViewMatrix appgl_ModelViewMatrix` preamble, so the
    // reference resolves without a second pass here. Longest spellings
    // first is not required (whole-identifier matching keeps
    // `...MatrixInverseTranspose` distinct from `...MatrixTranspose`) but
    // the order mirrors the geometry-stage block for readability.
    if (anyTransposeMatrix) {
        replaceCodeIdentifier(result.source,
                              "gl_ModelViewMatrixInverseTranspose",
                              "transpose(gl_ModelViewMatrixInverse)");
        replaceCodeIdentifier(result.source,
                              "gl_ProjectionMatrixInverseTranspose",
                              "transpose(gl_ProjectionMatrixInverse)");
        replaceCodeIdentifier(
            result.source,
            "gl_ModelViewProjectionMatrixInverseTranspose",
            "transpose(gl_ModelViewProjectionMatrixInverse)");
        replaceCodeIdentifier(result.source, "gl_ModelViewMatrixTranspose",
                              "transpose(gl_ModelViewMatrix)");
        replaceCodeIdentifier(result.source, "gl_ProjectionMatrixTranspose",
                              "transpose(gl_ProjectionMatrix)");
        replaceCodeIdentifier(result.source,
                              "gl_ModelViewProjectionMatrixTranspose",
                              "transpose(gl_ModelViewProjectionMatrix)");
    }
    // gl_DepthRange.<field> → flat uniform. Literal replacement, same as
    // `gl_Fog.<field>` below: the dotted form is the whole reference.
    if (legacy.usesDepthRangeNear) {
        replaceLiteral(result.source, "gl_DepthRange.near",
                       SynthesizedUniformNames::kDepthRangeNear);
    }
    if (legacy.usesDepthRangeFar) {
        replaceLiteral(result.source, "gl_DepthRange.far",
                       SynthesizedUniformNames::kDepthRangeFar);
    }
    if (legacy.usesDepthRangeDiff) {
        replaceLiteral(result.source, "gl_DepthRange.diff",
                       SynthesizedUniformNames::kDepthRangeDiff);
    }
    if (legacy.rewroteTexture2D) {
        replaceIdentifier(result.source, "texture2D", "texture");
    }
    if (legacy.rewroteTextureCube) {
        replaceIdentifier(result.source, "textureCube", "texture");
    }
    // A legally redeclared gl_TexCoord (`varying`, `in` or `out`, in any
    // stage) would collide with the bridge array the preamble declares
    // under the same name; the redeclaration goes and the bridge carries
    // the slots. An illegal one stays, for the front end to reject.
    if (legacyColorBuiltinsLegal) {
        stripCompatibilityPerVertexMembers(result.source, stage);
        while (eraseLegalTexCoordRedeclaration(result.source)) {
        }
        stripPerVertexBlockMember(result.source, "gl_TexCoord");
    }
    if (legacy.hadVarying) {
        // Only at global scope: a `varying` on an interface block member is
        // not allowed, and stays for the front end to refuse.
        if (gpuShader4Enabled &&
            (isVertex || isStandardGeometryStage || isFragment)) {
            putNoperspectiveBeforeCentroid(result.source);
        }
        if (isVertex || isStandardGeometryStage) {
            // A geometry stage's bare `varying` is an output, as in the
            // vertex stage.
            replaceIdentifierAtGlobalScope(result.source, "varying", "out");
        } else if (isFragment) {
            // GL_EXT_gpu_shader4's `varying out` is an output: only its
            // `out` is left for the front end.
            if (gpuShader4Enabled) {
                blankVaryingBeforeOut(result.source);
            }
            replaceIdentifierAtGlobalScope(result.source, "varying", "in");
        }
    }
    if (legacy.attrVertex) {
        replaceIdentifier(result.source, "gl_Vertex", "appgl_Vertex");
    }
    if (legacy.attrNormal) {
        replaceIdentifier(result.source, "gl_Normal", "appgl_Normal");
    }
    if (legacy.attrColor) {
        (void)eraseGlobalStorageDeclaration(result.source, "gl_Color");
        replaceCodeIdentifier(result.source, "gl_Color", "appgl_Color");
    }
    if (legacy.attrSecondaryColor) {
        (void)eraseGlobalStorageDeclaration(result.source,
                                            "gl_SecondaryColor");
        replaceCodeIdentifier(result.source,
                              "gl_SecondaryColor",
                              "appgl_SecondaryColor");
    }
    if (legacy.attrFogCoord) {
        replaceIdentifier(result.source, "gl_FogCoord", "appgl_FogCoord");
    }
    for (unsigned int i = 0; i < 8; ++i) {
        if (legacy.attrMultiTexCoord[i]) {
            char from[24];
            char to[24];
            std::snprintf(from, sizeof(from), "gl_MultiTexCoord%u", i);
            std::snprintf(to, sizeof(to), "appgl_MultiTexCoord%u", i);
            replaceIdentifier(result.source, from, to);
        }
    }
    // Phase 8X Group 4d follow-up²⁰ — fragment-output consolidation.
    //
    // Some shader corpora (Spring's `ModelFragProg.glsl`) have both
    // `gl_FragData[]` and `gl_FragColor` lexically present in a
    // `#if DEFERRED_MODE == 1 / #else` split. The rewriter scans
    // pre-preprocessor source text, so both usage flags fire even
    // though only one branch is live in any given program variant.
    // fw¹⁹ emitted two separate `layout(location = 0) out` decls
    // (one for `appgl_FragColor`, one for `appgl_FragData[N+1]`),
    // which glslang rejects with `'location' : overlapping use of
    // location 0`. fw²⁰ consolidates: when both forms are observed,
    // rewrite `gl_FragColor` to `appgl_FragData[0]` and emit only
    // the single array declaration. GL aliases `gl_FragColor ≡
    // gl_FragData[0]` at the spec level (ARB_draw_buffers / core
    // compat profile), so the consolidation is semantically
    // lossless — whichever preprocessor branch is live writes to
    // color attachment 0 exactly the same way in both shapes.
    const bool dualFragOutput =
        isFragment && legacy.fragColor && legacy.fragDataMax >= 0;
    if (dualFragOutput) {
        // Order: rewrite `gl_FragColor` first so the resulting
        // `appgl_FragData[0]` substring is written into the source
        // before the `gl_FragData` → `appgl_FragData` pass. The
        // word-boundary replace below is safe either way (the left
        // boundary of the `gl_FragData` substring inside
        // `appgl_FragData` is the identifier char `_`, so the
        // replace is rejected), but the explicit ordering keeps the
        // intent obvious to the next reader.
        replaceIdentifier(result.source, "gl_FragColor",
                          "appgl_FragData[0]");
        replaceIdentifier(result.source, "gl_FragData", "appgl_FragData");
    } else if (legacy.fragColor) {
        replaceIdentifier(result.source, "gl_FragColor", "appgl_FragColor");
    } else if (legacy.fragDataMax >= 0) {
        replaceIdentifier(result.source, "gl_FragData", "appgl_FragData");
    }
    // Fog field rewrites use literal substring because the dot-suffix
    // disambiguates the boundary — `gl_Fog` alone is not a valid
    // reference in compat GLSL.
    if (legacy.usesFogColor) {
        replaceLiteral(result.source, "gl_Fog.color", "appgl_FogColor");
    }
    if (legacy.usesFogDensity) {
        replaceLiteral(result.source, "gl_Fog.density", "appgl_FogDensity");
    }
    if (legacy.usesFogStart) {
        replaceLiteral(result.source, "gl_Fog.start", "appgl_FogStart");
    }
    if (legacy.usesFogEnd) {
        replaceLiteral(result.source, "gl_Fog.end", "appgl_FogEnd");
    }
    if (legacy.usesFogScale) {
        replaceLiteral(result.source, "gl_Fog.scale", "appgl_FogScale");
    }
    if (legacy.usesFogFragCoordInput) {
        rewriteFogFragCoordInputAccess(result.source);
    }
    if (legacy.usesFogFragCoord) {
        replaceIdentifier(result.source,
                          "gl_FogFragCoord",
                          "appgl_FogFragCoord");
    }

    // Standard GS/TCS/TES compatibility colors live as gl_in[] / gl_out[]
    // members. Vulkan-targeted glslang omits those legacy gl_PerVertex
    // members, so carry them through ordinary, stage-specific varying
    // arrays. Distinct boundary names avoid an illegal same-scope in/out
    // declaration collision in TCS and GS sources.
    const char* colorInputDestination = nullptr;
    if (isStandardGeometryStage) {
        colorInputDestination = "Geometry";
    } else if (isTessControl) {
        colorInputDestination = "TessControl";
    } else if (isTessEvaluation) {
        colorInputDestination = "TessEvaluation";
    }
    auto rewriteColorInput = [&](bool used,
                                 const char* legacyName,
                                 const char* internalBase) {
        if (!used || colorInputDestination == nullptr) return;
        const std::string transport = legacyColorTransportName(
            internalBase, colorInputDestination);
        (void)rewriteIndexedInterfaceMemberAccess(
            result.source, "gl_in", legacyName, transport);
    };
    rewriteColorInput(legacy.usesFrontColorInput,
                      "gl_FrontColor", "appgl_FrontColor");
    rewriteColorInput(legacy.usesBackColorInput,
                      "gl_BackColor", "appgl_BackColor");
    rewriteColorInput(legacy.usesFrontSecondaryColorInput,
                      "gl_FrontSecondaryColor",
                      "appgl_FrontSecondaryColor");
    rewriteColorInput(legacy.usesBackSecondaryColorInput,
                      "gl_BackSecondaryColor",
                      "appgl_BackSecondaryColor");

    auto rewriteTessControlColorOutput = [&](bool used,
                                             const char* legacyName,
                                             const char* internalBase) {
        if (!used || !isTessControl) return;
        const std::string transport = legacyColorTransportName(
            internalBase, "TessEvaluation");
        (void)rewriteIndexedInterfaceMemberAccess(
            result.source, "gl_out", legacyName, transport);
    };
    rewriteTessControlColorOutput(legacy.usesFrontColor,
                                  "gl_FrontColor", "appgl_FrontColor");
    rewriteTessControlColorOutput(legacy.usesBackColor,
                                  "gl_BackColor", "appgl_BackColor");
    rewriteTessControlColorOutput(legacy.usesFrontSecondaryColor,
                                  "gl_FrontSecondaryColor",
                                  "appgl_FrontSecondaryColor");
    rewriteTessControlColorOutput(legacy.usesBackSecondaryColor,
                                  "gl_BackSecondaryColor",
                                  "appgl_BackSecondaryColor");
    // gl_ClipVertex rides the same transports: gl_in[i].gl_ClipVertex ->
    // appgl_ClipVertexTo<Stage>[i], gl_out[i].gl_ClipVertex (TCS) ->
    // appgl_ClipVertexToTessEvaluation[i]; the block member goes away and
    // the plain identifier becomes the stage's own `out vec4 appgl_ClipVertex`.
    rewriteColorInput(legacy.usesClipVertexInput,
                      "gl_ClipVertex", "appgl_ClipVertex");
    // gl_in[i].gl_TexCoord[k] in a standard geometry stage reads the vertex
    // stage's fan-out; the trailing [k] stays in place.
    if (legacy.usesTexCoordInput && isStandardGeometryStage) {
        (void)rewriteIndexedInterfaceMemberAccess(
            result.source, "gl_in", "gl_TexCoord",
            legacyColorTransportName("appgl_TexCoord", "Geometry"));
    }
    rewriteTessControlColorOutput(legacy.usesClipVertex,
                                  "gl_ClipVertex", "appgl_ClipVertex");
    if (legacy.usesClipVertex || legacy.usesClipVertexInput) {
        stripPerVertexBlockMember(result.source, "gl_ClipVertex");
    }
    if (legacy.synthesizesLegacyClipPlanes && !isTessControl) {
        ensurePerVertexOutBlockHasClipDistance(result.source);
    }
    if (legacy.usesClipVertex && !isTessControl) {
        replaceIdentifier(result.source, "gl_ClipVertex", "appgl_ClipVertex");
    }

    if (legacy.usesFrontColor) {
        (void)eraseGlobalStorageDeclaration(result.source, "gl_FrontColor");
        replaceCodeIdentifier(result.source,
                              "gl_FrontColor", "appgl_FrontColor");
    }
    if (legacy.usesBackColor) {
        (void)eraseGlobalStorageDeclaration(result.source, "gl_BackColor");
        replaceCodeIdentifier(result.source,
                              "gl_BackColor", "appgl_BackColor");
    }
    if (legacy.usesFrontSecondaryColor) {
        (void)eraseGlobalStorageDeclaration(result.source,
                                            "gl_FrontSecondaryColor");
        replaceCodeIdentifier(result.source,
                              "gl_FrontSecondaryColor",
                              "appgl_FrontSecondaryColor");
    }
    if (legacy.usesBackSecondaryColor) {
        (void)eraseGlobalStorageDeclaration(result.source,
                                            "gl_BackSecondaryColor");
        replaceCodeIdentifier(result.source,
                              "gl_BackSecondaryColor",
                              "appgl_BackSecondaryColor");
    }
    if (legacy.usesFragmentColor) {
        (void)eraseGlobalStorageDeclaration(result.source, "gl_Color");
        replaceCodeIdentifier(result.source,
                              "gl_Color",
                              "appgl_LegacyColorValue()");
    }
    if (legacy.usesFragmentSecondaryColor) {
        (void)eraseGlobalStorageDeclaration(result.source,
                                            "gl_SecondaryColor");
        replaceCodeIdentifier(result.source,
                              "gl_SecondaryColor",
                              "appgl_LegacySecondaryColorValue()");
    }
    if (legacy.anyLight()) {
        rewriteLightSourceSubscripts(result.source);
        if (usesLightSourceElement) {
            rewriteLightSourceElements(result.source);
        }
    }
    if (legacy.usesLightModelAmbient) {
        replaceLiteral(result.source,
                       "gl_LightModel.ambient",
                       "appgl_LightModelAmbient");
    }

    // ---- 4b. CTS fixups — (moved to section 3b above for unconditional
    // execution; sampler rename and precision strip run even for modern
    // core-profile shaders that skip the compat rewrite path) -----------

    // The version line rewrite may have moved versionEol, but the
    // text rewrites above operate on bytes AFTER the version line
    // (identifier scans are body-scoped in practice, and even if they
    // weren't, the version line doesn't contain any rewrite target).
    // We still need to recompute the insertion point below because
    // `replaceIdentifier` has shifted the trailing bytes around.
    {
        std::size_t newVersionStart = std::string::npos;
        versionEol = findVersionLineEnd(result.source, &newVersionStart);
        versionStart = newVersionStart;
    }

    // Bridge the fixed-function uniform aggregates after every other
    // rewrite: each bridge is identifier-gated, so names another pass has
    // already handled (clip planes, depth range, matrix transposes) no-op
    // here and only the GS4-only surface is picked up.
    std::string ffAggregatePreamble;
    if (usesFfAggregates) {
        appendFixedFunctionAggregateBridges(result.source,
                                            ffAggregatePreamble);
    }

    // ---- 5. Build preamble -----------------------------------------------
    std::string preamble;
    preamble.reserve(2048);
    if (respellsCompatibilityProfileMacro) {
        preamble.append("#define appgl_GL_compatibility_profile 1\n");
    }
    preamble.append(gpuShader4ShadowPreamble);
    preamble.append(legacyLookupForwarders);
    for (std::size_t i = 0; i < kCompatStructTypeCount; ++i) {
        if (legacy.compatStructTypes & (1u << i)) {
            preamble.append(kCompatStructTypes[i].definition);
        }
    }

    auto addUniform = [&preamble](const char* glName,
                                  const char* applName,
                                  const char* glslType) {
        preamble.append("uniform ")
            .append(glslType)
            .append(" ")
            .append(applName)
            .append(";\n");
        preamble.append("#define ")
            .append(glName)
            .append(" ")
            .append(applName)
            .append("\n");
    };

    // 5a. Matrix-family uniforms (existing fw-7 behaviour).
    namespace SUN = SynthesizedUniformNames;
    if (result.usage.modelView) {
        addUniform("gl_ModelViewMatrix", SUN::kModelViewMatrix, "mat4");
    }
    if (result.usage.projection) {
        addUniform("gl_ProjectionMatrix", SUN::kProjectionMatrix, "mat4");
    }
    if (result.usage.modelViewProjection) {
        addUniform("gl_ModelViewProjectionMatrix",
                   SUN::kModelViewProjectionMatrix, "mat4");
    }
    if (result.usage.modelViewInverse) {
        addUniform("gl_ModelViewMatrixInverse",
                   SUN::kModelViewMatrixInverse, "mat4");
    }
    if (result.usage.projectionInverse) {
        addUniform("gl_ProjectionMatrixInverse",
                   SUN::kProjectionMatrixInverse, "mat4");
    }
    if (result.usage.modelViewProjectionInverse) {
        addUniform("gl_ModelViewProjectionMatrixInverse",
                   SUN::kModelViewProjectionMatrixInverse, "mat4");
    }
    if (result.usage.normal) {
        // Normal matrix is mat3 in GLSL — see the comment block in
        // MatrixStateMirror::Matrix4::normalFromModelView() for why we
        // still store it as a Matrix4 internally.
        addUniform("gl_NormalMatrix", SUN::kNormalMatrix, "mat3");
    }
    // 5a-bis. Scalar fixed-function depth-range / rescale-normal state.
    // The gl_DepthRange fields were already flattened to their
    // `appgl_DepthRange*` spellings by section 4's literal rewrite, so
    // only the declaration is needed — no `#define` (there is no surviving
    // `gl_DepthRange` identifier to redirect, and defining one would be a
    // struct-shaped macro this rewriter does not model).
    if (legacy.usesDepthRangeNear) {
        preamble.append("uniform float ")
            .append(SUN::kDepthRangeNear)
            .append(";\n");
    }
    if (legacy.usesDepthRangeFar) {
        preamble.append("uniform float ")
            .append(SUN::kDepthRangeFar)
            .append(";\n");
    }
    if (legacy.usesDepthRangeDiff) {
        preamble.append("uniform float ")
            .append(SUN::kDepthRangeDiff)
            .append(";\n");
    }
    if (legacy.usesNormalScale) {
        addUniform("gl_NormalScale", SUN::kNormalScale, "float");
    }
    if (result.usage.texture) {
        // gl_TextureMatrix is an array indexed by texture unit. Declare
        // a fixed-size mat4 array; the `#define` lets `gl_TextureMatrix[i]`
        // expand to `appgl_TextureMatrix[i]` so subscript expressions
        // translate cleanly.
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "uniform mat4 %s[%u];\n#define gl_TextureMatrix %s\n",
                      SUN::kTextureMatrix,
                      kSynthesizedTextureMatrixCount,
                      SUN::kTextureMatrix);
        preamble.append(buf);
    }
    if (legacy.synthesizesLegacyClipPlanes) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "uniform vec4 %s[%u];\n",
                      SUN::kLegacyClipPlanes,
                      kSynthesizedLegacyClipPlaneCount);
        preamble.append(buf);
        std::snprintf(buf, sizeof(buf),
                      "uniform vec4 %s[%u];\n",
                      SUN::kLegacyClipPlanesEnabled,
                      kSynthesizedLegacyClipPlaneCount);
        preamble.append(buf);
    }

    // 5b. fw¹⁹ — legacy attribute declarations (vertex stage only).
    // Location indices follow the NVIDIA-era conventional attribute
    // aliasing: 0 = Vertex/position, 2 = Normal, 3 = primary Color,
    // 4 = SecondaryColor, 5 = FogCoord, 8+N =
    // MultiTexCoord[N]. Spring's compat shaders were written against
    // this convention, and Spring's own `glVertexAttribPointer` calls
    // bind data into matching numeric indices (the fw¹⁸-verification
    // memo §7.3 flagged the scheme as an open question; fw¹⁹ commits
    // to the NVIDIA convention explicitly and BAR-W's next verification
    // pass will surface any mismatch as wrong-position geometry).
    auto addLayoutAttrib = [&preamble](unsigned int location,
                                       const char* glslType,
                                       const char* applName) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "layout(location = %u) in %s %s;\n",
                      location, glslType, applName);
        preamble.append(buf);
    };
    if (isVertex) {
        if (legacy.attrVertex) {
            addLayoutAttrib(0, "vec4", "appgl_Vertex");
        }
        if (legacy.attrNormal) {
            addLayoutAttrib(2, "vec3", "appgl_Normal");
        }
        if (legacy.attrColor) {
            addLayoutAttrib(3, "vec4", "appgl_Color");
        }
        if (legacy.attrSecondaryColor) {
            addLayoutAttrib(4, "vec4", "appgl_SecondaryColor");
        }
        if (legacy.attrFogCoord) {
            addLayoutAttrib(5, "float", "appgl_FogCoord");
        }
        for (unsigned int i = 0; i < 8; ++i) {
            if (legacy.attrMultiTexCoord[i]) {
                char applName[32];
                std::snprintf(applName, sizeof(applName),
                              "appgl_MultiTexCoord%u", i);
                addLayoutAttrib(8 + i, "vec4", applName);
            }
        }
    }

    // 5b.1. GLSL compatibility builtin. Keep the original call spelling and
    // provide a function-like macro only for legacy vertex sources. This
    // preserves ordinary identifiers named `ftransform` in core shaders.
    if (legacy.usesFtransform) {
        preamble.append(
            "#define ftransform() "
            "(appgl_ModelViewProjectionMatrix * appgl_Vertex)\n");
    }

    // 5c. fw¹⁹ / fw²⁰ — fragment output declarations.
    //
    // Three shapes, selected by the (fragColor, fragDataMax) pair:
    //   - fragColor only: single `appgl_FragColor` decl.
    //   - fragData only:  single `appgl_FragData[N+1]` array decl.
    //   - both (fw²⁰):    consolidate to a single `appgl_FragData[M]`
    //                     array decl, where M = max(fragDataMax + 1, 1)
    //                     so index 0 is always valid for the
    //                     rewritten `gl_FragColor` → `appgl_FragData[0]`.
    if (isFragment) {
        const bool dualFrag =
            legacy.fragColor && legacy.fragDataMax >= 0;
        if (dualFrag) {
            // Consolidated array. `gl_FragColor` was rewritten to
            // `appgl_FragData[0]` in the source-text pass above, so
            // the array must include index 0 whether or not the
            // original `gl_FragData[<lit>]` subscripts covered it.
            int count = legacy.fragDataMax + 1;
            if (count < 1) count = 1;
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "layout(location = 0) out vec4 appgl_FragData[%d];\n",
                          count);
            preamble.append(buf);
        } else if (legacy.fragColor) {
            preamble.append(
                "layout(location = 0) out vec4 appgl_FragColor;\n");
        } else if (legacy.fragDataMax >= 0) {
            // Emit an array at location 0. Consecutive indices cover
            // the range [0, fragDataMax] inclusive — the spec says
            // arrayed frag outputs consume sequential locations.
            const int count = legacy.fragDataMax + 1;
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "layout(location = 0) out vec4 appgl_FragData[%d];\n",
                          count);
            preamble.append(buf);
        }
    }

    // 5d. gl_TexCoord[] stage bridge: an 8-slot `appgl_TexCoord` array
    // (VS/GS `out`, FS `in`) that `#define gl_TexCoord appgl_TexCoord`
    // points the uses at. Always 8 slots: the stages of a program are not
    // known at rewrite time, and the interface matcher matches on declared
    // size, not on the slots touched. A standard geometry stage that reads
    // gl_in[i].gl_TexCoord[k] declares the two-dimensional input transport
    // the vertex stage fans out to (once the profile is core its gl_in has
    // no such member); the ARB_geometry_shader4 view keeps its own
    // gl_TexCoordIn bridge.
    if (legacy.usesTexCoordInput && isStandardGeometryStage) {
        preamble.append("in vec4 ")
            .append(legacyColorTransportName("appgl_TexCoord", "Geometry"))
            .append("[][8];\n");
    }
    if (legacy.texCoordMax >= 0) {
        const unsigned int count = 8;
        char buf[160];
        if (isVertex) {
            std::snprintf(buf, sizeof(buf),
                          "out vec4 appgl_TexCoord[%u];\n"
                          "#define gl_TexCoord appgl_TexCoord\n",
                          count);
            preamble.append(buf);
        } else if (isFragment) {
            std::snprintf(buf, sizeof(buf),
                          "in vec4 appgl_TexCoord[%u];\n"
                          "#define gl_TexCoord appgl_TexCoord\n",
                          count);
            preamble.append(buf);
        } else if (isGeometry) {
            std::snprintf(buf, sizeof(buf),
                          "out vec4 appgl_TexCoord[%u];\n"
                          "#define gl_TexCoord appgl_TexCoord\n",
                          count);
            preamble.append(buf);
        }
    }

    // 5d.1. gl_FogFragCoord is a legacy stage varying.
    if (legacy.usesFogFragCoord) {
        if (isVertex) {
            preamble.append("out float appgl_FogFragCoord;\n");
        } else if (isGeometry) {
            if (legacy.usesFogFragCoordInput) {
                preamble.append("in float appgl_FogFragCoordIn[];\n");
            }
            preamble.append("out float appgl_FogFragCoord;\n");
        } else if (isFragment) {
            preamble.append("in float appgl_FogFragCoord;\n");
        }
    }

    std::vector<std::pair<std::string, std::string>>
        legacyColorFanoutAssignments;
    auto appendColorOutput = [&](const std::string& qualifier,
                                 std::string_view name) {
        if (!qualifier.empty()) {
            preamble.append(qualifier).append(" ");
        }
        preamble.append("out vec4 ").append(name).append(";\n");
    };
    auto appendColorArray = [&](const char* storage,
                                const std::string& qualifier,
                                const std::string& name) {
        if (!qualifier.empty()) {
            preamble.append(qualifier).append(" ");
        }
        preamble.append(storage)
            .append(" vec4 ")
            .append(name)
            .append("[];\n");
    };
    auto appendLegacyColorTransport =
        [&](bool usesOutput,
            bool usesInput,
            const std::string& qualifier,
            const char* baseName) {
            if (usesInput && colorInputDestination != nullptr) {
                appendColorArray(
                    "in", qualifier,
                    legacyColorTransportName(baseName,
                                             colorInputDestination));
            }
            if (!usesOutput) {
                return;
            }
            if (isTessControl) {
                appendColorArray(
                    "out", qualifier,
                    legacyColorTransportName(baseName,
                                             "TessEvaluation"));
                return;
            }
            if (!(isVertex || isArbGeometryStage ||
                  isStandardGeometryStage || isTessEvaluation)) {
                return;
            }

            appendColorOutput(qualifier, baseName);
            auto addFanout = [&](const char* destination) {
                const std::string transport =
                    legacyColorTransportName(baseName, destination);
                appendColorOutput(qualifier, transport);
                legacyColorFanoutAssignments.emplace_back(
                    transport, baseName);
            };
            if (isVertex) {
                // The next active stage is only known at link time. Emit
                // every legal VS boundary; unused outputs are harmless.
                addFanout("Geometry");
                addFanout("TessControl");
                // Tessellation control is optional in a tessellation
                // program, so a VS can feed TES directly.
                addFanout("TessEvaluation");
            } else if (isTessEvaluation) {
                addFanout("Geometry");
            }
        };
    appendLegacyColorTransport(
        legacy.usesFrontColor, legacy.usesFrontColorInput,
        legacy.frontColorInterpolationQualifier, "appgl_FrontColor");
    appendLegacyColorTransport(
        legacy.usesBackColor, legacy.usesBackColorInput,
        legacy.backColorInterpolationQualifier, "appgl_BackColor");
    appendLegacyColorTransport(
        legacy.usesFrontSecondaryColor,
        legacy.usesFrontSecondaryColorInput,
        legacy.frontSecondaryColorInterpolationQualifier,
        "appgl_FrontSecondaryColor");
    appendLegacyColorTransport(
        legacy.usesBackSecondaryColor,
        legacy.usesBackSecondaryColorInput,
        legacy.backSecondaryColorInterpolationQualifier,
        "appgl_BackSecondaryColor");
    // gl_ClipVertex as a fifth transport (the ARB GS4 view keeps its own
    // appgl_ClipVertexIn bridge; the fragment stage keeps 5g's `in`).
    appendLegacyColorTransport(
        legacy.usesClipVertex && !isArbGeometryStage,
        legacy.usesClipVertexInput,
        std::string(),
        "appgl_ClipVertex");
    // The vertex stage fans its gl_TexCoord bridge out to a geometry stage
    // the same way: one whole-array assignment in the wrapper main.
    if (legacy.texCoordMax >= 0 && isVertex) {
        const std::string transport =
            legacyColorTransportName("appgl_TexCoord", "Geometry");
        preamble.append("out vec4 ").append(transport).append("[8];\n");
        legacyColorFanoutAssignments.emplace_back(transport, "appgl_TexCoord");
    }
    if (legacy.synthesizesLegacyClipPlanes && isStandardGeometryStage) {
        // A GS emits vertices one EmitVertex() at a time: compute the clip
        // distances from the vertex's gl_ClipVertex right before each emit.
        preamble.append("void appgl_EmitVertexClipped() {\n");
        for (unsigned int i = 0; i < kSynthesizedLegacyClipPlaneCount; ++i) {
            preamble.append("    gl_ClipDistance[")
                .append(std::to_string(i))
                .append("] = dot(appgl_ClipVertex, ")
                .append(SUN::kLegacyClipPlanesEnabled)
                .append("[")
                .append(std::to_string(i))
                .append("]);\n");
        }
        preamble.append("    EmitVertex();\n}\n");
        replaceCodeIdentifier(result.source, "EmitVertex",
                              "appgl_EmitVertexClipped");
    }
    // GL_CLAMP_VERTEX_COLOR: the colour outputs of the last vertex-processing
    // stage are clamped to [0,1] before interpolation. The stage that clamps
    // is only known at draw time, so every producer declares the clamp and
    // applies it when the uniform names its own stage id.
    const bool emitsLegacyColorClamp =
        (isVertex || isTessEvaluation || isStandardGeometryStage ||
         isArbGeometryStage) &&
        (legacy.usesFrontColor || legacy.usesBackColor ||
         legacy.usesFrontSecondaryColor || legacy.usesBackSecondaryColor);
    // The preamble carries the uniform and prototypes only: a body that reads
    // the colour outputs ahead of the shader's own text would stop the shader
    // from requalifying them (`invariant gl_FrontColor;`). The bodies follow
    // the source.
    std::string legacyColorClampDefinitions;
    if (emitsLegacyColorClamp) {
        const char* stageId = isVertex ? "1" : isTessEvaluation ? "2" : "3";
        preamble.append("uniform int ")
            .append(SUN::kClampVertexColor)
            .append(";\n");
        preamble.append("void appgl_ClampLegacyColors();\n");
        legacyColorClampDefinitions.append(
            "\nvoid appgl_ClampLegacyColors() {\n    if (")
            .append(SUN::kClampVertexColor)
            .append(" != ")
            .append(stageId)
            .append(") return;\n");
        for (const auto& [used, name] : {
                 std::pair<bool, const char*>{legacy.usesFrontColor, "appgl_FrontColor"},
                 std::pair<bool, const char*>{legacy.usesBackColor, "appgl_BackColor"},
                 std::pair<bool, const char*>{legacy.usesFrontSecondaryColor, "appgl_FrontSecondaryColor"},
                 std::pair<bool, const char*>{legacy.usesBackSecondaryColor, "appgl_BackSecondaryColor"}}) {
            if (!used) continue;
            legacyColorClampDefinitions.append("    ").append(name)
                .append(" = clamp(").append(name).append(", 0.0, 1.0);\n");
        }
        legacyColorClampDefinitions.append("}\n");
        if (isStandardGeometryStage || isArbGeometryStage) {
            // A geometry stage emits one vertex at a time: clamp right before
            // each emit, chained after the clip-plane wrapper when present.
            const char* emitName = legacy.synthesizesLegacyClipPlanes &&
                    isStandardGeometryStage
                ? "appgl_EmitVertexClipped" : "EmitVertex";
            preamble.append("void appgl_EmitVertexClamped();\n");
            replaceCodeIdentifier(result.source, emitName,
                                  "appgl_EmitVertexClamped");
            legacyColorClampDefinitions.append(
                "void appgl_EmitVertexClamped() {\n"
                "    appgl_ClampLegacyColors();\n    ")
                .append(emitName)
                .append("();\n}\n");
        }
    }
    if (isFragment &&
        (legacy.usesFragmentColor || legacy.usesFragmentSecondaryColor)) {
        auto appendColorInput = [&](const std::string& qualifier,
                                    const char* name) {
            if (!qualifier.empty()) {
                preamble.append(qualifier).append(" ");
            }
            preamble.append("in vec4 ").append(name).append(";\n");
        };
        if (legacy.usesFragmentColor) {
            appendColorInput(legacy.fragmentColorInterpolationQualifier,
                             "appgl_FrontColor");
            appendColorInput(legacy.fragmentColorInterpolationQualifier,
                             "appgl_BackColor");
        }
        if (legacy.usesFragmentSecondaryColor) {
            appendColorInput(
                legacy.fragmentSecondaryColorInterpolationQualifier,
                "appgl_FrontSecondaryColor");
            appendColorInput(
                legacy.fragmentSecondaryColorInterpolationQualifier,
                "appgl_BackSecondaryColor");
        }
        preamble.append("uniform int ")
            .append(SUN::kVertexProgramTwoSide)
            .append(";\n");
        if (legacy.usesFragmentColor) {
            preamble.append(
                "vec4 appgl_LegacyColorValue() { return "
                "(appgl_VertexProgramTwoSide != 0 && !gl_FrontFacing) ? "
                "appgl_BackColor : appgl_FrontColor; }\n");
        }
        if (legacy.usesFragmentSecondaryColor) {
            preamble.append(
                "vec4 appgl_LegacySecondaryColorValue() { return "
                "(appgl_VertexProgramTwoSide != 0 && !gl_FrontFacing) ? "
                "appgl_BackSecondaryColor : appgl_FrontSecondaryColor; }\n");
        }
    }

    // 5e. fw¹⁹/R05-2 — fog uniforms. Declaration initializers preserve
    // the GL 1.x defaults until draw-time fixed-function state is pushed
    // through the synthesized-uniform path.
    if (legacy.usesFogColor) {
        preamble.append("uniform vec4 ")
            .append(SUN::kFogColor)
            .append(" = vec4(0.0, 0.0, 0.0, 0.0);\n");
    }
    if (legacy.usesFogDensity) {
        preamble.append("uniform float ")
            .append(SUN::kFogDensity)
            .append(" = 1.0;\n");
    }
    if (legacy.usesFogStart) {
        preamble.append("uniform float ")
            .append(SUN::kFogStart)
            .append(" = 0.0;\n");
    }
    if (legacy.usesFogEnd) {
        preamble.append("uniform float ")
            .append(SUN::kFogEnd)
            .append(" = 1.0;\n");
    }
    if (legacy.usesFogScale) {
        preamble.append("uniform float ")
            .append(SUN::kFogScale)
            .append(" = 1.0;\n");
    }

    if (legacy.usesTextureEnvColor) {
        char buf[176];
        std::snprintf(buf, sizeof(buf),
                      "uniform vec4 %s[%u];\n#define gl_TextureEnvColor %s\n",
                      SUN::kTextureEnvColor,
                      kSynthesizedTextureEnvColorCount,
                      SUN::kTextureEnvColor);
        preamble.append(buf);
    }
    if (legacy.usesLightModelAmbient) {
        preamble.append("uniform vec4 appgl_LightModelAmbient;\n");
    }

    // 5f. fw¹⁹ — light-source array declarations. Only fields that were
    // referenced in the source get declared; unused fields stay out of
    // the uniform table to keep the UBO compact.
    if (legacy.anyLight()) {
        emitLightSourceDecls(preamble, legacy);
        if (usesLightSourceElement) {
            preamble.append(kLightSourceElementFunctions);
        }
    }

    // 5g. fw¹⁹ — gl_ClipVertex bridge. The VS assigns it (e.g.
    // `gl_ClipVertex = gl_ModelViewMatrix * gl_Vertex;`) and may re-read
    // it locally or export it as a varying. Core-profile GLSL dropped
    // `gl_ClipVertex` entirely, so we substitute a plain `out` varying
    // on the VS side and a matched `in` on the FS side. The
    // cross-stage interface matcher is happy with the balanced decl
    // pair; Metal's pipeline-state validator doesn't mind an unused
    // varying.
    if (legacy.usesClipVertex) {
        // The vertex / standard GS / TES declarations come from the
        // transport helper above (base + fan-outs); the ARB GS4 view and
        // the fragment side keep the plain bridge.
        if (isArbGeometryStage) {
            preamble.append("out vec4 appgl_ClipVertex;\n");
        } else if (isFragment) {
            preamble.append("in vec4 appgl_ClipVertex;\n");
        }
    }

    // 5h. fw²¹ — `shadow2DProj` helper-function synthesis.
    //
    // Spring's `ModelFragProg.glsl` (ShadowedStandard / ShadowedDeferred
    // variants) calls `shadow2DProj(shadowTex, shadowVertexPos).r` on
    // a `sampler2DShadow`. Legacy `shadow2DProj` returns a `vec4`, so
    // the `.r` swizzle is legal under `#version 120`.
    // Core-3.30 `textureProj` on `sampler2DShadow` returns a scalar
    // `float` instead, so after fw¹⁹'s flat `shadow2DProj → textureProj`
    // rename, glslang hit `ERROR: 0:34: 'scalar swizzle' : not supported
    // for this version or the enabled extensions` on the two Shadowed*
    // variants (fw²⁰-verification §4).
    //
    // The fix is a thin preamble wrapper with the legacy return type.
    // Call sites rewritten by section 4 now resolve to a genuine vec4,
    // so chained `.r`/`.x`/`.a` accesses continue to type-check.
    //
    // The legacy lookup returns the texture unit's value for a depth
    // texture: the comparison result r assigned to luminance,
    // intensity, alpha or red by GL_DEPTH_TEXTURE_MODE (GL 2.1 section
    // 3.8.14; GLSL 1.10 section 8.7 defines the shadow lookups by it).
    // The wrapper returns vec4(vec3(r), 1.0), the LUMINANCE shape of the
    // initial mode, written as one expression around the compare: the
    // translator's compare pass replaces exactly that shape with the
    // mode of the bound texture at each draw, as it does for the
    // shadow1D / shadow2D wrappers. A temporary between the compare and
    // the vec4 would hide the shape and leave one mode for every texture.
    //
    // The sibling legacy shadow overloads (`shadow2D` / `shadow2DLod` /
    // `shadow2DProjLod` / `shadowCube`) have the identical return-type
    // contract gap and would each be a ~5-line addition to this block if
    // they surface in a future round.
    //
    // fw²² — two of the gaps this block predicted have now surfaced in
    // the Piglit sweep and are closed here:
    //
    //   · the 3-argument `(sampler, coord, bias)` form of shadow2DProj.
    //     Section 4 renames EVERY `shadow2DProj` call site, but only the
    //     2-arg wrapper existed, so `tex-miplevel-selection
    //     gl2:textureProj(bias) 2DShadow` failed with
    //     "'appgl_shadow2DProj' : no matching overloaded function found".
    //     Bias takes a level of detail computed from derivatives: a
    //     fragment stage, or a compute stage that enables
    //     GL_NV_compute_shader_derivatives (`implicitLodStage`); emitting it
    //     in a vertex shader is itself an error.
    //
    //   · `shadow1DProj`, which had no rewrite at all.
    if (legacy.rewroteShadow2DProj) {
        preamble.append(
            "vec4 appgl_shadow2DProj(sampler2DShadow s, vec4 p) {\n"
            "    return vec4(vec3(textureProj(s, p)), 1.0);\n"
            "}\n");
        if (implicitLodStage) {
            preamble.append(
                "vec4 appgl_shadow2DProj(sampler2DShadow s, vec4 p, "
                "float b) {\n"
                "    return vec4(vec3(textureProj(s, p, b)), 1.0);\n"
                "}\n");
        }
    }
    // Presence-guarded: when `GL_EXT_gpu_shader4` is declared, the
    // section-3b wrapper loop has already claimed the call sites for
    // `appgl_gpu_shader4_shadow1DProj`, so nothing here would be called.
    // Emitting the helper anyway would put an implicit-LOD `textureProj`
    // into whatever stage this is, which is not legal everywhere.
    if (legacy.rewroteShadow1DProj &&
        containsIdentifier(result.source, "appgl_shadow1DProj")) {
        preamble.append(
            "vec4 appgl_shadow1DProj(sampler1DShadow s, vec4 p) {\n"
            "    return vec4(vec3(textureProj(s, p)), 1.0);\n"
            "}\n");
        if (implicitLodStage) {
            preamble.append(
                "vec4 appgl_shadow1DProj(sampler1DShadow s, vec4 p, "
                "float b) {\n"
                "    return vec4(vec3(textureProj(s, p, b)), 1.0);\n"
                "}\n");
        }
    }

    // ---- 6. Inject preamble ----------------------------------------------
    preamble.append(ffAggregatePreamble);

    // The preamble must come AFTER `#version` (GLSL forbids any non-
    // whitespace before `#version`) and after the contiguous initial
    // `#extension` block (GLSL requires extension directives to precede
    // declarations). After the preamble we emit `#line N` so glslang's
    // error reporting maps the next user line to its original line number
    // despite the inserted preamble lines.
    if (versionEol != std::string::npos) {
        std::size_t insertAt = versionEol;
        if (insertAt < result.source.size() &&
            result.source[insertAt] == '\n') {
            insertAt += 1;
        }
        while (insertAt < result.source.size()) {
            const std::size_t lineEnd =
                result.source.find('\n', insertAt);
            const std::size_t boundedLineEnd =
                lineEnd == std::string::npos
                    ? result.source.size()
                    : lineEnd;
            const std::string_view line = trimAscii(
                std::string_view(result.source).substr(
                    insertAt, boundedLineEnd - insertAt));
            std::string_view extension;
            std::string_view behavior;
            const bool isExtension =
                parseExtensionDirective(line, extension, behavior);
            // GL_ARB_compatibility directives are replaced with a
            // same-width line comment before this pass. Continue past
            // that comment, and past any later extension directives, so
            // synthesized declarations never split the directive block.
            if (!line.empty() && line.substr(0, 2) != "//" &&
                !isExtension) {
                break;
            }
            if (lineEnd == std::string::npos) {
                insertAt = result.source.size();
                break;
            }
            insertAt = lineEnd + 1;
        }
        unsigned int originalLine = 1;
        for (std::size_t i = 0; i < insertAt; ++i) {
            if (result.source[i] == '\n') {
                ++originalLine;
            }
        }
        // The version line section 2 inserted is not the source's own.
        if (versionLineInserted && originalLine > 1) {
            --originalLine;
        }
        std::string injected;
        char lineDirective[32];
        std::snprintf(lineDirective, sizeof(lineDirective),
                      "#line %u\n", originalLine);
        injected.reserve(preamble.size() + std::strlen(lineDirective));
        injected.append(preamble);
        injected.append(lineDirective);
        result.source.insert(insertAt, injected);
    } else {
        // No `#version` line in the original. The fallback version
        // (currently 330) gets applied by ShaderTranslator::compileGLSL.
        // We can prepend the preamble at the very start; `#line 1`
        // afterwards keeps error messages pointing at the original
        // user-visible first line.
        std::string injected;
        injected.reserve(preamble.size() + 16);
        injected.append(preamble);
        injected.append("#line 1\n");
        result.source.insert(0, injected);
    }

    result.source.append(legacyColorClampDefinitions);
    if (!legacyColorFanoutAssignments.empty() &&
        replaceCodeFunctionIdentifier(
            result.source, "main", "appgl_LegacyColorMain")) {
        result.source.append("\nvoid main() {\n");
        result.source.append("    appgl_LegacyColorMain();\n");
        if (emitsLegacyColorClamp && (isVertex || isTessEvaluation)) {
            result.source.append("    appgl_ClampLegacyColors();\n");
        }
        for (const auto& assignment : legacyColorFanoutAssignments) {
            result.source.append("    ")
                .append(assignment.first)
                .append(" = ")
                .append(assignment.second)
                .append(";\n");
        }
        result.source.append("}\n");
    }

    if (legacy.synthesizesLegacyClipPlanes && !isStandardGeometryStage &&
        replaceCodeFunctionIdentifier(
            result.source, "main", "appgl_LegacyClipMain")) {
        // The clip vertex is appgl_ClipVertex (the bridged gl_ClipVertex, eye
        // coordinates) when the shader writes it, else gl_Position; the planes
        // are the enabled subset so a disabled plane never clips.
        const char* clipVertex =
            legacy.writesClipVertex ? "appgl_ClipVertex" : "gl_Position";
        result.source.append("\nvoid main() {\n");
        result.source.append("    appgl_LegacyClipMain();\n");
        for (unsigned int i = 0;
             i < kSynthesizedLegacyClipPlaneCount;
             ++i) {
            result.source.append("    gl_ClipDistance[")
                .append(std::to_string(i))
                .append("] = dot(")
                .append(clipVertex)
                .append(", ")
                .append(SUN::kLegacyClipPlanesEnabled)
                .append("[")
                .append(std::to_string(i))
                .append("]);\n");
        }
        result.source.append("}\n");
    }

    return result;
}

// ============================================================================
// Struct-member qualifier validation
// ============================================================================
// GLSL 4.60 §4.1.8: Only precision qualifiers (highp / mediump / lowp)
// are permitted on struct members. Glslang configured with Vulkan rules
// (as we do for SPIR-V generation) silently accepts forbidden qualifiers
// such as `layout(shared)`, `shared`, `coherent`, etc. CTS
// `shaders.negative.non_precision_qualifiers_in_struct_members` verifies
// the rule by deliberately submitting offending shaders and expecting
// `glGetShaderiv(GL_COMPILE_STATUS)` to return `GL_FALSE`. We run this
// pre-scan before handing the source to glslang so the compile fails
// with a spec-correct diagnostic.
//
// Approach:
//   1. Strip comments (line and block).
//   2. Walk character-by-character looking for the keyword `struct`
//      preceded and followed by non-identifier characters.
//   3. After `struct` consume an optional identifier then expect `{`.
//      (The unnamed `struct { ... }` form is also valid GLSL.)
//   4. Within the brace-balanced body, split by `;` to get member
//      declarations.
//   5. Tokenize each member declaration. Any leading token that is a
//      forbidden qualifier — or a `layout(...)` prefix — is a compile
//      error. The first such qualifier is reported.
bool validateStructMemberQualifiers(std::string_view source,
                                    std::string& errorMessage) {
    // ---- Step 1: strip comments --------------------------------------
    std::string code;
    code.reserve(source.size());
    for (std::size_t i = 0; i < source.size(); ) {
        if (i + 1 < source.size() && source[i] == '/' && source[i + 1] == '/') {
            // Line comment — consume until newline (keep the newline so
            // line-count is preserved for error reporting).
            while (i < source.size() && source[i] != '\n') {
                code.push_back(' ');  // replace with spaces to preserve column
                ++i;
            }
        } else if (i + 1 < source.size() && source[i] == '/' && source[i + 1] == '*') {
            // Block comment — consume until */. Preserve newlines so
            // line numbers in diagnostics stay stable.
            i += 2;
            while (i + 1 < source.size() && !(source[i] == '*' && source[i + 1] == '/')) {
                code.push_back(source[i] == '\n' ? '\n' : ' ');
                ++i;
            }
            if (i + 1 < source.size()) i += 2;  // skip */
        } else {
            code.push_back(source[i]);
            ++i;
        }
    }

    // ---- Step 2-5: scan for struct { ... } and validate members ------
    auto isIdent = [](unsigned char c) {
        return std::isalnum(c) || c == '_';
    };
    auto skipWs = [&](std::size_t& p) {
        while (p < code.size() && std::isspace(static_cast<unsigned char>(code[p]))) {
            ++p;
        }
    };
    auto readIdent = [&](std::size_t& p) -> std::string {
        skipWs(p);
        std::size_t start = p;
        while (p < code.size() && isIdent(static_cast<unsigned char>(code[p]))) {
            ++p;
        }
        return code.substr(start, p - start);
    };
    auto countLines = [&](std::size_t end) -> int {
        int n = 1;
        for (std::size_t i = 0; i < end && i < code.size(); ++i) {
            if (code[i] == '\n') ++n;
        }
        return n;
    };

    // Forbidden qualifier keywords. Precision qualifiers (highp, mediump,
    // lowp) are NOT in this set because they are the only qualifiers
    // permitted on struct members.
    static const std::unordered_set<std::string> kForbidden = {
        // Storage qualifiers
        "const", "in", "out", "attribute", "uniform", "varying",
        "buffer", "shared",
        // Interpolation qualifiers
        "smooth", "flat", "noperspective", "centroid", "sample",
        "patch",
        // Invariant / precise
        "invariant", "precise",
        // Memory qualifiers
        "coherent", "volatile", "restrict", "readonly", "writeonly",
    };

    const std::string kw = "struct";

    std::size_t pos = 0;
    while (pos < code.size()) {
        std::size_t sp = code.find(kw, pos);
        if (sp == std::string::npos) break;

        // Word-boundary check
        bool leftOk = (sp == 0) ||
                      !isIdent(static_cast<unsigned char>(code[sp - 1]));
        std::size_t endKw = sp + kw.size();
        bool rightOk = (endKw >= code.size()) ||
                       !isIdent(static_cast<unsigned char>(code[endKw]));
        if (!leftOk || !rightOk) {
            pos = sp + 1;
            continue;
        }

        std::size_t p = endKw;
        skipWs(p);
        // Optional identifier (struct name). The identifier might be
        // absent for an anonymous struct `struct { ... } x;`.
        (void)readIdent(p);
        skipWs(p);

        if (p >= code.size() || code[p] != '{') {
            // Not a struct definition body — could be a forward
            // declaration `struct Foo;` or a type reference in a
            // declaration `struct Foo f;`. Skip.
            pos = sp + 1;
            continue;
        }

        // Find matching close brace
        ++p;  // past '{'
        std::size_t bodyStart = p;
        int depth = 1;
        while (p < code.size() && depth > 0) {
            if (code[p] == '{') ++depth;
            else if (code[p] == '}') --depth;
            ++p;
        }
        if (depth != 0) break;  // unbalanced — let glslang report it
        std::size_t bodyEnd = p - 1;  // position of the matching '}'
        std::string body = code.substr(bodyStart, bodyEnd - bodyStart);

        // Split body by ';' (at depth 0 — members can use [] but not
        // nested braces in the declarator expressions we care about).
        std::size_t memStart = 0;
        while (memStart < body.size()) {
            std::size_t semi = body.find(';', memStart);
            if (semi == std::string::npos) break;
            std::string member = body.substr(memStart, semi - memStart);
            memStart = semi + 1;

            // Tokenize leading tokens: we only care about tokens BEFORE
            // the type. A "type" is the first identifier that is not a
            // known qualifier and not `layout`. The scan stops at the
            // first recognized-qualifier hit.
            std::size_t q = 0;
            auto skipWsM = [&](std::size_t& qq) {
                while (qq < member.size() &&
                       std::isspace(static_cast<unsigned char>(member[qq]))) {
                    ++qq;
                }
            };
            skipWsM(q);
            while (q < member.size()) {
                // Handle `layout(...)` token explicitly.
                if (q + 6 <= member.size() &&
                    member.compare(q, 6, "layout") == 0 &&
                    (q + 6 == member.size() ||
                     !isIdent(static_cast<unsigned char>(member[q + 6])))) {
                    // Find end of layout() parenthesis
                    std::size_t lp = q + 6;
                    skipWsM(lp);
                    // Assemble the reported qualifier — e.g.
                    // `layout(shared)`.
                    std::string reported = "layout";
                    if (lp < member.size() && member[lp] == '(') {
                        int pd = 1;
                        ++lp;
                        std::string inner;
                        while (lp < member.size() && pd > 0) {
                            if (member[lp] == '(') ++pd;
                            else if (member[lp] == ')') {
                                --pd;
                                if (pd == 0) break;
                            }
                            inner.push_back(member[lp]);
                            ++lp;
                        }
                        reported = "layout(" + inner + ")";
                    }
                    int line = countLines(bodyStart + memStart -
                                          (semi - (q)));  // rough
                    (void)line;
                    errorMessage =
                        "ERROR: 0:0: '" + reported +
                        "' : struct members cannot have layout qualifiers";
                    return false;
                }

                // Read next identifier token
                std::size_t idStart = q;
                while (q < member.size() &&
                       isIdent(static_cast<unsigned char>(member[q]))) {
                    ++q;
                }
                if (q == idStart) {
                    // Non-identifier character — bail, the rest is the
                    // type / declarator.
                    break;
                }
                std::string tok = member.substr(idStart, q - idStart);
                if (kForbidden.count(tok) != 0) {
                    errorMessage =
                        "ERROR: 0:0: '" + tok +
                        "' : struct members cannot have non-precision qualifiers";
                    return false;
                }
                // Not a forbidden qualifier. If it's also not `highp` /
                // `mediump` / `lowp`, treat it as the start of the type
                // and stop scanning this member.
                if (tok != "highp" && tok != "mediump" && tok != "lowp") {
                    break;
                }
                skipWsM(q);
            }
        }

        pos = p;  // continue after the struct body
    }

    errorMessage.clear();
    return true;
}


std::string maskGlslComments(const std::string& source) {
    std::string masked = source;
    const std::size_t n = masked.size();
    std::size_t i = 0;
    while (i + 1 < n) {
        if (masked[i] == '/' && masked[i + 1] == '/') {
            while (i < n && masked[i] != '\n') {
                masked[i] = ' ';
                ++i;
            }
        } else if (masked[i] == '/' && masked[i + 1] == '*') {
            masked[i] = ' ';
            masked[i + 1] = ' ';
            i += 2;
            while (i < n && !(i + 1 < n && masked[i] == '*' && masked[i + 1] == '/')) {
                if (masked[i] != '\n' && masked[i] != '\r') {
                    masked[i] = ' ';
                }
                ++i;
            }
            if (i + 1 < n) {
                masked[i] = ' ';
                masked[i + 1] = ' ';
                i += 2;
            }
        } else {
            ++i;
        }
    }
    return masked;
}

}  // namespace appgl
