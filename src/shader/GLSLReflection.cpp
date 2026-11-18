#include "GLSLReflection.h"
#include "ShaderTranslator.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>

namespace appgl {

namespace {

struct TypeEntry {
    GLenum type;
    GLint components;
    const char* keyword;
};

const std::unordered_map<std::string, TypeEntry>& typeTable() {
    static const std::unordered_map<std::string, TypeEntry> table = {
        {"float", {GL_FLOAT, 1, "float"}},
        {"vec2", {GL_FLOAT_VEC2, 2, "vec2"}},
        {"vec3", {GL_FLOAT_VEC3, 3, "vec3"}},
        {"vec4", {GL_FLOAT_VEC4, 4, "vec4"}},
        {"int", {GL_INT, 1, "int"}},
        {"ivec2", {GL_INT_VEC2, 2, "ivec2"}},
        {"ivec3", {GL_INT_VEC3, 3, "ivec3"}},
        {"ivec4", {GL_INT_VEC4, 4, "ivec4"}},
        {"uint", {GL_UNSIGNED_INT, 1, "uint"}},
        {"uvec2", {GL_UNSIGNED_INT_VEC2, 2, "uvec2"}},
        {"uvec3", {GL_UNSIGNED_INT_VEC3, 3, "uvec3"}},
        {"uvec4", {GL_UNSIGNED_INT_VEC4, 4, "uvec4"}},
        {"bool", {GL_BOOL, 1, "bool"}},
        {"bvec2", {GL_BOOL_VEC2, 2, "bvec2"}},
        {"bvec3", {GL_BOOL_VEC3, 3, "bvec3"}},
        {"bvec4", {GL_BOOL_VEC4, 4, "bvec4"}},
        {"mat2", {GL_FLOAT_MAT2, 4, "mat2"}},
        {"mat3", {GL_FLOAT_MAT3, 9, "mat3"}},
        {"mat4", {GL_FLOAT_MAT4, 16, "mat4"}},
        // Non-square matrix types (GL 3.0+). Without entries here
        // the scanner dropped `mat2x3 d[2]` declarations and CTS
        // `program_interface_query.input-types` saw 7 active
        // inputs instead of the expected 8.
        {"mat2x2", {GL_FLOAT_MAT2, 4, "mat2x2"}},
        {"mat3x3", {GL_FLOAT_MAT3, 9, "mat3x3"}},
        {"mat4x4", {GL_FLOAT_MAT4, 16, "mat4x4"}},
        {"mat2x3", {GL_FLOAT_MAT2x3, 6, "mat2x3"}},
        {"mat2x4", {GL_FLOAT_MAT2x4, 8, "mat2x4"}},
        {"mat3x2", {GL_FLOAT_MAT3x2, 6, "mat3x2"}},
        {"mat3x4", {GL_FLOAT_MAT3x4, 12, "mat3x4"}},
        {"mat4x2", {GL_FLOAT_MAT4x2, 8, "mat4x2"}},
        {"mat4x3", {GL_FLOAT_MAT4x3, 12, "mat4x3"}},
        // Double-precision matrices (GL 4.0+).
        {"dmat2", {GL_DOUBLE_MAT2, 4, "dmat2"}},
        {"dmat3", {GL_DOUBLE_MAT3, 9, "dmat3"}},
        {"dmat4", {GL_DOUBLE_MAT4, 16, "dmat4"}},
        {"dmat2x3", {GL_DOUBLE_MAT2x3, 6, "dmat2x3"}},
        {"dmat2x4", {GL_DOUBLE_MAT2x4, 8, "dmat2x4"}},
        {"dmat3x2", {GL_DOUBLE_MAT3x2, 6, "dmat3x2"}},
        {"dmat3x4", {GL_DOUBLE_MAT3x4, 12, "dmat3x4"}},
        {"dmat4x2", {GL_DOUBLE_MAT4x2, 8, "dmat4x2"}},
        {"dmat4x3", {GL_DOUBLE_MAT4x3, 12, "dmat4x3"}},
        // Double-precision scalars/vectors (GL 4.0+).
        {"double", {GL_DOUBLE, 1, "double"}},
        {"dvec2", {GL_DOUBLE_VEC2, 2, "dvec2"}},
        {"dvec3", {GL_DOUBLE_VEC3, 3, "dvec3"}},
        {"dvec4", {GL_DOUBLE_VEC4, 4, "dvec4"}},
        {"int64_t", {GL_INT64_ARB, 1, "int64_t"}},
        {"i64vec2", {GL_INT64_VEC2_ARB, 2, "i64vec2"}},
        {"i64vec3", {GL_INT64_VEC3_ARB, 3, "i64vec3"}},
        {"i64vec4", {GL_INT64_VEC4_ARB, 4, "i64vec4"}},
        {"uint64_t", {GL_UNSIGNED_INT64_ARB, 1, "uint64_t"}},
        {"u64vec2", {GL_UNSIGNED_INT64_VEC2_ARB, 2, "u64vec2"}},
        {"u64vec3", {GL_UNSIGNED_INT64_VEC3_ARB, 3, "u64vec3"}},
        {"u64vec4", {GL_UNSIGNED_INT64_VEC4_ARB, 4, "u64vec4"}},
        // Float sampler types.
        {"sampler1D", {GL_SAMPLER_1D, 1, "sampler1D"}},
        {"sampler2D", {GL_SAMPLER_2D, 1, "sampler2D"}},
        {"sampler3D", {GL_SAMPLER_3D, 1, "sampler3D"}},
        {"samplerCube", {GL_SAMPLER_CUBE, 1, "samplerCube"}},
        {"sampler1DArray", {GL_SAMPLER_1D_ARRAY, 1, "sampler1DArray"}},
        {"sampler2DArray", {GL_SAMPLER_2D_ARRAY, 1, "sampler2DArray"}},
        {"sampler1DShadow", {GL_SAMPLER_1D_SHADOW, 1, "sampler1DShadow"}},
        {"sampler2DShadow", {GL_SAMPLER_2D_SHADOW, 1, "sampler2DShadow"}},
        {"sampler1DArrayShadow", {GL_SAMPLER_1D_ARRAY_SHADOW, 1, "sampler1DArrayShadow"}},
        {"sampler2DArrayShadow", {GL_SAMPLER_2D_ARRAY_SHADOW, 1, "sampler2DArrayShadow"}},
        {"samplerCubeShadow", {GL_SAMPLER_CUBE_SHADOW, 1, "samplerCubeShadow"}},
        {"sampler2DRect", {GL_SAMPLER_2D_RECT, 1, "sampler2DRect"}},
        {"sampler2DRectShadow", {GL_SAMPLER_2D_RECT_SHADOW, 1, "sampler2DRectShadow"}},
        {"samplerBuffer", {GL_SAMPLER_BUFFER, 1, "samplerBuffer"}},
        {"sampler2DMS", {GL_SAMPLER_2D_MULTISAMPLE, 1, "sampler2DMS"}},
        {"sampler2DMSArray", {GL_SAMPLER_2D_MULTISAMPLE_ARRAY, 1, "sampler2DMSArray"}},
        {"samplerCubeArray", {GL_SAMPLER_CUBE_MAP_ARRAY, 1, "samplerCubeArray"}},
        {"samplerCubeArrayShadow", {GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW, 1, "samplerCubeArrayShadow"}},
        // Integer sampler types.
        {"isampler1D", {GL_INT_SAMPLER_1D, 1, "isampler1D"}},
        {"isampler2D", {GL_INT_SAMPLER_2D, 1, "isampler2D"}},
        {"isampler3D", {GL_INT_SAMPLER_3D, 1, "isampler3D"}},
        {"isamplerCube", {GL_INT_SAMPLER_CUBE, 1, "isamplerCube"}},
        {"isampler1DArray", {GL_INT_SAMPLER_1D_ARRAY, 1, "isampler1DArray"}},
        {"isampler2DArray", {GL_INT_SAMPLER_2D_ARRAY, 1, "isampler2DArray"}},
        {"isampler2DRect", {GL_INT_SAMPLER_2D_RECT, 1, "isampler2DRect"}},
        {"isamplerBuffer", {GL_INT_SAMPLER_BUFFER, 1, "isamplerBuffer"}},
        {"isampler2DMS", {GL_INT_SAMPLER_2D_MULTISAMPLE, 1, "isampler2DMS"}},
        {"isampler2DMSArray", {GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, 1, "isampler2DMSArray"}},
        {"isamplerCubeArray", {GL_INT_SAMPLER_CUBE_MAP_ARRAY, 1, "isamplerCubeArray"}},
        // Unsigned integer sampler types.
        {"usampler1D", {GL_UNSIGNED_INT_SAMPLER_1D, 1, "usampler1D"}},
        {"usampler2D", {GL_UNSIGNED_INT_SAMPLER_2D, 1, "usampler2D"}},
        {"usampler3D", {GL_UNSIGNED_INT_SAMPLER_3D, 1, "usampler3D"}},
        {"usamplerCube", {GL_UNSIGNED_INT_SAMPLER_CUBE, 1, "usamplerCube"}},
        {"usampler1DArray", {GL_UNSIGNED_INT_SAMPLER_1D_ARRAY, 1, "usampler1DArray"}},
        {"usampler2DArray", {GL_UNSIGNED_INT_SAMPLER_2D_ARRAY, 1, "usampler2DArray"}},
        {"usampler2DRect", {GL_UNSIGNED_INT_SAMPLER_2D_RECT, 1, "usampler2DRect"}},
        {"usamplerBuffer", {GL_UNSIGNED_INT_SAMPLER_BUFFER, 1, "usamplerBuffer"}},
        {"usampler2DMS", {GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE, 1, "usampler2DMS"}},
        {"usampler2DMSArray", {GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, 1, "usampler2DMSArray"}},
        {"usamplerCubeArray", {GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY, 1, "usamplerCubeArray"}},
        // Float image types (GL 4.2+ storage images for imageLoad/imageStore).
        // CTS KHR-GL46.shading_language_420pack expects `glGetUniformLocation`
        // to find these uniforms — without entries here the scanner treats
        // `uniform image2D uni_image` as an unknown token and drops it from
        // the program's uniforms table, so getUniformLocation returns -1.
        {"image1D",               {GL_IMAGE_1D, 1, "image1D"}},
        {"image2D",               {GL_IMAGE_2D, 1, "image2D"}},
        {"image3D",               {GL_IMAGE_3D, 1, "image3D"}},
        {"imageCube",             {GL_IMAGE_CUBE, 1, "imageCube"}},
        {"image2DRect",           {GL_IMAGE_2D_RECT, 1, "image2DRect"}},
        {"image1DArray",          {GL_IMAGE_1D_ARRAY, 1, "image1DArray"}},
        {"image2DArray",          {GL_IMAGE_2D_ARRAY, 1, "image2DArray"}},
        {"imageBuffer",           {GL_IMAGE_BUFFER, 1, "imageBuffer"}},
        {"imageCubeArray",        {GL_IMAGE_CUBE_MAP_ARRAY, 1, "imageCubeArray"}},
        {"image2DMS",             {GL_IMAGE_2D_MULTISAMPLE, 1, "image2DMS"}},
        {"image2DMSArray",        {GL_IMAGE_2D_MULTISAMPLE_ARRAY, 1, "image2DMSArray"}},
        // Integer image types.
        {"iimage1D",              {GL_INT_IMAGE_1D, 1, "iimage1D"}},
        {"iimage2D",              {GL_INT_IMAGE_2D, 1, "iimage2D"}},
        {"iimage3D",              {GL_INT_IMAGE_3D, 1, "iimage3D"}},
        {"iimageCube",            {GL_INT_IMAGE_CUBE, 1, "iimageCube"}},
        {"iimage2DRect",          {GL_INT_IMAGE_2D_RECT, 1, "iimage2DRect"}},
        {"iimage1DArray",         {GL_INT_IMAGE_1D_ARRAY, 1, "iimage1DArray"}},
        {"iimage2DArray",         {GL_INT_IMAGE_2D_ARRAY, 1, "iimage2DArray"}},
        {"iimageBuffer",          {GL_INT_IMAGE_BUFFER, 1, "iimageBuffer"}},
        {"iimageCubeArray",       {GL_INT_IMAGE_CUBE_MAP_ARRAY, 1, "iimageCubeArray"}},
        {"iimage2DMS",            {GL_INT_IMAGE_2D_MULTISAMPLE, 1, "iimage2DMS"}},
        {"iimage2DMSArray",       {GL_INT_IMAGE_2D_MULTISAMPLE_ARRAY, 1, "iimage2DMSArray"}},
        // Unsigned integer image types.
        {"uimage1D",              {GL_UNSIGNED_INT_IMAGE_1D, 1, "uimage1D"}},
        {"uimage2D",              {GL_UNSIGNED_INT_IMAGE_2D, 1, "uimage2D"}},
        {"uimage3D",              {GL_UNSIGNED_INT_IMAGE_3D, 1, "uimage3D"}},
        {"uimageCube",            {GL_UNSIGNED_INT_IMAGE_CUBE, 1, "uimageCube"}},
        {"uimage2DRect",          {GL_UNSIGNED_INT_IMAGE_2D_RECT, 1, "uimage2DRect"}},
        {"uimage1DArray",         {GL_UNSIGNED_INT_IMAGE_1D_ARRAY, 1, "uimage1DArray"}},
        {"uimage2DArray",         {GL_UNSIGNED_INT_IMAGE_2D_ARRAY, 1, "uimage2DArray"}},
        {"uimageBuffer",          {GL_UNSIGNED_INT_IMAGE_BUFFER, 1, "uimageBuffer"}},
        {"uimageCubeArray",       {GL_UNSIGNED_INT_IMAGE_CUBE_MAP_ARRAY, 1, "uimageCubeArray"}},
        {"uimage2DMS",            {GL_UNSIGNED_INT_IMAGE_2D_MULTISAMPLE, 1, "uimage2DMS"}},
        {"uimage2DMSArray",       {GL_UNSIGNED_INT_IMAGE_2D_MULTISAMPLE_ARRAY, 1, "uimage2DMSArray"}},
        // Atomic counter type.
        {"atomic_uint",           {GL_UNSIGNED_INT_ATOMIC_COUNTER, 1, "atomic_uint"}},
    };
    return table;
}

const TypeEntry* lookupType(const std::string& keyword) {
    auto it = typeTable().find(keyword);
    if (it == typeTable().end()) {
        return nullptr;
    }
    return &it->second;
}

// GLSL line continuations are processed before comments. The reflection scanner
// must mirror that order or a source fragment like `// text \` + newline leaves
// the post-newline comment text as apparent code and can hide the next
// declaration from the statement parser.
std::string spliceLineContinuations(std::string_view source) {
    std::string out;
    out.reserve(source.size());
    for (std::size_t i = 0; i < source.size();) {
        if (source[i] == '\\' && i + 1 < source.size()) {
            if (source[i + 1] == '\n') {
                i += 2;
                continue;
            }
            if (source[i + 1] == '\r') {
                i += (i + 2 < source.size() && source[i + 2] == '\n') ? 3 : 2;
                continue;
            }
        }
        out.push_back(source[i++]);
    }
    return out;
}

// Strip line and block comments. Returns a copy with comments replaced by spaces
// to preserve token boundaries.
std::string stripComments(std::string_view source) {
    std::string out;
    out.reserve(source.size());
    std::size_t i = 0;
    while (i < source.size()) {
        if (i + 1 < source.size() && source[i] == '/' && source[i + 1] == '/') {
            i += 2;
            while (i < source.size() && source[i] != '\n') {
                ++i;
            }
        } else if (i + 1 < source.size() && source[i] == '/' && source[i + 1] == '*') {
            i += 2;
            while (i + 1 < source.size() && !(source[i] == '*' && source[i + 1] == '/')) {
                ++i;
            }
            i = std::min(source.size(), i + 2);
        } else {
            out.push_back(source[i++]);
        }
    }
    return out;
}

// Tokenize a single statement (already split on `;`). Returns whitespace-separated
// tokens, treating `(`, `)`, `[`, `]`, `{`, `}`, `,`, `=` as their own tokens.
std::vector<std::string> tokenize(std::string_view stmt) {
    std::vector<std::string> tokens;
    std::string current;
    auto flush = [&]() {
        if (!current.empty()) {
            tokens.push_back(std::move(current));
            current.clear();
        }
    };
    for (char c : stmt) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            flush();
        } else if (c == '(' || c == ')' || c == '[' || c == ']' ||
                   c == '{' || c == '}' || c == ',' || c == '=') {
            flush();
            tokens.emplace_back(1, c);
        } else {
            current.push_back(c);
        }
    }
    flush();
    return tokens;
}

// RC-D06 / RC-D08: extracted layout qualifiers from a `layout(...)` block.
struct LayoutQualifiers {
    GLint location = -1;  // layout(location = N), -1 = unspecified
    GLint binding  = -1;  // layout(binding  = N), -1 = unspecified
    GLint stream   = -1;  // layout(stream   = N) on a geometry output, -1 = unspecified
    // Dual-source-blend color-index from `layout(index = N)`.
    // Valid on fragment outputs per GL 4.6 §15.2; 0 = primary
    // color (default), 1 = second color for dual-source blending.
    // -1 = unspecified.
    GLint index    = -1;
    // Byte offset inside the atomic-counter buffer from
    // `layout(offset = N)` on an `atomic_uint` uniform. Required
    // for GL_ATOMIC_COUNTER_BUFFER introspection
    // (BUFFER_DATA_SIZE, ACTIVE_VARIABLES). -1 = unspecified
    // (GLSL treats that as "append after previous counter in the
    // same binding"; we default to 0 when first-seen in a binding).
    GLint offset   = -1;
    // First component within the location from `layout(component = N)`
    // on a stage input or output (ARB_enhanced_layouts). -1 = unspecified.
    GLint component = -1;
    // Image format qualifier — `layout(rgba32f)` etc. on an image
    // load/store uniform. Stored as internal-format GLenum. 0 =
    // unspecified. Cross-stage link consistency compares this.
    GLenum imageFormat = 0;
    // GL_ARB_bindless_texture section 4.4.6 as it edits GLSL: 1 for
    // `bindless_sampler` (resp. `bindless_image`), 2 for `bound_sampler`
    // (resp. `bound_image`), 0 when the qualifier names neither.
    std::uint8_t bindlessSampler = 0;
    std::uint8_t bindlessImage = 0;
};

// Map a GLSL image format keyword (`rgba32f`, `rgba16f`, `rgba8`,
// `rg32ui`, ...) to its internal-format GLenum. Covers GL 4.2
// Table 3.16 — the canonical 42-entry set that `layout(FORMAT)` on
// image load/store uniforms can name. Returns 0 for unrecognised
// tokens so the layout-qualifier parser can leave the field
// unspecified without false-positive matches.
GLenum imageFormatEnumForKeyword(const std::string& kw) {
    static const std::unordered_map<std::string, GLenum> table = {
        // Float (GL 4.2 Table 3.16)
        {"rgba32f", GL_RGBA32F},
        {"rgba16f", GL_RGBA16F},
        {"rg32f",   GL_RG32F},
        {"rg16f",   GL_RG16F},
        {"r11f_g11f_b10f", GL_R11F_G11F_B10F},
        {"r32f",    GL_R32F},
        {"r16f",    GL_R16F},
        // Signed int
        {"rgba32i", GL_RGBA32I},
        {"rgba16i", GL_RGBA16I},
        {"rgba8i",  GL_RGBA8I},
        {"rg32i",   GL_RG32I},
        {"rg16i",   GL_RG16I},
        {"rg8i",    GL_RG8I},
        {"r32i",    GL_R32I},
        {"r16i",    GL_R16I},
        {"r8i",     GL_R8I},
        // Unsigned int
        {"rgba32ui", GL_RGBA32UI},
        {"rgba16ui", GL_RGBA16UI},
        {"rgba8ui",  GL_RGBA8UI},
        {"rgb10_a2ui", GL_RGB10_A2UI},
        {"rg32ui",   GL_RG32UI},
        {"rg16ui",   GL_RG16UI},
        {"rg8ui",    GL_RG8UI},
        {"r32ui",    GL_R32UI},
        {"r16ui",    GL_R16UI},
        {"r8ui",     GL_R8UI},
        // Unorm
        {"rgba16",   GL_RGBA16},
        {"rgb10_a2", GL_RGB10_A2},
        {"rgba8",    GL_RGBA8},
        {"rg16",     GL_RG16},
        {"rg8",      GL_RG8},
        {"r16",      GL_R16},
        {"r8",       GL_R8},
        // Snorm
        {"rgba16_snorm", GL_RGBA16_SNORM},
        {"rgba8_snorm",  GL_RGBA8_SNORM},
        {"rg16_snorm",   GL_RG16_SNORM},
        {"rg8_snorm",    GL_RG8_SNORM},
        {"r16_snorm",    GL_R16_SNORM},
        {"r8_snorm",     GL_R8_SNORM},
    };
    auto it = table.find(kw);
    return (it != table.end()) ? it->second : 0;
}

// The tokens of each global `const` initialiser read so far, keyed by the
// constant's name (recorded by reflectGLSL).
using ConstantInitializers = std::unordered_map<std::string, std::vector<std::string>>;

// GLSL 4.40 and GL_ARB_enhanced_layouts let the value of an integer layout
// qualifier be any integral constant expression: after
// `const uint last = 31u;` a shader may declare
// `layout(location = last, component = 2) in float x;` or use
// `location = last - 3`. The compiler evaluates the expression, so the scan
// must read the same number, or the program interface reports a location or
// component the shader does not use. This parser evaluates integer literals
// in any base with an optional `u` suffix, the names of global constants
// declared earlier, `int(...)` and `uint(...)`, parentheses, unary + and -,
// and the binary * / % + - operators with their GLSL precedence. Any other
// form (a built-in constant, a function call, an array element, `.length()`)
// is left unevaluated.
class LayoutValueParser {
public:
    LayoutValueParser(const std::string& text, const ConstantInitializers* constants, int depth)
        : text_(text), constants_(constants), depth_(depth) {}

    bool parse(std::int64_t& value) {
        if (!parseAdditive(value)) {
            return false;
        }
        skipSpace();
        return pos_ == text_.size();
    }

private:
    // A constant may be defined through others; the depth bound stops a
    // chain that refers back to itself. The nesting bound limits recursion
    // through parentheses and unary operators.
    static constexpr int kMaxConstantDepth = 8;
    static constexpr int kMaxNesting = 64;

    // GLSL integers are 32 bits wide; a larger intermediate value is not one
    // the compiler produced, so the parse gives up instead.
    static bool inRange(std::int64_t value) {
        return value >= -0xffffffffLL && value <= 0xffffffffLL;
    }

    void skipSpace() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) {
            ++pos_;
        }
    }

    bool next(char c) {
        skipSpace();
        return pos_ < text_.size() && text_[pos_] == c;
    }

    bool parseAdditive(std::int64_t& value) {
        if (!parseMultiplicative(value)) {
            return false;
        }
        while (next('+') || next('-')) {
            const char op = text_[pos_++];
            std::int64_t rhs = 0;
            if (!parseMultiplicative(rhs)) {
                return false;
            }
            value = (op == '+') ? value + rhs : value - rhs;
            if (!inRange(value)) {
                return false;
            }
        }
        return true;
    }

    bool parseMultiplicative(std::int64_t& value) {
        if (!parseUnary(value)) {
            return false;
        }
        while (next('*') || next('/') || next('%')) {
            const char op = text_[pos_++];
            std::int64_t rhs = 0;
            if (!parseUnary(rhs)) {
                return false;
            }
            if (op == '*') {
                value *= rhs;
            } else if (rhs == 0) {
                return false;
            } else {
                value = (op == '/') ? value / rhs : value % rhs;
            }
            if (!inRange(value)) {
                return false;
            }
        }
        return true;
    }

    bool parseUnary(std::int64_t& value) {
        if (++nesting_ > kMaxNesting) {
            return false;
        }
        bool ok = false;
        if (next('+') || next('-')) {
            const char op = text_[pos_++];
            ok = parseUnary(value);
            if (ok && op == '-') {
                value = -value;
            }
        } else {
            ok = parsePrimary(value);
        }
        --nesting_;
        return ok;
    }

    bool parseParenthesized(std::int64_t& value) {
        ++pos_;  // the opening parenthesis
        if (!parseAdditive(value) || !next(')')) {
            return false;
        }
        ++pos_;
        return true;
    }

    bool parsePrimary(std::int64_t& value) {
        if (next('(')) {
            return parseParenthesized(value);
        }
        const std::size_t start = pos_;
        while (pos_ < text_.size() &&
               (std::isalnum(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '_')) {
            ++pos_;
        }
        if (pos_ == start) {
            return false;
        }
        std::string word = text_.substr(start, pos_ - start);
        if (std::isdigit(static_cast<unsigned char>(word[0]))) {
            if (word.back() == 'u' || word.back() == 'U') {
                word.pop_back();
            }
            char* end = nullptr;
            value = std::strtoll(word.c_str(), &end, 0);
            return end != word.c_str() && *end == '\0' && inRange(value);
        }
        // `int(e)` and `uint(e)` convert between the integer types, which
        // leaves any value a layout qualifier can hold unchanged.
        if ((word == "int" || word == "uint") && next('(')) {
            return parseParenthesized(value);
        }
        // An element or member of a constant, or a function call, is not read.
        if (next('[') || next('.') || next('(') || constants_ == nullptr ||
            depth_ >= kMaxConstantDepth) {
            return false;
        }
        const auto found = constants_->find(word);
        if (found == constants_->end()) {
            return false;
        }
        std::string initializer;
        for (const std::string& token : found->second) {
            initializer += token;
            initializer += ' ';
        }
        LayoutValueParser nested(initializer, constants_, depth_ + 1);
        return nested.parse(value);
    }

    const std::string& text_;
    const ConstantInitializers* constants_ = nullptr;
    int depth_ = 0;
    int nesting_ = 0;
    std::size_t pos_ = 0;
};

// Reads the value of `name = value` in a layout qualifier; the value runs
// from `begin` to the comma or closing parenthesis that ends it. A single
// integer literal is read as before. Any other value is evaluated as an
// integral constant expression; one the scan cannot evaluate keeps the
// reading of its first token as a literal.
GLint readLayoutQualifierValue(const std::vector<std::string>& tokens,
                               std::size_t begin,
                               const ConstantInitializers* constants) {
    const char* first = tokens[begin].c_str();
    char* firstEnd = nullptr;
    const GLint literal = static_cast<GLint>(std::strtol(first, &firstEnd, 0));
    std::size_t end = begin;
    for (std::size_t depth = 0; end < tokens.size(); ++end) {
        if (tokens[end] == "(") {
            ++depth;
        } else if (tokens[end] == ")") {
            if (depth == 0) {
                break;
            }
            --depth;
        } else if (tokens[end] == "," && depth == 0) {
            break;
        }
    }
    const bool singleLiteral =
        end == begin + 1 && firstEnd != first &&
        (*firstEnd == '\0' ||
         ((*firstEnd == 'u' || *firstEnd == 'U') && firstEnd[1] == '\0'));
    if (singleLiteral) {
        return literal;
    }
    std::string text;
    for (std::size_t i = begin; i < end; ++i) {
        text += tokens[i];
        text += ' ';
    }
    std::int64_t value = 0;
    LayoutValueParser parser(text, constants, 0);
    if (parser.parse(value) && value >= INT32_MIN && value <= INT32_MAX) {
        return static_cast<GLint>(value);
    }
    return literal;
}

// Parse `layout(location = N, binding = M)` and similar.  Returns the
// explicit location and binding if found, otherwise -1 for each.  The
// tokens vector is mutated to drop the layout block. `constants` holds the
// global constants declared before the statement, which a value written as
// a constant expression may name.
LayoutQualifiers extractLayoutQualifiers(std::vector<std::string>& tokens,
                                         const ConstantInitializers* constants = nullptr) {
    LayoutQualifiers result;
    if (tokens.empty() || tokens.front() != "layout") {
        return result;
    }
    if (tokens.size() < 3 || tokens[1] != "(") {
        return result;
    }
    std::size_t i = 2;
    std::size_t depth = 1;
    while (i < tokens.size() && depth > 0) {
        if (tokens[i] == "(") {
            ++depth;
        } else if (tokens[i] == ")") {
            --depth;
            if (depth == 0) {
                ++i;
                break;
            }
        } else if (i + 2 < tokens.size() && tokens[i + 1] == "=") {
            // GL 4.6 §4.10 permits the integer literal in a layout
            // qualifier to use any of the standard integer notations:
            // decimal (42), octal (052), or hexadecimal (0x2a). Base 0
            // lets strtol auto-detect from the prefix. Hard-coding base
            // 10 was failing KHR-GL46.explicit_uniform_location.uniform-loc-nondecimal
            // which declares `layout(location = 0xa)` and `layout(location = 010)`.
            if (tokens[i] == "location") {
                result.location = readLayoutQualifierValue(tokens, i + 2, constants);
            } else if (tokens[i] == "binding") {
                result.binding = readLayoutQualifierValue(tokens, i + 2, constants);
            } else if (tokens[i] == "index") {
                result.index = readLayoutQualifierValue(tokens, i + 2, constants);
            } else if (tokens[i] == "offset") {
                result.offset = readLayoutQualifierValue(tokens, i + 2, constants);
            } else if (tokens[i] == "stream") {
                result.stream = readLayoutQualifierValue(tokens, i + 2, constants);
            } else if (tokens[i] == "component") {
                result.component = readLayoutQualifierValue(tokens, i + 2, constants);
            }
        } else {
            // Bare token (no `= value`) — check for image format
            // qualifier like `rgba32f`, `r11f_g11f_b10f`, etc. These
            // are the only layout qualifiers that don't use the
            // `name = value` pattern inside `layout(...)`. Other
            // bare tokens (std140, row_major, triangles, ...) are
            // ignored here.
            GLenum fmt = imageFormatEnumForKeyword(tokens[i]);
            if (fmt != 0) {
                result.imageFormat = fmt;
            }
            if (tokens[i] == "bindless_sampler") {
                result.bindlessSampler = 1;
            } else if (tokens[i] == "bound_sampler") {
                result.bindlessSampler = 2;
            } else if (tokens[i] == "bindless_image") {
                result.bindlessImage = 1;
            } else if (tokens[i] == "bound_image") {
                result.bindlessImage = 2;
            }
        }
        ++i;
    }
    tokens.erase(tokens.begin(), tokens.begin() + static_cast<std::ptrdiff_t>(i));
    return result;
}

// Phase 8X Group 4d follow-up¹⁵ — scalar kind routing for default-value
// initializer parsing. Samplers route through the integer path because a
// `uniform sampler2D tex = 0;` style initializer (if we ever saw one) would
// be interpreted as a texture-unit index, matching how glUniform1i sets
// sampler uniforms in practice.
enum class UniformScalarKind { Float, Int, UInt, Double, Int64, UInt64 };

bool matrixShape(GLenum type, GLint& cols, GLint& rows) {
    switch (type) {
        case GL_FLOAT_MAT2:
        case GL_DOUBLE_MAT2:
            cols = 2;
            rows = 2;
            return true;
        case GL_FLOAT_MAT3:
        case GL_DOUBLE_MAT3:
            cols = 3;
            rows = 3;
            return true;
        case GL_FLOAT_MAT4:
        case GL_DOUBLE_MAT4:
            cols = 4;
            rows = 4;
            return true;
        case GL_FLOAT_MAT2x3:
        case GL_DOUBLE_MAT2x3:
            cols = 2;
            rows = 3;
            return true;
        case GL_FLOAT_MAT2x4:
        case GL_DOUBLE_MAT2x4:
            cols = 2;
            rows = 4;
            return true;
        case GL_FLOAT_MAT3x2:
        case GL_DOUBLE_MAT3x2:
            cols = 3;
            rows = 2;
            return true;
        case GL_FLOAT_MAT3x4:
        case GL_DOUBLE_MAT3x4:
            cols = 3;
            rows = 4;
            return true;
        case GL_FLOAT_MAT4x2:
        case GL_DOUBLE_MAT4x2:
            cols = 4;
            rows = 2;
            return true;
        case GL_FLOAT_MAT4x3:
        case GL_DOUBLE_MAT4x3:
            cols = 4;
            rows = 3;
            return true;
        default:
            return false;
    }
}

UniformScalarKind scalarKindForType(GLenum type) {
    switch (type) {
        case GL_INT64_ARB: case GL_INT64_VEC2_ARB: case GL_INT64_VEC3_ARB: case GL_INT64_VEC4_ARB:
            return UniformScalarKind::Int64;
        case GL_UNSIGNED_INT64_ARB: case GL_UNSIGNED_INT64_VEC2_ARB:
        case GL_UNSIGNED_INT64_VEC3_ARB: case GL_UNSIGNED_INT64_VEC4_ARB:
            return UniformScalarKind::UInt64;
        default:
            break;
    }
    switch (type) {
        case GL_FLOAT:
        case GL_FLOAT_VEC2:
        case GL_FLOAT_VEC3:
        case GL_FLOAT_VEC4:
        case GL_FLOAT_MAT2:
        case GL_FLOAT_MAT3:
        case GL_FLOAT_MAT4:
        case GL_FLOAT_MAT2x3:
        case GL_FLOAT_MAT2x4:
        case GL_FLOAT_MAT3x2:
        case GL_FLOAT_MAT3x4:
        case GL_FLOAT_MAT4x2:
        case GL_FLOAT_MAT4x3:
            return UniformScalarKind::Float;
        case GL_DOUBLE:
        case GL_DOUBLE_VEC2:
        case GL_DOUBLE_VEC3:
        case GL_DOUBLE_VEC4:
        case GL_DOUBLE_MAT2:
        case GL_DOUBLE_MAT3:
        case GL_DOUBLE_MAT4:
        case GL_DOUBLE_MAT2x3:
        case GL_DOUBLE_MAT2x4:
        case GL_DOUBLE_MAT3x2:
        case GL_DOUBLE_MAT3x4:
        case GL_DOUBLE_MAT4x2:
        case GL_DOUBLE_MAT4x3:
            return UniformScalarKind::Double;
        case GL_UNSIGNED_INT:
        case GL_UNSIGNED_INT_VEC2:
        case GL_UNSIGNED_INT_VEC3:
        case GL_UNSIGNED_INT_VEC4:
        case GL_UNSIGNED_INT64_ARB:
        case GL_UNSIGNED_INT64_VEC2_ARB:
        case GL_UNSIGNED_INT64_VEC3_ARB:
        case GL_UNSIGNED_INT64_VEC4_ARB:
            return UniformScalarKind::UInt;
        default:
            // GL_INT*, GL_BOOL*, all sampler types.
            return UniformScalarKind::Int;
    }
}

// Phase 8X Group 4d follow-up¹⁵ — parse a GLSL 4.20 uniform default-value
// initializer of the form
//   = <numeric-literal>
//   = <typeword> ( <num-list> )
//   = <typeword> [ <array-size> ] ( <num-list> )
// where scalar/vector <num-list> is one comma-separated numeric literal
// (scalar broadcast) or exactly `components` comma-separated numeric literals.
// Array constructors must provide exactly one element's worth of components per
// array entry; unsized arrays infer their size from the initializer. On recognition,
// populates whichever of `out.defaultFloats` / `defaultInts` / `defaultUints`
// matches the declared variable's scalar kind. On any unrecognized token the
// function bails out silently, leaving the default vectors empty so
// linkProgram falls back to zero-seeding.
//
// A literal collected from an initializer: its value as a double, which every
// 32-bit and floating kind consumes, and, for an integer literal, its exact
// 64-bit pattern, which the 64-bit integer kinds consume.
struct InitValue {
    double d = 0.0;
    std::uint64_t bits = 0;
    bool exact = false;
    InitValue() = default;
    InitValue(double v) : d(v) {}   // implicit by design: the collectors build from doubles
    operator double() const { return d; }
};

void storeDefaultValues(GLenum type, const std::vector<InitValue>& values, GLShaderDeclaration& out);

bool parseNumericDefaultLiteral(const std::string& tok, double& outValue) {
    if (tok.empty()) {
        return false;
    }
    const char first = tok[0];
    if (first != '-' && first != '+' && first != '.' &&
        !std::isdigit(static_cast<unsigned char>(first))) {
        return false;
    }

    std::string literal = tok;
    // GLSL 4.60 §4.1.3: a hexadecimal integer literal is `0x`/`0X`, hex digits, and an optional
    // integer suffix. `f`/`F` are DIGITS there, so the suffix strip below eats value bits
    // (`0xff` -> `0x`, which parses as nothing; `0x000000ff` -> `0x000000`, which strtod reads
    // as the hex-float 0.0). piglit glsl-1.30 fs-shift-left-of-shift-left and the two
    // fs-uint-to-float-of-extract-int* rows seed `uniform int a = 0x...` with 0 for exactly
    // this reason. Read hexadecimal on its own: strip only integer suffixes, parse base 16,
    // and hand the bit pattern to the caller, which narrows it to the declared type so
    // `uniform int a = 0xffffffff;` becomes -1 as the two's-complement reading requires.
    {
        const std::size_t digits = (first == '-' || first == '+') ? 1u : 0u;
        if (digits + 1 < literal.size() && literal[digits] == '0' &&
            (literal[digits + 1] == 'x' || literal[digits + 1] == 'X')) {
            while (!literal.empty() && (literal.back() == 'u' || literal.back() == 'U' ||
                                        literal.back() == 'l' || literal.back() == 'L')) {
                literal.pop_back();
            }
            const char* hexBegin = literal.c_str() + digits + 2;
            char* hexEnd = nullptr;
            const unsigned long long hexValue = std::strtoull(hexBegin, &hexEnd, 16);
            if (hexEnd == hexBegin || *hexEnd != '\0') {
                return false;
            }
            outValue = static_cast<double>(hexValue);
            if (first == '-') {
                outValue = -outValue;
            }
            return true;
        }
    }
    while (!literal.empty()) {
        const char c = literal.back();
        if (c == 'u' || c == 'U' || c == 'l' || c == 'L' || c == 'f' || c == 'F') {
            literal.pop_back();
        } else {
            break;
        }
    }
    if (literal.empty() || literal == "+" || literal == "-") {
        return false;
    }

    char* endp = nullptr;
    const double floatValue = std::strtod(literal.c_str(), &endp);
    if (endp != literal.c_str() && *endp == '\0') {
        outValue = floatValue;
        return true;
    }

    if (literal.front() == '-') {
        endp = nullptr;
        const long long intValue = std::strtoll(literal.c_str(), &endp, 0);
        if (endp != literal.c_str() && *endp == '\0') {
            outValue = static_cast<double>(intValue);
            return true;
        }
    } else {
        endp = nullptr;
        const unsigned long long uintValue = std::strtoull(literal.c_str(), &endp, 0);
        if (endp != literal.c_str() && *endp == '\0') {
            outValue = static_cast<double>(uintValue);
            return true;
        }
    }

    return false;
}

bool findMatchingToken(const std::vector<std::string>& tokens,
                       std::size_t openIndex,
                       const char* openToken,
                       const char* closeToken,
                       std::size_t limit,
                       std::size_t& closeIndex) {
    if (openIndex >= tokens.size() || tokens[openIndex] != openToken) {
        return false;
    }
    std::size_t depth = 1;
    closeIndex = openIndex + 1;
    while (closeIndex < limit && closeIndex < tokens.size()) {
        if (tokens[closeIndex] == openToken) {
            ++depth;
        } else if (tokens[closeIndex] == closeToken) {
            --depth;
            if (depth == 0) {
                return true;
            }
        }
        ++closeIndex;
    }
    return false;
}

bool parseArraySuffix(const std::vector<std::string>& tokens,
                      std::size_t openIndex,
                      std::size_t& closeIndex,
                      GLint& arraySize) {
    if (!findMatchingToken(tokens, openIndex, "[", "]", tokens.size(), closeIndex)) {
        return false;
    }
    arraySize = 0;
    if (closeIndex == openIndex + 1) {
        return true;
    }
    if (closeIndex == openIndex + 2) {
        char* endp = nullptr;
        const long value = std::strtol(tokens[openIndex + 1].c_str(), &endp, 10);
        if (endp != tokens[openIndex + 1].c_str() && *endp == '\0' && value > 0) {
            arraySize = static_cast<GLint>(value);
        }
    }
    return true;
}

// The exact 64-bit pattern of an integer literal (decimal, hex or octal, an
// optional sign, u / l suffixes); false for anything that is not one.
bool parseExactIntegerLiteral(const std::string& tok, std::uint64_t& outBits, bool& outExact) {
    outExact = false;
    std::string literal = tok;
    while (!literal.empty() && (literal.back() == 'u' || literal.back() == 'U' ||
                                literal.back() == 'l' || literal.back() == 'L')) {
        literal.pop_back();
    }
    std::size_t pos = 0;
    bool negative = false;
    if (!literal.empty() && (literal[0] == '-' || literal[0] == '+')) {
        negative = literal[0] == '-';
        pos = 1;
    }
    if (pos >= literal.size() || !std::isdigit(static_cast<unsigned char>(literal[pos]))) {
        return false;
    }
    const bool hex = literal.size() > pos + 1 && literal[pos] == '0' &&
                     (literal[pos + 1] == 'x' || literal[pos + 1] == 'X');
    for (std::size_t k = pos; k < literal.size(); ++k) {
        const char c = literal[k];
        if (c == '.' || (!hex && (c == 'e' || c == 'E'))) {
            return false;
        }
    }
    char* endp = nullptr;
    const unsigned long long magnitude = std::strtoull(literal.c_str() + pos, &endp, 0);
    if (endp == literal.c_str() + pos || *endp != '\0') {
        return false;
    }
    outBits = negative ? (0ull - magnitude) : magnitude;
    outExact = true;
    return true;
}

bool collectInitializerValues(const std::vector<std::string>& tokens,
                              std::size_t begin,
                              std::size_t end,
                              std::vector<InitValue>& outValues) {
    for (std::size_t i = begin; i < end && i < tokens.size();) {
        const std::string& tok = tokens[i];
        if (tok.empty() || tok == "," || tok == "(" || tok == ")" ||
            tok == "[" || tok == "]" || tok == "{" || tok == "}") {
            ++i;
            continue;
        }

        const TypeEntry* ctorType = lookupType(tok);
        if (ctorType != nullptr) {
            std::size_t callIndex = i + 1;
            if (callIndex < end && tokens[callIndex] == "[") {
                std::size_t closeBracket = callIndex;
                GLint ignoredArraySize = 0;
                if (!parseArraySuffix(tokens, callIndex, closeBracket, ignoredArraySize)) {
                    return false;
                }
                callIndex = closeBracket + 1;
            }
            if (callIndex < end && tokens[callIndex] == "(") {
                std::size_t closeParen = callIndex;
                if (!findMatchingToken(tokens, callIndex, "(", ")", end, closeParen)) {
                    return false;
                }
                std::vector<InitValue> nested;
                if (!collectInitializerValues(tokens, callIndex + 1, closeParen, nested) ||
                    nested.empty()) {
                    return false;
                }
                if (nested.size() == 1u && ctorType->components > 1) {
                    GLint matrixCols = 0;
                    GLint matrixRows = 0;
                    if (matrixShape(ctorType->type, matrixCols, matrixRows)) {
                        std::vector<InitValue> diagonalMatrix(
                            static_cast<std::size_t>(ctorType->components), 0.0);
                        const GLint diagonalCount = std::min(matrixCols, matrixRows);
                        for (GLint diagonal = 0; diagonal < diagonalCount; ++diagonal) {
                            diagonalMatrix[static_cast<std::size_t>(
                                diagonal * matrixRows + diagonal)] = nested[0];
                        }
                        outValues.insert(outValues.end(),
                                         diagonalMatrix.begin(),
                                         diagonalMatrix.end());
                    } else {
                        outValues.insert(outValues.end(),
                                         static_cast<std::size_t>(ctorType->components),
                                         nested[0]);
                    }
                } else if (nested.size() == static_cast<std::size_t>(ctorType->components)) {
                    outValues.insert(outValues.end(), nested.begin(), nested.end());
                } else {
                    return false;
                }
                i = closeParen + 1;
                continue;
            }
            return false;
        }

        InitValue value;
        if (tok == "true" || tok == "false") {
            value.d = tok == "true" ? 1.0 : 0.0;
        } else if (!parseNumericDefaultLiteral(tok, value.d)) {
            return false;
        } else {
            parseExactIntegerLiteral(tok, value.bits, value.exact);
        }
        outValues.push_back(value);
        ++i;
    }
    return true;
}

void parseDefaultInitializer(
    const std::vector<std::string>& tokens,
    std::size_t exprStart,
    const TypeEntry& varEntry,
    GLShaderDeclaration& out
) {
    const GLint components = varEntry.components;
    if (components <= 0) {
        return;
    }

    // Find the argument list range [argBegin, argEnd).
    std::size_t argBegin = exprStart;
    std::size_t argEnd = tokens.size();

    // Constructor forms: `<typeword> ( ... )` and
    // `<typeword> [ <array-size> ] ( ... )`. Skip the type/array wrapper and
    // scan forward to the matching close paren.
    std::size_t openParen = tokens.size();
    if (exprStart + 1 < tokens.size() && tokens[exprStart + 1] == "(") {
        openParen = exprStart + 1;
    } else if (exprStart + 2 < tokens.size() && tokens[exprStart + 1] == "[") {
        std::size_t closeBracket = exprStart + 2;
        std::size_t bracketDepth = 1;
        while (closeBracket < tokens.size() && bracketDepth > 0) {
            if (tokens[closeBracket] == "[") {
                ++bracketDepth;
            } else if (tokens[closeBracket] == "]") {
                --bracketDepth;
                if (bracketDepth == 0) {
                    break;
                }
            }
            ++closeBracket;
        }
        if (closeBracket + 1 < tokens.size() && tokens[closeBracket + 1] == "(") {
            openParen = closeBracket + 1;
        }
    }
    if (openParen < tokens.size()) {
        argBegin = openParen + 1;
        std::size_t depth = 1;
        argEnd = argBegin;
        while (argEnd < tokens.size() && depth > 0) {
            if (tokens[argEnd] == "(") {
                ++depth;
            } else if (tokens[argEnd] == ")") {
                --depth;
                if (depth == 0) {
                    break;
                }
            }
            ++argEnd;
        }
    }

    // Collect numeric literals from the argument range, skipping punctuation.
    // Constructor calls nested inside array constructors are flattened, with
    // scalar vector constructors broadcast to the declared component width.
    std::vector<InitValue> values;
    values.reserve(static_cast<std::size_t>(components) *
                   static_cast<std::size_t>(std::max<GLint>(out.arraySize, 1)));
    if (!collectInitializerValues(tokens, argBegin, argEnd, values)) {
        return;
    }
    if (values.empty()) {
        return;
    }

    std::size_t expectedComponents = static_cast<std::size_t>(components);
    if (out.isArray) {
        if (out.arraySize <= 0) {
            if (values.size() % static_cast<std::size_t>(components) != 0) {
                return;
            }
            out.arraySize = static_cast<GLint>(
                values.size() / static_cast<std::size_t>(components));
            if (out.arraySize <= 0) {
                return;
            }
        }
        expectedComponents = static_cast<std::size_t>(components) *
                             static_cast<std::size_t>(out.arraySize);
    } else if (values.size() == 1 && components > 1) {
        // Scalar broadcast: `vec4(1.0)` -> {1,1,1,1}. Array constructors do
        // not use this path because they must provide one value per element.
        // A matrix built from one scalar is the scaled identity GLSL defines
        // (`mat4(1.)`), not a matrix of that scalar.
        GLint matrixCols = 0;
        GLint matrixRows = 0;
        if (matrixShape(varEntry.type, matrixCols, matrixRows)) {
            const double scalar = values[0];
            values.assign(static_cast<std::size_t>(components), 0.0);
            const GLint diagonalCount = std::min(matrixCols, matrixRows);
            for (GLint diagonal = 0; diagonal < diagonalCount; ++diagonal) {
                values[static_cast<std::size_t>(diagonal * matrixRows + diagonal)] = scalar;
            }
        } else {
            values.resize(static_cast<std::size_t>(components), values[0]);
        }
    }
    if (values.size() != expectedComponents) {
        return;
    }

    storeDefaultValues(varEntry.type, values, out);
}

// Stores collected initializer values in the vector that matches the type's
// scalar kind; shared by plain uniforms and the leaves of struct uniforms.
void storeDefaultValues(GLenum type, const std::vector<InitValue>& values, GLShaderDeclaration& out) {
    const std::size_t expectedComponents = values.size();
    // Integer targets take the low 32 bits of the literal's integer value, so a 32-bit
    // unsigned pattern (`0xffffffff`) lands in an `int` as -1 and `uint(-1)` as 0xffffffff.
    // A direct double -> GLint cast of an out-of-range value is undefined (it saturates on
    // arm64). Literals are bounded to the exactly-representable integer range first.
    auto lowWord = [](double v) -> GLuint {
        const double bounded = std::max(-9007199254740992.0, std::min(9007199254740992.0, v));
        return static_cast<GLuint>(static_cast<long long>(bounded));
    };
    switch (scalarKindForType(type)) {
        case UniformScalarKind::Float:
            out.defaultFloats.reserve(expectedComponents);
            for (double v : values) {
                out.defaultFloats.push_back(static_cast<GLfloat>(v));
            }
            break;
        case UniformScalarKind::Int:
            out.defaultInts.reserve(expectedComponents);
            for (double v : values) {
                out.defaultInts.push_back(static_cast<GLint>(lowWord(v)));
            }
            break;
        case UniformScalarKind::UInt:
            out.defaultUints.reserve(expectedComponents);
            for (double v : values) {
                out.defaultUints.push_back(lowWord(v));
            }
            break;
        case UniformScalarKind::Double:
            // The literal was parsed as a double; keep every bit of it.
            out.defaultDoubles.assign(values.begin(), values.end());
            break;
        case UniformScalarKind::Int64:
        case UniformScalarKind::UInt64: {
            // An integer literal keeps its exact 64-bit pattern; any other
            // literal takes the truncated value of its double.
            auto wideWord = [](const InitValue& v) -> std::uint64_t {
                if (v.exact) return v.bits;
                if (v.d < 0.0) {
                    const double bounded = std::max(-9223372036854775808.0, v.d);
                    return static_cast<std::uint64_t>(static_cast<long long>(bounded));
                }
                const double bounded = std::min(18446744073709549568.0, v.d);
                return static_cast<std::uint64_t>(bounded);
            };
            if (scalarKindForType(type) == UniformScalarKind::Int64) {
                out.defaultInt64s.reserve(expectedComponents);
                for (const InitValue& v : values) out.defaultInt64s.push_back(static_cast<GLint64>(wideWord(v)));
            } else {
                out.defaultUint64s.reserve(expectedComponents);
                for (const InitValue& v : values) out.defaultUint64s.push_back(static_cast<GLuint64>(wideWord(v)));
            }
            break;
        }
    }
}


// Struct-typed uniform initializers. A global `struct Name { ... }` body
// is kept as its member list; `uniform Name x = Name(...)`, `Name[2](...)`
// or `{ ... }` is then walked member by member down to basic-typed leaves,
// each named the way reflection names it.
struct StructMemberDecl {
    std::string typeToken;   // a basic type keyword or another struct's name
    std::string name;
    GLint arraySize = 0;     // 0: not an array
};
using StructTable = std::unordered_map<std::string, std::vector<StructMemberDecl>>;

// `[precision] <type> <name> [N] (, <name> [N])*` statements separated by ';'.
std::vector<StructMemberDecl> parseStructBody(const std::string& body) {
    std::vector<StructMemberDecl> members;
    std::size_t start = 0;
    while (start <= body.size()) {
        std::size_t semi = body.find(';', start);
        if (semi == std::string::npos) semi = body.size();
        std::vector<std::string> t = tokenize(std::string_view(body).substr(start, semi - start));
        start = semi + 1;
        while (!t.empty() && (t.front() == "highp" || t.front() == "mediump" || t.front() == "lowp")) {
            t.erase(t.begin());
        }
        if (t.size() < 2) {
            if (semi >= body.size()) break;
            continue;
        }
        const std::string typeToken = t[0];
        GLint typeArray = 0;
        std::size_t i = 1;
        if (i + 2 < t.size() && t[i] == "[" && t[i + 2] == "]") {          // `vec4[2] v;`
            typeArray = static_cast<GLint>(std::strtol(t[i + 1].c_str(), nullptr, 10));
            i += 3;
        }
        while (i < t.size()) {
            StructMemberDecl m;
            m.typeToken = typeToken;
            m.name = t[i++];
            m.arraySize = typeArray;
            if (i + 2 < t.size() && t[i] == "[" && t[i + 2] == "]") {
                m.arraySize = static_cast<GLint>(std::strtol(t[i + 1].c_str(), nullptr, 10));
                i += 3;
            }
            members.push_back(std::move(m));
            if (i < t.size() && t[i] == ",") ++i; else break;
        }
        if (semi >= body.size()) break;
    }
    return members;
}

// Splits [begin, end) at the commas of nesting depth 0 over (), [] and {}.
std::vector<std::pair<std::size_t, std::size_t>> splitTopLevelArgs(
    const std::vector<std::string>& tokens, std::size_t begin, std::size_t end) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    std::size_t depth = 0, argBegin = begin;
    for (std::size_t i = begin; i < end; ++i) {
        const std::string& tk = tokens[i];
        if (tk == "(" || tk == "[" || tk == "{") ++depth;
        else if (tk == ")" || tk == "]" || tk == "}") { if (depth > 0) --depth; }
        else if (tk == "," && depth == 0) { out.emplace_back(argBegin, i); argBegin = i + 1; }
    }
    if (argBegin < end) out.emplace_back(argBegin, end);
    return out;
}

// An aggregate value is `Type ( args )`, `Type [n] ( args )` or `{ args }`.
bool aggregateArgsRange(const std::vector<std::string>& tokens, std::size_t begin, std::size_t end,
                        std::size_t& argsBegin, std::size_t& argsEnd) {
    if (begin >= end) return false;
    std::size_t open = begin;
    const char* openTok = "{";
    const char* closeTok = "}";
    if (tokens[begin] != "{") {
        open = begin + 1;
        if (open < end && tokens[open] == "[") {
            std::size_t closeBracket = open;
            GLint ignored = 0;
            if (!parseArraySuffix(tokens, open, closeBracket, ignored)) return false;
            open = closeBracket + 1;
        }
        openTok = "(";
        closeTok = ")";
    }
    std::size_t close = open;
    if (!findMatchingToken(tokens, open, openTok, closeTok, end, close) || close + 1 != end) return false;
    argsBegin = open + 1;
    argsEnd = close;
    return true;
}

bool flattenTypedInitializer(const StructTable& structs, const std::string& typeToken, GLint arraySize,
                             const std::string& prefix, const std::vector<std::string>& tokens,
                             std::size_t begin, std::size_t end, std::vector<GLShaderDeclaration>& leaves) {
    const auto structIt = structs.find(typeToken);
    const TypeEntry* basic = structIt == structs.end() ? lookupType(typeToken) : nullptr;
    if (structIt == structs.end() && basic == nullptr) return false;
    if (basic != nullptr) {
        std::vector<InitValue> values;
        // An array leaf arrives wrapped (`vec4[2](...)` or `{ ... }`); the
        // value collector reads one element's constructor at a time, so
        // the wrapper is stripped first.
        std::size_t valuesBegin = begin, valuesEnd = end;
        if (arraySize > 0) {
            std::size_t ab = 0, ae = 0;
            if (aggregateArgsRange(tokens, begin, end, ab, ae)) { valuesBegin = ab; valuesEnd = ae; }
        }
        if (!collectInitializerValues(tokens, valuesBegin, valuesEnd, values) || values.empty()) return false;
        const std::size_t comps = static_cast<std::size_t>(basic->components);
        const std::size_t want = comps * static_cast<std::size_t>(std::max<GLint>(arraySize, 1));
        if (arraySize == 0 && values.size() == 1 && comps > 1) values.resize(comps, values[0]);
        if (values.size() != want) return false;
        GLShaderDeclaration leaf;
        leaf.name = prefix;
        leaf.type = basic->type;
        leaf.isArray = arraySize > 0;
        leaf.arraySize = std::max<GLint>(arraySize, 1);
        storeDefaultValues(basic->type, values, leaf);
        leaves.push_back(std::move(leaf));
        return true;
    }
    std::size_t argsBegin = 0, argsEnd = 0;
    if (!aggregateArgsRange(tokens, begin, end, argsBegin, argsEnd)) return false;
    const auto args = splitTopLevelArgs(tokens, argsBegin, argsEnd);
    if (arraySize > 0) {   // an array of structs: one aggregate per element
        if (args.size() != static_cast<std::size_t>(arraySize)) return false;
        for (std::size_t k = 0; k < args.size(); ++k) {
            if (!flattenTypedInitializer(structs, typeToken, 0, prefix + "[" + std::to_string(k) + "]",
                                         tokens, args[k].first, args[k].second, leaves)) {
                return false;
            }
        }
        return true;
    }
    const auto& members = structIt->second;
    if (args.size() != members.size()) return false;
    for (std::size_t m = 0; m < members.size(); ++m) {
        if (!flattenTypedInitializer(structs, members[m].typeToken, members[m].arraySize,
                                     prefix + "." + members[m].name, tokens,
                                     args[m].first, args[m].second, leaves)) {
            return false;
        }
    }
    return true;
}

// The sampler and image leaves of a value of structure type `typeToken`
// named `prefix`: one entry per leaf that is not itself an array, its name
// the way reflection names it. `samplerLayout` / `imageLayout` are the
// bindless layouts (GLShaderDeclaration::bindlessLayout) in force at the
// declaration. Stops past 4096 leaves.
void appendStructOpaqueLeaves(const StructTable& structs, const std::string& typeToken,
                              const std::string& prefix, std::uint8_t samplerLayout,
                              std::uint8_t imageLayout, int depth,
                              std::vector<GLShaderDeclaration>& out) {
    const auto structIt = structs.find(typeToken);
    if (structIt == structs.end() || depth > 8) {
        return;
    }
    for (const StructMemberDecl& m : structIt->second) {
        if (out.size() >= 4096) {
            return;
        }
        const std::string path = prefix + "." + m.name;
        if (structs.count(m.typeToken) != 0) {
            if (m.arraySize > 0) {
                for (GLint k = 0; k < m.arraySize; ++k) {
                    appendStructOpaqueLeaves(structs, m.typeToken, path + "[" + std::to_string(k) + "]",
                                             samplerLayout, imageLayout, depth + 1, out);
                }
            } else {
                appendStructOpaqueLeaves(structs, m.typeToken, path, samplerLayout, imageLayout, depth + 1, out);
            }
            continue;
        }
        const TypeEntry* basic = lookupType(m.typeToken);
        if (basic == nullptr || m.arraySize > 0) {
            continue;
        }
        const std::string keyword = basic->keyword != nullptr ? basic->keyword : "";
        const bool isSampler = keyword.rfind("sampler", 0) == 0 || keyword.rfind("isampler", 0) == 0 ||
                               keyword.rfind("usampler", 0) == 0;
        const bool isImage = keyword.rfind("image", 0) == 0 || keyword.rfind("iimage", 0) == 0 ||
                             keyword.rfind("uimage", 0) == 0;
        if (!isSampler && !isImage) {
            continue;
        }
        GLShaderDeclaration leaf;
        leaf.name = path;
        leaf.type = basic->type;
        leaf.bindlessLayout = isSampler ? samplerLayout : imageLayout;
        out.push_back(std::move(leaf));
    }
}

// After layout/qualifiers stripped, the remaining tokens are
// [qualifier] [precision] <type> <name> [[ <size> ]] [ = <initializer> ]
bool parseDeclTail(std::vector<std::string>& tokens, GLShaderDeclaration& out) {
    // Drop common precision qualifiers if present.
    while (!tokens.empty() && (tokens.front() == "highp" || tokens.front() == "mediump" || tokens.front() == "lowp")) {
        tokens.erase(tokens.begin());
    }
    // GL 4.6 §4.3 interpolation qualifiers that may precede the type
    // on `in` / `out` declarations: `flat`, `noperspective`, `smooth`,
    // `centroid`, `sample`, `invariant`, `patch`. Drop any that appear
    // before the type keyword so `flat int outFoo;` still parses.
    // CTS `texture_buffer.texture_buffer_texture_buffer_range` declares
    // `out flat int outTextureSize;` and was silently dropped without
    // this; the TF varying scan then rejected the program.
    while (!tokens.empty() &&
           (tokens.front() == "flat" || tokens.front() == "noperspective" ||
            tokens.front() == "smooth" || tokens.front() == "centroid" ||
            tokens.front() == "sample" || tokens.front() == "invariant" ||
            tokens.front() == "patch" ||
            tokens.front() == "readonly" || tokens.front() == "writeonly" ||
            tokens.front() == "coherent" || tokens.front() == "volatile" ||
            tokens.front() == "restrict")) {
        tokens.erase(tokens.begin());
    }
    if (tokens.size() < 2) {
        return false;
    }
    const TypeEntry* entry = lookupType(tokens[0]);
    if (entry == nullptr) {
        return false;
    }
    out.type = entry->type;
    out.arraySize = 1;
    out.isArray = false;
    out.arrayDimensions.clear();
    std::size_t nameIdx = 1;
    // GLSL 4.60 §4.1.9: the array size may sit on the TYPE rather than on
    // the name — `vec4[2][31] v;` declares the same thing as
    // `vec4 v[2][31];`. Both forms may carry MORE THAN ONE dimension when
    // GL_ARB_arrays_of_arrays is in play.  This loop used to run once: it
    // consumed `[2]`, then took the NEXT token — the literal `[` of `[31]` —
    // as the variable name, stripped it to the empty string, and returned
    // false, so the whole declaration was dropped.  piglit
    // ext_transform_feedback-max-varyings@max-varying-arrays-of-arrays
    // declares exactly `varying vec4[2][15] v;`, so `v` never reached
    // declaredOutputs and glTransformFeedbackVaryings("v[0][0]") failed to
    // link with "is not an output of the last vertex-processing stage".
    // arraySize keeps its GL meaning — the OUTERMOST dimension, matching
    // what the postfix form already recorded — while arrayDimensions carries
    // the full outer-to-inner shape.
    while (nameIdx < tokens.size() && tokens[nameIdx] == "[") {
        std::size_t closeBracket = nameIdx;
        GLint arraySize = 0;
        if (!parseArraySuffix(tokens, nameIdx, closeBracket, arraySize)) {
            return false;
        }
        if (out.arrayDimensions.empty()) {
            out.arraySize = arraySize;
        }
        out.isArray = true;
        out.arrayDimensions.push_back(arraySize);
        nameIdx = closeBracket + 1;
    }
    if (nameIdx >= tokens.size()) {
        return false;
    }
    out.name = tokens[nameIdx];
    // Strip trailing `[N]` baked into the name token (rare) or the next tokens.
    // `postNameIdx` is the first token after the name (and its optional [N]
    // suffix) — the default-initializer scan below picks up from here.
    std::size_t postNameIdx = nameIdx + 1;
    auto bracket = out.name.find('[');
    if (bracket != std::string::npos) {
        const auto end = out.name.find(']', bracket);
        if (end != std::string::npos) {
            const std::string sizeText = out.name.substr(bracket + 1, end - bracket - 1);
            if (!sizeText.empty()) {
                out.arraySize = static_cast<GLint>(std::strtol(sizeText.c_str(), nullptr, 10));
            }
        }
        out.name.erase(bracket);
        out.isArray = true;
        out.arrayDimensions.push_back(out.arraySize);
    } else if (postNameIdx < tokens.size() && tokens[postNameIdx] == "[") {
        // GL 4.6 §4.3: `T name [N]` is a sized array; `T name []`
        // is an unsized array (arraySize stays 0, allowed for
        // SSBO trailing members and runtime-sized arrays). The
        // distinction lets the atomic_uint rejection at link/
        // compile time fire on `atomic_uint ac[];`.
        const bool hadArrayBeforeName = out.isArray;
        bool sawPostNameArray = false;
        while (postNameIdx < tokens.size() && tokens[postNameIdx] == "[") {
            std::size_t closeBracket = postNameIdx;
            GLint suffixArraySize = 0;
            if (!parseArraySuffix(tokens, postNameIdx, closeBracket, suffixArraySize)) {
                return false;
            }
            if (!sawPostNameArray && !hadArrayBeforeName) {
                out.arraySize = suffixArraySize;
            }
            out.arrayDimensions.push_back(suffixArraySize);
            out.isArray = true;
            sawPostNameArray = true;
            postNameIdx = closeBracket + 1;
        }
    }
    if (out.name.empty()) {
        return false;
    }
    // Phase 8X Group 4d follow-up¹⁵ — scan for `= <initializer>` after the
    // name/array-suffix. Scalar/vector uniforms and flat numeric array
    // constructors receive defaults; unsupported forms silently zero-seed.
    if (postNameIdx < tokens.size() && tokens[postNameIdx] == "=") {
        parseDefaultInitializer(tokens, postNameIdx + 1, *entry, out);
    }
    return true;
}

// Inputs and outputs of a structure type, and the members of input and output
// blocks that carry a location. GL 4.6 core section 7.3.1.1 lists a structure
// as one resource per member, "name.member", an array of structures or of
// arrays as one set of resources per element, "name[i]...", and an array of a
// basic type as one resource, "name[0]"; a member of a block is listed under
// the block's name, "Block.member", when the block has an instance name, under
// its own name when it has none, and without an instance index for an array
// of blocks. Locations follow GLSL 4.60 section 4.4.1: the members of a
// structure take consecutive locations from the one the variable is given; the
// members of a block take consecutive locations from the block's, and a member
// with its own location qualifier starts a new run.
constexpr int kMaxInterfaceDepth = 16;
constexpr std::size_t kMaxInterfaceLeaves = 1024;
constexpr GLint kMaxInterfaceLocations = 0xffff;

// The locations one element of a basic type takes as an input or output of a
// stage other than a vertex shader input: one for a scalar or vector, two for a
// three- or four-component vector of 64-bit components (the front end counts
// 64-bit integer vectors as it counts double ones), and for an n-column matrix
// as many as an n-element array of its column vectors.
GLint interfaceLocationsOfType(GLenum type) {
    GLint columns = 0;
    GLint rows = 0;
    if (matrixShape(type, columns, rows)) {
        const bool doubleColumns =
            type == GL_DOUBLE_MAT2 || type == GL_DOUBLE_MAT3 || type == GL_DOUBLE_MAT4 ||
            type == GL_DOUBLE_MAT2x3 || type == GL_DOUBLE_MAT2x4 || type == GL_DOUBLE_MAT3x2 ||
            type == GL_DOUBLE_MAT3x4 || type == GL_DOUBLE_MAT4x2 || type == GL_DOUBLE_MAT4x3;
        return columns * ((doubleColumns && rows > 2) ? 2 : 1);
    }
    switch (type) {
        case GL_DOUBLE_VEC3:
        case GL_DOUBLE_VEC4:
        case GL_INT64_VEC3_ARB:
        case GL_INT64_VEC4_ARB:
        case GL_UNSIGNED_INT64_VEC3_ARB:
        case GL_UNSIGNED_INT64_VEC4_ARB:
            return 2;
        default:
            return 1;
    }
}

// The length an array dimension `[ ... ]` (tokens open..close) gives, read as
// an integral constant expression; 0 for an unsized dimension or one the scan
// cannot evaluate.
GLint interfaceArrayLength(const std::vector<std::string>& tokens, std::size_t open,
                           std::size_t close, const ConstantInitializers* constants) {
    std::string text;
    for (std::size_t i = open + 1; i < close; ++i) {
        text += tokens[i];
        text += ' ';
    }
    std::int64_t value = 0;
    LayoutValueParser parser(text, constants, 0);
    if (text.empty() || !parser.parse(value) || value <= 0 || value > kMaxInterfaceLocations) {
        return 0;
    }
    return static_cast<GLint>(value);
}

struct InterfaceDeclarator {
    std::string name;
    std::vector<GLint> dims;  // outermost first; 0 = unsized
};

// `name [N]... (, name [N]...)*` from tokens[begin]; `typeDims`, an array size
// written on the type, follow each declarator's own dimensions.
std::vector<InterfaceDeclarator> parseInterfaceDeclarators(
    const std::vector<std::string>& tokens, std::size_t begin,
    const std::vector<GLint>& typeDims, const ConstantInitializers* constants) {
    std::vector<InterfaceDeclarator> declarators;
    std::size_t i = begin;
    while (i < tokens.size()) {
        const std::string& word = tokens[i];
        if (!(std::isalpha(static_cast<unsigned char>(word[0])) || word[0] == '_')) {
            break;
        }
        InterfaceDeclarator declarator;
        declarator.name = word;
        ++i;
        while (i < tokens.size() && tokens[i] == "[") {
            std::size_t close = i;
            if (!findMatchingToken(tokens, i, "[", "]", tokens.size(), close)) {
                return declarators;
            }
            declarator.dims.push_back(interfaceArrayLength(tokens, i, close, constants));
            i = close + 1;
        }
        declarator.dims.insert(declarator.dims.end(), typeDims.begin(), typeDims.end());
        declarators.push_back(std::move(declarator));
        if (i < tokens.size() && tokens[i] == ",") {
            ++i;
            continue;
        }
        break;
    }
    return declarators;
}

// The array sizes written on a type (`vec4[2] v`), from tokens[next].
std::vector<GLint> parseInterfaceTypeDims(const std::vector<std::string>& tokens,
                                          std::size_t& next,
                                          const ConstantInitializers* constants) {
    std::vector<GLint> dims;
    while (next < tokens.size() && tokens[next] == "[") {
        std::size_t close = next;
        if (!findMatchingToken(tokens, next, "[", "]", tokens.size(), close)) {
            break;
        }
        dims.push_back(interfaceArrayLength(tokens, next, close, constants));
        next = close + 1;
    }
    return dims;
}

struct InterfaceQualifiers {
    std::string storage;  // "in" or "out"; empty when neither was read
    GLint location = -1;
    GLint component = -1;
    bool patch = false;
};

// Takes the layout, storage, auxiliary, interpolation and precision
// qualifiers off the front of `tokens`, stopping at the first other token.
InterfaceQualifiers takeInterfaceQualifiers(std::vector<std::string>& tokens,
                                            const ConstantInitializers* constants) {
    InterfaceQualifiers qualifiers;
    while (!tokens.empty()) {
        const std::string front = tokens.front();
        if (front == "layout") {
            const std::size_t before = tokens.size();
            const LayoutQualifiers layout = extractLayoutQualifiers(tokens, constants);
            if (layout.location >= 0) qualifiers.location = layout.location;
            if (layout.component >= 0) qualifiers.component = layout.component;
            if (tokens.size() >= before) break;
            continue;
        }
        if (front == "in" || front == "out") {
            qualifiers.storage = front;
        } else if (front == "patch") {
            qualifiers.patch = true;
        } else if (!(front == "flat" || front == "smooth" || front == "noperspective" ||
                     front == "centroid" || front == "sample" || front == "invariant" ||
                     front == "precise" || front == "highp" || front == "mediump" ||
                     front == "lowp")) {
            break;
        }
        tokens.erase(tokens.begin());
    }
    return qualifiers;
}

// The structures of the shader, each member with all of its dimensions.
struct InterfaceStructMember {
    std::string typeToken;
    InterfaceDeclarator declarator;
};
using InterfaceStructTable =
    std::unordered_map<std::string, std::vector<InterfaceStructMember>>;

std::vector<InterfaceStructMember> parseInterfaceStructBody(
    const std::string& body, const ConstantInitializers* constants) {
    std::vector<InterfaceStructMember> members;
    std::size_t start = 0;
    while (start < body.size()) {
        std::size_t semi = body.find(';', start);
        if (semi == std::string::npos) {
            semi = body.size();
        }
        std::vector<std::string> tokens =
            tokenize(std::string_view(body).substr(start, semi - start));
        start = semi + 1;
        takeInterfaceQualifiers(tokens, constants);
        if (tokens.empty()) {
            continue;
        }
        std::size_t next = 1;
        const std::vector<GLint> typeDims = parseInterfaceTypeDims(tokens, next, constants);
        for (InterfaceDeclarator& declarator :
             parseInterfaceDeclarators(tokens, next, typeDims, constants)) {
            members.push_back({tokens[0], std::move(declarator)});
        }
    }
    return members;
}

// True when every type a value of `typeToken` is built from is one the scan
// reads; a declaration with any other type is not listed, since the names and
// locations of what follows it would not be known either.
bool interfaceTypeKnown(const InterfaceStructTable& structs, const std::string& typeToken,
                        int depth) {
    if (lookupType(typeToken) != nullptr) {
        return true;
    }
    const auto structIt = structs.find(typeToken);
    if (structIt == structs.end() || structIt->second.empty() || depth > kMaxInterfaceDepth) {
        return false;
    }
    for (const auto& member : structIt->second) {
        if (!interfaceTypeKnown(structs, member.typeToken, depth + 1)) {
            return false;
        }
    }
    return true;
}

// The locations a value of `typeToken` with the array dimensions dims[first..]
// takes. An unsized dimension counts as one element.
GLint interfaceLocationsOf(const InterfaceStructTable& structs, const std::string& typeToken,
                           const std::vector<GLint>& dims, std::size_t first, int depth) {
    std::int64_t elements = 1;
    for (std::size_t d = first; d < dims.size(); ++d) {
        elements = std::min<std::int64_t>(elements * std::max<GLint>(dims[d], 1),
                                          kMaxInterfaceLocations);
    }
    std::int64_t perElement = 0;
    const auto structIt = structs.find(typeToken);
    if (structIt == structs.end()) {
        const TypeEntry* basic = lookupType(typeToken);
        perElement = basic != nullptr ? interfaceLocationsOfType(basic->type) : 0;
    } else if (depth <= kMaxInterfaceDepth) {
        for (const auto& member : structIt->second) {
            perElement = std::min<std::int64_t>(
                perElement + interfaceLocationsOf(structs, member.typeToken,
                                                  member.declarator.dims, 0, depth + 1),
                kMaxInterfaceLocations);
        }
    }
    return static_cast<GLint>(std::min<std::int64_t>(elements * perElement, kMaxInterfaceLocations));
}

// Appends the resources of a value of `typeToken` with the array dimensions
// dims[first..], named `name`, whose first location is `location` (-1: none).
// `model` carries what every resource of the declaration shares.
void appendInterfaceLeaves(const InterfaceStructTable& structs, const std::string& typeToken,
                           const std::vector<GLint>& dims, std::size_t first,
                           const std::string& name, GLint location,
                           const GLShaderDeclaration& model, int depth,
                           std::vector<GLShaderDeclaration>& leaves) {
    if (depth > kMaxInterfaceDepth || leaves.size() >= kMaxInterfaceLeaves) {
        return;
    }
    const auto structIt = structs.find(typeToken);
    const TypeEntry* basic = structIt == structs.end() ? lookupType(typeToken) : nullptr;
    if (structIt == structs.end() && basic == nullptr) {
        return;
    }
    const std::size_t remaining = dims.size() > first ? dims.size() - first : 0;
    if (basic != nullptr && remaining <= 1) {
        GLShaderDeclaration leaf = model;
        leaf.name = remaining == 1 ? name + "[0]" : name;
        leaf.type = basic->type;
        leaf.isArray = remaining == 1;
        leaf.arraySize = remaining == 1 ? std::max<GLint>(dims[first], 1) : 1;
        leaf.arrayDimensions.clear();
        if (remaining == 1) {
            leaf.arrayDimensions.push_back(dims[first]);
        }
        leaf.explicitLocation = location;
        leaves.push_back(std::move(leaf));
        return;
    }
    if (remaining > 0) {
        const GLint stride = interfaceLocationsOf(structs, typeToken, dims, first + 1, depth);
        const GLint length = std::min<GLint>(std::max<GLint>(dims[first], 1),
                                             static_cast<GLint>(kMaxInterfaceLeaves));
        for (GLint i = 0; i < length && leaves.size() < kMaxInterfaceLeaves; ++i) {
            appendInterfaceLeaves(structs, typeToken, dims, first + 1,
                                  name + "[" + std::to_string(i) + "]",
                                  location >= 0 ? location + i * stride : -1, model,
                                  depth + 1, leaves);
        }
        return;
    }
    GLint memberLocation = location;
    for (const auto& member : structIt->second) {
        appendInterfaceLeaves(structs, member.typeToken, member.declarator.dims, 0,
                              name + "." + member.declarator.name, memberLocation, model,
                              depth + 1, leaves);
        if (memberLocation >= 0) {
            memberLocation += interfaceLocationsOf(structs, member.typeToken,
                                                   member.declarator.dims, 0, depth + 1);
        }
    }
}

// An input or output declared with a structure type: one set of resources per
// declarator; a location qualifier names the first declarator. The outermost
// dimension of a per-vertex input (tessellation and geometry stages) or of a
// tessellation control output indexes vertices, which all use the declared
// locations; it is listed with each element of a declared size, and with its
// first element when the size is implicit.
void appendInterfaceStructVariables(const InterfaceStructTable& structs, GLenum stage,
                                    const InterfaceQualifiers& qualifiers,
                                    const std::string& structName,
                                    const std::vector<InterfaceDeclarator>& declarators,
                                    std::vector<GLShaderDeclaration>& leaves) {
    if (!interfaceTypeKnown(structs, structName, 0)) {
        return;
    }
    const bool input = qualifiers.storage == "in";
    const bool perVertex = !qualifiers.patch &&
        (input ? (stage == GL_TESS_CONTROL_SHADER || stage == GL_TESS_EVALUATION_SHADER ||
                  stage == GL_GEOMETRY_SHADER)
               : stage == GL_TESS_CONTROL_SHADER);
    GLShaderDeclaration model;
    model.perPatch = qualifiers.patch;
    GLint location = qualifiers.location;
    for (const InterfaceDeclarator& declarator : declarators) {
        if (perVertex && !declarator.dims.empty()) {
            const GLint vertices = std::min<GLint>(std::max<GLint>(declarator.dims[0], 1),
                                                   static_cast<GLint>(kMaxInterfaceLeaves));
            for (GLint v = 0; v < vertices && leaves.size() < kMaxInterfaceLeaves; ++v) {
                appendInterfaceLeaves(structs, structName, declarator.dims, 1,
                                      declarator.name + "[" + std::to_string(v) + "]",
                                      location, model, 0, leaves);
            }
        } else {
            appendInterfaceLeaves(structs, structName, declarator.dims, 0, declarator.name,
                                  location, model, 0, leaves);
        }
        location = -1;
    }
}

// The members of an input or output block that carries a location qualifier,
// on the block or on its members. A member's location is its own qualifier's,
// else the one after the previous member's locations, else the block's.
void appendInterfaceBlock(const InterfaceStructTable& structs,
                          const InterfaceQualifiers& qualifiers,
                          const std::string& blockName, const std::string& body,
                          bool hasInstance, const ConstantInitializers* constants,
                          std::vector<GLShaderDeclaration>& leaves) {
    struct Member {
        std::string typeToken;
        InterfaceDeclarator declarator;
        GLint location = -1;
        GLint component = -1;
    };
    std::vector<Member> members;
    std::size_t start = 0;
    while (start < body.size()) {
        std::size_t semi = body.find(';', start);
        if (semi == std::string::npos) {
            semi = body.size();
        }
        std::vector<std::string> tokens =
            tokenize(std::string_view(body).substr(start, semi - start));
        start = semi + 1;
        const InterfaceQualifiers memberQualifiers = takeInterfaceQualifiers(tokens, constants);
        if (tokens.empty()) {
            continue;
        }
        if (!interfaceTypeKnown(structs, tokens[0], 0)) {
            return;
        }
        std::size_t next = 1;
        const std::vector<GLint> typeDims = parseInterfaceTypeDims(tokens, next, constants);
        bool first = true;
        for (InterfaceDeclarator& declarator :
             parseInterfaceDeclarators(tokens, next, typeDims, constants)) {
            Member member;
            member.typeToken = tokens[0];
            member.declarator = std::move(declarator);
            // A location or component qualifier names the first declarator;
            // the ones after it follow it as members declared on their own.
            member.location = first ? memberQualifiers.location : -1;
            member.component = first ? memberQualifiers.component : -1;
            first = false;
            members.push_back(std::move(member));
        }
    }
    const bool located = qualifiers.location >= 0 ||
        std::any_of(members.begin(), members.end(),
                    [](const Member& member) { return member.location >= 0; });
    if (!located) {
        return;
    }
    GLint next = qualifiers.location;
    for (const Member& member : members) {
        const GLint location = member.location >= 0 ? member.location : next;
        GLShaderDeclaration model;
        model.interfaceBlockName = blockName;
        model.perPatch = qualifiers.patch;
        model.explicitComponent = member.component;
        appendInterfaceLeaves(structs, member.typeToken, member.declarator.dims, 0,
                              (hasInstance ? blockName + "." : std::string()) +
                                  member.declarator.name,
                              location, model, 0, leaves);
        next = location >= 0
            ? location + interfaceLocationsOf(structs, member.typeToken,
                                              member.declarator.dims, 0, 0)
            : -1;
    }
}

}  // namespace

GLSLReflectionResult reflectGLSL(std::string_view source, GLenum stage) {
    GLSLReflectionResult result;
    std::string spliced = spliceLineContinuations(source);
    // An atomic-counter source is reflected from its preprocessed text: a
    // counter named through a token-pasting macro, or bound through a macro
    // that is redefined between declarations, only resolves the way the
    // compiler resolves it. The raw text stays the fallback when the
    // preprocessor rejects the source.
    if (spliced.find("atomic_uint") != std::string::npos &&
        spliced.find("#define") != std::string::npos) {
        std::string expanded = preprocessSourceForLayoutScan(spliced);
        if (!expanded.empty()) {
            spliced = std::move(expanded);
        }
    }
    std::string cleaned = stripComments(spliced);
    // First pass: capture `#define NAME INTEGER_LITERAL[u]` so we can
    // substitute NAME into the rest of the source before dropping
    // preprocessor lines. CTS `limits.max_uniform_components` builds
    // the GS via string concatenation:
    //   "${VERSION}...#define NUMBER_OF_UNIFORMS "  (preamble)
    // + "256u"                                       (runtime value)
    // + "uniform ivec4 uni_array[NUMBER_OF_UNIFORMS];"  (body)
    // Our old scanner dropped the `#define` unconditionally and left
    // `uni_array[NUMBER_OF_UNIFORMS]` unsubstituted, so
    // `parseDeclTail` read arraySize as 1 (strtol("NUMBER_OF_UNIFORMS")
    // = 0 → max(0, 1)). Then `glUniform4iv(loc, 256, data)` clamped
    // effCount to remaining = ref.arraySize = 1 and stored only 4
    // ints instead of 1024. Capture macros first, then substitute.
    std::unordered_map<std::string, std::string> defines;
    {
        std::size_t i = 0;
        while (i < cleaned.size()) {
            if (cleaned[i] == '#') {
                // Skip any whitespace between '#' and the directive name.
                std::size_t hashEnd = i + 1;
                while (hashEnd < cleaned.size() &&
                       (cleaned[hashEnd] == ' ' || cleaned[hashEnd] == '\t')) {
                    ++hashEnd;
                }
                const bool isDefine = (hashEnd + 7 <= cleaned.size() &&
                                       cleaned.compare(hashEnd, 7, "define ") == 0);
                if (isDefine) {
                    // Parse `#define NAME VALUE` on this line. Accept
                    // only identifier + integer-literal (optionally with
                    // trailing 'u' for unsigned). Reject function-like
                    // macros (` NAME(`) and multi-token values.
                    std::size_t p = hashEnd + 7;
                    while (p < cleaned.size() && (cleaned[p] == ' ' || cleaned[p] == '\t')) ++p;
                    std::size_t nameStart = p;
                    while (p < cleaned.size() &&
                           ((cleaned[p] >= 'A' && cleaned[p] <= 'Z') ||
                            (cleaned[p] >= 'a' && cleaned[p] <= 'z') ||
                            (cleaned[p] >= '0' && cleaned[p] <= '9') ||
                            cleaned[p] == '_')) ++p;
                    const std::string name = cleaned.substr(nameStart, p - nameStart);
                    if (p < cleaned.size() && cleaned[p] == '(') {
                        // Function-like macro — skip.
                    } else if (!name.empty()) {
                        while (p < cleaned.size() && (cleaned[p] == ' ' || cleaned[p] == '\t')) ++p;
                        std::size_t valStart = p;
                        while (p < cleaned.size() && cleaned[p] != '\n') ++p;
                        std::string value(cleaned.data() + valStart, p - valStart);
                        // Strip trailing whitespace.
                        while (!value.empty() &&
                               (value.back() == ' ' || value.back() == '\t' || value.back() == '\r')) {
                            value.pop_back();
                        }
                        // Strip trailing 'u'/'U' suffix on integer literals.
                        if (!value.empty() && (value.back() == 'u' || value.back() == 'U')) {
                            value.pop_back();
                        }
                        // Accept a single numeric literal (integer, float,
                        // hexadecimal, with its suffix); other macro shapes
                        // (expressions, strings) are not substituted.
                        bool allDigit = !value.empty();
                        for (char c : value) {
                            if (!(c >= '0' && c <= '9')) { allDigit = false; break; }
                        }
                        double numeric = 0.0;
                        if (allDigit || parseNumericDefaultLiteral(value, numeric)) {
                            defines[name] = value;
                        }
                    }
                }
                while (i < cleaned.size() && cleaned[i] != '\n') ++i;
            } else {
                ++i;
            }
        }
    }
    // Substitute macros. Walk the cleaned source, replace identifiers
    // that match a define with the value. Bounded to identifier-boundary
    // tokens so we don't accidentally rewrite a partial match inside a
    // longer name.
    if (!defines.empty()) {
        std::string rewritten;
        rewritten.reserve(cleaned.size());
        std::size_t i = 0;
        auto isIdStart = [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        };
        auto isIdCont = [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '_';
        };
        while (i < cleaned.size()) {
            if (isIdStart(cleaned[i])) {
                std::size_t start = i;
                while (i < cleaned.size() && isIdCont(cleaned[i])) ++i;
                std::string tok(cleaned.data() + start, i - start);
                auto it = defines.find(tok);
                if (it != defines.end()) {
                    rewritten += it->second;
                } else {
                    rewritten += tok;
                }
            } else {
                rewritten.push_back(cleaned[i++]);
            }
        }
        cleaned = std::move(rewritten);
    }
    // Drop preprocessor lines we don't act on.
    {
        std::string filtered;
        filtered.reserve(cleaned.size());
        std::size_t i = 0;
        while (i < cleaned.size()) {
            if (cleaned[i] == '#') {
                while (i < cleaned.size() && cleaned[i] != '\n') {
                    ++i;
                }
            } else {
                filtered.push_back(cleaned[i++]);
            }
        }
        cleaned = std::move(filtered);
    }

    std::size_t braceDepth = 0;
    std::size_t initializerBraceDepth = 0;
    StructTable structDefs;
    // The same structures, read with every dimension of their members, for
    // the inputs and outputs declared with them.
    InterfaceStructTable interfaceStructs;
    std::string capturingStructName;   // set while inside a global `struct Name { ... }` body
    std::string capturedStructBody;
    std::size_t parenDepth = 0;
    std::string statement;
    // GLSL 4.60 §4.3.3: a `const` global is a constant expression and may initialise a
    // uniform (`const uint c = uint(39); uniform uint u = c;`). The literal parser below
    // reads only numbers and constructors, so each global constant's initialiser tokens are
    // recorded here and spliced in place of the name wherever a later `uniform` (or `const`)
    // initialiser refers to it. piglit uniform-initializer *-from-const (glsl-1.20/1.30).
    std::unordered_map<std::string, std::vector<std::string>> constInitializers;
    auto statementLooksLikeUniformInitializer = [](const std::string& text) {
        if (text.find('=') == std::string::npos) {
            return false;
        }
        constexpr const char* kUniform = "uniform";
        std::size_t pos = 0;
        while ((pos = text.find(kUniform, pos)) != std::string::npos) {
            const bool leftOk = (pos == 0) ||
                !(std::isalnum(static_cast<unsigned char>(text[pos - 1])) ||
                  text[pos - 1] == '_');
            const std::size_t end = pos + 7;
            const bool rightOk = (end >= text.size()) ||
                !(std::isalnum(static_cast<unsigned char>(text[end])) ||
                  text[end] == '_');
            if (leftOk && rightOk) {
                return true;
            }
            pos = end;
        }
        return false;
    };
    // GL_ARB_bindless_texture section 4.4.6 as it edits GLSL: `layout
    // (bindless_sampler) uniform;` (and the three other identifiers) at
    // global scope sets the default of the sampler (resp. image) uniforms
    // declared after it; 0 while none was declared.
    std::uint8_t bindlessSamplerDefault = 0;
    std::uint8_t bindlessImageDefault = 0;
    auto processStatement = [&](std::string raw) {
        std::vector<std::string> tokens = tokenize(raw);
        if (tokens.empty()) {
            return;
        }
        // Splice recorded `const` initialisers into this statement's own initialiser: the
        // tokens after the first `=` at parenthesis depth 0 (a `layout(location = N)` `=`
        // sits inside parentheses and is left alone). Only `uniform` and `const`
        // declarations carry initialisers the scanner reads.
        if (!constInitializers.empty() &&
            (std::find(tokens.begin(), tokens.end(), "uniform") != tokens.end() ||
             tokens.front() == "const")) {
            std::size_t depth = 0;
            std::size_t eq = tokens.size();
            for (std::size_t i = 0; i < tokens.size(); ++i) {
                if (tokens[i] == "(" || tokens[i] == "[") {
                    ++depth;
                } else if (tokens[i] == ")" || tokens[i] == "]") {
                    if (depth > 0) --depth;
                } else if (tokens[i] == "=" && depth == 0) {
                    eq = i;
                    break;
                }
            }
            if (eq < tokens.size()) {
                std::vector<std::string> spliced(tokens.begin(), tokens.begin() + eq + 1);
                for (std::size_t i = eq + 1; i < tokens.size(); ++i) {
                    const auto found = constInitializers.find(tokens[i]);
                    if (found != constInitializers.end()) {
                        spliced.insert(spliced.end(), found->second.begin(), found->second.end());
                    } else {
                        spliced.push_back(tokens[i]);
                    }
                }
                tokens = std::move(spliced);
            }
        }
        // Record a global `const [precision] <type> [dims] <name> [dims] = <initializer>`
        // (first declarator only; the range ends at a top-level comma). The statement is
        // not a declaration the scanner reports, so it returns here as it always has.
        if (tokens.front() == "const") {
            std::size_t i = 1;
            while (i < tokens.size() && (tokens[i] == "highp" || tokens[i] == "mediump" ||
                                         tokens[i] == "lowp" || tokens[i] == "precise")) {
                ++i;
            }
            if (i < tokens.size() && lookupType(tokens[i]) != nullptr) {
                ++i;
                auto skipDims = [&]() {
                    while (i < tokens.size() && tokens[i] == "[") {
                        while (i < tokens.size() && tokens[i] != "]") ++i;
                        if (i < tokens.size()) ++i;
                    }
                };
                skipDims();
                if (i < tokens.size()) {
                    std::string constName = tokens[i++];
                    const auto bracket = constName.find('[');
                    if (bracket != std::string::npos) {
                        constName.erase(bracket);
                    }
                    skipDims();
                    if (!constName.empty() && i + 1 < tokens.size() && tokens[i] == "=") {
                        std::size_t depth = 0;
                        std::size_t end = i + 1;
                        for (; end < tokens.size(); ++end) {
                            if (tokens[end] == "(" || tokens[end] == "[") {
                                ++depth;
                            } else if (tokens[end] == ")" || tokens[end] == "]") {
                                if (depth > 0) --depth;
                            } else if (tokens[end] == "," && depth == 0) {
                                break;
                            }
                        }
                        constInitializers[constName] =
                            std::vector<std::string>(tokens.begin() + i + 1, tokens.begin() + end);
                    }
                }
            }
            return;
        }
        // Merge a per-layout-block result into the accumulator. Later
        // blocks override earlier ones per GLSL 4.2 §4.4 ("multiple
        // layout-qualifier-id forms of a uniform... are allowed; any
        // such repeated or redundant qualifier is taken as the last
        // one"). Unspecified fields on the new block leave the
        // accumulator intact so a series of single-value qualifiers
        // composes correctly. CTS
        // `shading_language_420pack.qualifier_override_layout`
        // declares `in layout(location = 3) layout(location = 2) vec4
        // in_vs_test` and expects location = 2.
        auto mergeLayout = [](LayoutQualifiers& acc, const LayoutQualifiers& q) {
            if (q.location >= 0)     acc.location = q.location;
            if (q.binding  >= 0)     acc.binding  = q.binding;
            if (q.index    >= 0)     acc.index    = q.index;
            if (q.offset   >= 0)     acc.offset   = q.offset;
            if (q.stream   >= 0)     acc.stream   = q.stream;
            if (q.component >= 0)    acc.component = q.component;
            if (q.imageFormat != 0)  acc.imageFormat = q.imageFormat;
            if (q.bindlessSampler != 0) acc.bindlessSampler = q.bindlessSampler;
            if (q.bindlessImage != 0) acc.bindlessImage = q.bindlessImage;
        };
        LayoutQualifiers layoutQ;
        // Parse all LEADING layout blocks (before any in/out/uniform).
        // Guard against infinite loops when extractLayoutQualifiers
        // early-returns without erasing the "layout" token (e.g. a
        // malformed `layout` statement without a following `(`, as
        // emitted by CTS CommonBug_ReservedNames when the reserved
        // word IS "layout"). Without the size-decrease guard the
        // outer processStatement would hang on such shaders and burn
        // 100% CPU in string-compare loops — reflectGLSL CPU time
        // grows without bound for a single malformed shader.
        while (!tokens.empty() && tokens.front() == "layout") {
            const std::size_t before = tokens.size();
            LayoutQualifiers one = extractLayoutQualifiers(tokens, &constInitializers);
            mergeLayout(layoutQ, one);
            if (tokens.size() >= before) break;
        }
        if (tokens.empty()) {
            return;
        }
        // Drop additional qualifiers like `flat`, `smooth`, `centroid`, `noperspective`,
        // `invariant`, `precise`, `highp`/`mediump`/`lowp` (precision), and the
        // GL 4.2+ image-memory qualifiers `readonly`/`writeonly`/`coherent`/
        // `volatile`/`restrict`. Without the image-memory list, a declaration
        // like `writeonly uniform image2D uni_image;` leaves `writeonly` at
        // tokens[0] — the subsequent `uniform` check fails and the scanner
        // silently drops the image uniform, making glGetUniformLocation
        // return -1 (CTS shading_language_420pack sees "Uniform not available").
        //
        // Also handle interleaved `layout(...)` blocks between the storage
        // keyword and subsequent qualifiers: `in layout(location = 2)
        // smooth vec4 x` is legal and stores location = 2.
        // The qualifiers the link compares across stages are kept while
        // the rest are dropped.
        bool sawInvariant = false;
        bool sawCentroid = false;
        bool sawSample = false;
        bool sawPatch = false;
        auto dropAuxQualifiers = [&]() {
            while (!tokens.empty() && (tokens.front() == "flat" || tokens.front() == "smooth" ||
                                       tokens.front() == "centroid" || tokens.front() == "noperspective" ||
                                       tokens.front() == "invariant" || tokens.front() == "precise" ||
                                       tokens.front() == "highp" || tokens.front() == "mediump" ||
                                       tokens.front() == "lowp" ||
                                       tokens.front() == "readonly" || tokens.front() == "writeonly" ||
                                       tokens.front() == "coherent" || tokens.front() == "volatile" ||
                                       tokens.front() == "restrict" ||
                                       tokens.front() == "patch" || tokens.front() == "sample")) {
                if (tokens.front() == "invariant") {
                    sawInvariant = true;
                } else if (tokens.front() == "centroid") {
                    sawCentroid = true;
                } else if (tokens.front() == "sample") {
                    sawSample = true;
                } else if (tokens.front() == "patch") {
                    sawPatch = true;
                }
                tokens.erase(tokens.begin());
            }
        };
        // `invariant name, name;` re-declares variables declared earlier as
        // invariant (GLSL 4.60 §4.8.1). It carries no storage keyword, so it
        // is resolved against the lists built so far.
        if (tokens.front() == "invariant" && tokens.size() >= 2) {
            bool hasStorageKeyword = false;
            for (const std::string& t : tokens) {
                if (t == "in" || t == "out" || t == "uniform" || t == "varying" ||
                    t == "attribute" || t == "buffer" ||
                    t == "VERTEX_INPUT" || t == "VERTEX_OUTPUT") {
                    hasStorageKeyword = true;
                    break;
                }
            }
            if (!hasStorageKeyword) {
                for (std::size_t i = 1; i < tokens.size(); ++i) {
                    if (tokens[i] == "," || tokens[i] == ";") {
                        continue;
                    }
                    for (auto& d : result.outputs) {
                        if (d.name == tokens[i]) d.invariant = true;
                    }
                    for (auto& d : result.inputs) {
                        if (d.name == tokens[i]) d.invariant = true;
                    }
                }
                return;
            }
        }
        dropAuxQualifiers();
        // CTS `shading_language_420pack.qualifier_order_uniform_test_id_2`
        // uses `highp layout(location=N) uniform layout(location=N) vec4 u`.
        // After dropping the precision qualifier, the pre-storage layout
        // block becomes leading; consume it before looking for `uniform`.
        while (!tokens.empty() && tokens.front() == "layout") {
            const std::size_t before = tokens.size();
            LayoutQualifiers one = extractLayoutQualifiers(tokens, &constInitializers);
            mergeLayout(layoutQ, one);
            if (tokens.size() >= before) break;
            dropAuxQualifiers();
        }
        if (tokens.empty()) {
            return;
        }
        // GL_EXT_shader_framebuffer_fetch: a fragment output declared inout
        // (the front end accepts one only while a name of reading the
        // framebuffer is enabled) is an output as one declared out is: it
        // takes the location a layout qualifier, glBindFragDataLocation or
        // the linker gives it.
        if (stage == GL_FRAGMENT_SHADER && tokens.front() == "inout") {
            tokens.front() = "out";
        }
        const std::string keyword = tokens.front();
        if (keyword != "uniform" && keyword != "in" && keyword != "out" &&
            keyword != "attribute" && keyword != "varying" &&
            keyword != "VERTEX_INPUT" && keyword != "VERTEX_OUTPUT") {
            return;
        }
        tokens.erase(tokens.begin());
        // Parse TRAILING layout blocks (after the storage keyword).
        // GLSL syntax: `in layout(location = 2) vec4 x;` or
        // `in layout(location = 3) layout(location = 2) vec4 x;`.
        // Same size-decrease guard as the leading-layout loop above.
        while (!tokens.empty() && tokens.front() == "layout") {
            const std::size_t before = tokens.size();
            LayoutQualifiers one = extractLayoutQualifiers(tokens, &constInitializers);
            mergeLayout(layoutQ, one);
            if (tokens.size() >= before) break;
        }
        // Drop any interpolation/precision qualifiers that come AFTER
        // the storage+layout block (e.g. `in layout(...) smooth vec4 x`).
        dropAuxQualifiers();
        if (keyword == "uniform" && tokens.empty()) {
            // `layout(...) uniform;`: a default, no declaration.
            if (layoutQ.bindlessSampler != 0) {
                bindlessSamplerDefault = layoutQ.bindlessSampler;
            }
            if (layoutQ.bindlessImage != 0) {
                bindlessImageDefault = layoutQ.bindlessImage;
            }
            return;
        }
        GLShaderDeclaration decl;
        if (!parseDeclTail(tokens, decl)) {
            // `uniform S name[N][M];` whose structure holds samplers or
            // images: list the leaves with the type the source declares.
            if (keyword == "uniform" && tokens.size() >= 2 && structDefs.count(tokens[0]) != 0) {
                std::size_t j = 1;
                std::vector<GLint> dims;
                auto readAllDims = [&]() {
                    while (j + 2 < tokens.size() && tokens[j] == "[" && tokens[j + 2] == "]") {
                        dims.push_back(static_cast<GLint>(std::strtol(tokens[j + 1].c_str(), nullptr, 10)));
                        j += 3;
                    }
                };
                readAllDims();
                if (j < tokens.size()) {
                    std::string name = tokens[j++];
                    // A subscript the tokenizer kept on the name (`s[2]`).
                    for (std::size_t open = name.find('['); open != std::string::npos; open = name.find('[')) {
                        const std::size_t close = name.find(']', open);
                        if (close == std::string::npos) {
                            break;
                        }
                        dims.push_back(static_cast<GLint>(
                            std::strtol(name.substr(open + 1, close - open - 1).c_str(), nullptr, 10)));
                        name.erase(open, close - open + 1);
                    }
                    readAllDims();
                    const std::uint8_t samplerLayout =
                        layoutQ.bindlessSampler != 0 ? layoutQ.bindlessSampler : bindlessSamplerDefault;
                    const std::uint8_t imageLayout =
                        layoutQ.bindlessImage != 0 ? layoutQ.bindlessImage : bindlessImageDefault;
                    std::size_t combos = 1;
                    bool dimsOk = true;
                    for (GLint d : dims) {
                        if (d <= 0) {
                            dimsOk = false;
                            break;
                        }
                        combos *= static_cast<std::size_t>(d);
                    }
                    for (std::size_t c = 0; dimsOk && c < combos && c < 4096; ++c) {
                        std::string prefix = name;
                        std::vector<std::size_t> index(dims.size(), 0);
                        std::size_t remain = c;
                        for (std::size_t d = dims.size(); d > 0; --d) {
                            index[d - 1] = remain % static_cast<std::size_t>(dims[d - 1]);
                            remain /= static_cast<std::size_t>(dims[d - 1]);
                        }
                        for (std::size_t i2 : index) {
                            prefix += "[" + std::to_string(i2) + "]";
                        }
                        appendStructOpaqueLeaves(structDefs, tokens[0], prefix, samplerLayout, imageLayout, 0,
                                                 result.structUniformOpaqueLeaves);
                    }
                }
            }
            // `uniform S name [N] = <aggregate>;` -- a struct uniform is not
            // reported here (the link reflects its leaves); only the leaves'
            // defaults are recorded.
            if (keyword == "uniform" && tokens.size() >= 4 && structDefs.count(tokens[0]) != 0) {
                std::size_t i = 1;
                GLint arraySize = 0;
                auto readDims = [&]() {
                    if (i + 2 < tokens.size() && tokens[i] == "[" && tokens[i + 2] == "]") {
                        arraySize = static_cast<GLint>(std::strtol(tokens[i + 1].c_str(), nullptr, 10));
                        i += 3;
                    }
                };
                readDims();
                const std::string name = i < tokens.size() ? tokens[i++] : std::string();
                readDims();
                if (!name.empty() && i < tokens.size() && tokens[i] == "=") {
                    std::vector<GLShaderDeclaration> leaves;
                    if (flattenTypedInitializer(structDefs, tokens[0], arraySize, name, tokens,
                                                i + 1, tokens.size(), leaves)) {
                        for (auto& leaf : leaves) result.structUniformLeafDefaults.push_back(std::move(leaf));
                    }
                }
            }
            // `in S name;` / `out S name[N];`: an input or output of a
            // structure type is listed member by member.
            if ((keyword == "in" || keyword == "out") && !tokens.empty() &&
                interfaceStructs.count(tokens[0]) != 0) {
                InterfaceQualifiers qualifiers;
                qualifiers.storage = keyword;
                qualifiers.location = layoutQ.location;
                qualifiers.component = layoutQ.component;
                qualifiers.patch = sawPatch;
                std::size_t next = 1;
                const std::vector<GLint> typeDims =
                    parseInterfaceTypeDims(tokens, next, &constInitializers);
                appendInterfaceStructVariables(
                    interfaceStructs, stage, qualifiers, tokens[0],
                    parseInterfaceDeclarators(tokens, next, typeDims, &constInitializers),
                    keyword == "in" ? result.aggregateInputs : result.aggregateOutputs);
            }
            return;
        }
        decl.explicitLocation = layoutQ.location;
        decl.explicitBinding  = layoutQ.binding;
        decl.explicitIndex    = layoutQ.index;
        decl.explicitOffset   = layoutQ.offset;
        decl.explicitComponent = layoutQ.component;
        decl.imageFormat      = layoutQ.imageFormat;
        // GL_ARB_bindless_texture section 4.4.6: a sampler (resp. image)
        // uniform is bindless when it, or the default in force at it, says
        // bindless_sampler (resp. bindless_image); otherwise it is bound.
        std::uint8_t statementBindlessLayout = 0;
        if (keyword == "uniform") {
            const char* typeKeyword = glslTypeKeyword(decl.type);
            const std::string typeName = typeKeyword != nullptr ? typeKeyword : "";
            auto startsWith = [&](const char* prefix) {
                return typeName.rfind(prefix, 0) == 0;
            };
            if (startsWith("sampler") || startsWith("isampler") || startsWith("usampler")) {
                statementBindlessLayout =
                    layoutQ.bindlessSampler != 0 ? layoutQ.bindlessSampler : bindlessSamplerDefault;
            } else if (startsWith("image") || startsWith("iimage") || startsWith("uimage")) {
                statementBindlessLayout =
                    layoutQ.bindlessImage != 0 ? layoutQ.bindlessImage : bindlessImageDefault;
            }
        }
        decl.bindlessLayout = statementBindlessLayout;
        decl.invariant        = sawInvariant;
        decl.centroid         = sawCentroid;
        decl.sample           = sawSample;
        decl.stream           = layoutQ.stream >= 0 ? layoutQ.stream : 0;

        // Save the GL type for any additional comma-separated declarations.
        const GLenum declaredType = decl.type;

        // Helper to add a declaration to the appropriate result list.
        auto addDecl = [&](GLShaderDeclaration d) {
            if (keyword == "uniform") {
                result.uniforms.push_back(std::move(d));
            } else if (keyword == "in" || keyword == "attribute" ||
                       keyword == "VERTEX_INPUT") {
                // GL 4.6 §4.3.4: `in` is valid in every stage. The
                // VS reads external vertex attributes; every later
                // stage reads outputs from the stage ahead of it.
                // We record all of them so the link-time varying-
                // type check (GLContext.mm) can compare producer
                // outputs to consumer inputs. Previous behaviour
                // recorded only VS inputs and silently dropped GS /
                // TCS / TES / FS input declarations — that made
                // `linking.vs_gs_variable_type_mismatch` and its
                // cousins unable to find the consumer-side
                // declaration and skipped the mismatch check.
                if (stage == GL_VERTEX_SHADER ||
                    stage == GL_FRAGMENT_SHADER ||
                    stage == GL_GEOMETRY_SHADER ||
                    stage == GL_TESS_CONTROL_SHADER ||
                    stage == GL_TESS_EVALUATION_SHADER) {
                    result.inputs.push_back(std::move(d));
                }
            } else if (keyword == "out" || keyword == "varying" ||
                       keyword == "VERTEX_OUTPUT") {
                if (stage == GL_FRAGMENT_SHADER || stage == GL_VERTEX_SHADER ||
                    stage == GL_GEOMETRY_SHADER || stage == GL_TESS_EVALUATION_SHADER ||
                    stage == GL_TESS_CONTROL_SHADER) {
                    result.outputs.push_back(std::move(d));
                }
            }
        };

        addDecl(std::move(decl));

        // Handle comma-separated additional declarations in the same statement,
        // e.g. "uniform int a, b, c;" or "in vec3 pos, norm;".
        // After parseDeclTail, tokens[0] = type, tokens[1] = first name.
        // Scan past the first declaration's optional array suffix and initializer
        // to find commas introducing additional variable names.
        std::size_t pos = 2;
        // Skip array suffix [N] if present as separate tokens.
        if (pos < tokens.size() && tokens[pos] == "[") {
            while (pos < tokens.size() && tokens[pos] != "]") {
                ++pos;
            }
            if (pos < tokens.size()) {
                ++pos; // skip ']'
            }
        }
        // Skip initializer = expr (respecting nested parens, brackets and
        // brace lists: a comma inside `{ 0, 1 }` separates elements, not
        // declarators).
        if (pos < tokens.size() && tokens[pos] == "=") {
            ++pos;
            std::size_t depth = 0;
            while (pos < tokens.size()) {
                if (tokens[pos] == "(" || tokens[pos] == "[" || tokens[pos] == "{") {
                    ++depth;
                } else if (tokens[pos] == ")" || tokens[pos] == "]" || tokens[pos] == "}") {
                    if (depth > 0) --depth;
                } else if (tokens[pos] == "," && depth == 0) {
                    break;
                }
                ++pos;
            }
        }
        // Parse additional comma-separated variable declarations.
        while (pos < tokens.size() && tokens[pos] == ",") {
            ++pos; // skip comma
            if (pos >= tokens.size()) {
                break;
            }
            GLShaderDeclaration extra;
            extra.type     = declaredType;
            extra.name     = tokens[pos];
            extra.arraySize = 1;
            extra.explicitLocation = -1;
            extra.explicitBinding  = -1;
            extra.invariant = sawInvariant;
            extra.centroid  = sawCentroid;
            extra.sample    = sawSample;
            extra.stream    = layoutQ.stream >= 0 ? layoutQ.stream : 0;
            extra.bindlessLayout = statementBindlessLayout;
            ++pos;
            // Handle bracket embedded in name token (e.g. "arr[4]").
            auto bracket = extra.name.find('[');
            if (bracket != std::string::npos) {
                auto end = extra.name.find(']', bracket);
                if (end != std::string::npos) {
                    std::string sizeText = extra.name.substr(bracket + 1, end - bracket - 1);
                    if (!sizeText.empty()) {
                        extra.arraySize = static_cast<GLint>(
                            std::strtol(sizeText.c_str(), nullptr, 10));
                    }
                }
                extra.name.erase(bracket);
            } else if (pos < tokens.size() && tokens[pos] == "[") {
                ++pos; // skip '['
                if (pos < tokens.size()) {
                    extra.arraySize = static_cast<GLint>(
                        std::strtol(tokens[pos].c_str(), nullptr, 10));
                    ++pos;
                }
                if (pos < tokens.size() && tokens[pos] == "]") {
                    ++pos;
                }
            }
            if (extra.name.empty()) {
                break;
            }
            // Skip initializer for this extra variable.
            if (pos < tokens.size() && tokens[pos] == "=") {
                ++pos;
                std::size_t depth = 0;
                while (pos < tokens.size()) {
                    if (tokens[pos] == "(" || tokens[pos] == "[" || tokens[pos] == "{") {
                        ++depth;
                    } else if (tokens[pos] == ")" || tokens[pos] == "]" || tokens[pos] == "}") {
                        if (depth > 0) --depth;
                    } else if (tokens[pos] == "," && depth == 0) {
                        break;
                    }
                    ++pos;
                }
            }
            addDecl(std::move(extra));
        }
    };

    // An input or output block, or an input or output whose structure type is
    // defined in the same declaration, is read when the declaration ends: at
    // the ';' after the closing brace, past the instance name or declarators.
    struct PendingInterface {
        bool active = false;
        bool isBlock = false;
        InterfaceQualifiers qualifiers;
        std::string name;  // the block's name, or the structure's
        std::string body;  // the block's members
    } pendingInterface;
    auto completePendingInterface = [&](const std::string& tail) {
        const std::vector<std::string> tailTokens = tokenize(tail);
        std::vector<GLShaderDeclaration>& leaves =
            pendingInterface.qualifiers.storage == "in" ? result.aggregateInputs
                                                        : result.aggregateOutputs;
        if (pendingInterface.isBlock) {
            const bool hasInstance = !tailTokens.empty() &&
                (std::isalpha(static_cast<unsigned char>(tailTokens[0][0])) ||
                 tailTokens[0][0] == '_');
            appendInterfaceBlock(interfaceStructs, pendingInterface.qualifiers,
                                 pendingInterface.name, pendingInterface.body, hasInstance,
                                 &constInitializers, leaves);
        } else {
            appendInterfaceStructVariables(
                interfaceStructs, stage, pendingInterface.qualifiers, pendingInterface.name,
                parseInterfaceDeclarators(tailTokens, 0, {}, &constInitializers), leaves);
        }
        pendingInterface = PendingInterface{};
    };

    for (char c : cleaned) {
        if (initializerBraceDepth > 0) {
            statement.push_back(c);
            if (c == '{') {
                ++initializerBraceDepth;
            } else if (c == '}') {
                --initializerBraceDepth;
            }
            continue;
        }
        if (c == '{') {
            if (braceDepth == 0 && statementLooksLikeUniformInitializer(statement)) {
                initializerBraceDepth = 1;
                statement.push_back(c);
                continue;
            }
            if (braceDepth == 0) {
                const std::vector<std::string> head = tokenize(statement);
                for (std::size_t h = 0; h + 1 < head.size(); ++h) {
                    if (head[h] == "struct") {
                        capturingStructName = head[h + 1];
                        capturedStructBody.clear();
                        break;
                    }
                }
                pendingInterface = PendingInterface{};
                std::vector<std::string> declared = head;
                const InterfaceQualifiers qualifiers =
                    takeInterfaceQualifiers(declared, &constInitializers);
                if (!qualifiers.storage.empty()) {
                    if (declared.size() == 2 && declared[0] == "struct") {
                        pendingInterface.active = true;
                        pendingInterface.name = declared[1];
                    } else if (declared.size() == 1) {
                        pendingInterface.active = true;
                        pendingInterface.isBlock = true;
                        pendingInterface.name = declared[0];
                    }
                    pendingInterface.qualifiers = qualifiers;
                }
            }
            ++braceDepth;
            statement.clear();
            continue;
        }
        if (c == '}') {
            if (braceDepth > 0) {
                --braceDepth;
            }
            if (braceDepth == 0 && !capturingStructName.empty()) {
                structDefs[capturingStructName] = parseStructBody(capturedStructBody);
                interfaceStructs[capturingStructName] =
                    parseInterfaceStructBody(capturedStructBody, &constInitializers);
                capturingStructName.clear();
            }
            statement.clear();
            continue;
        }
        if (braceDepth > 0) {
            if (!capturingStructName.empty()) capturedStructBody.push_back(c);
            if (pendingInterface.active && pendingInterface.isBlock) {
                pendingInterface.body.push_back(c);
            }
            continue;
        }
        if (c == '(') {
            ++parenDepth;
        } else if (c == ')') {
            if (parenDepth > 0) {
                --parenDepth;
            }
        }
        if (c == ';' && parenDepth == 0) {
            if (pendingInterface.active) {
                completePendingInterface(statement);
            }
            processStatement(statement);
            statement.clear();
            continue;
        }
        statement.push_back(c);
    }

    // `#pragma STDGL invariant(all)` makes every output of the shader
    // invariant (GLSL 4.60 §4.8.1).
    {
        std::size_t at = 0;
        while ((at = source.find("#pragma", at)) != std::string_view::npos) {
            const std::size_t eol = source.find('\n', at);
            const std::string_view line =
                source.substr(at, (eol == std::string_view::npos ? source.size() : eol) - at);
            if (line.find("STDGL") != std::string_view::npos &&
                line.find("invariant") != std::string_view::npos &&
                line.find("all") != std::string_view::npos) {
                for (auto& d : result.outputs) {
                    d.invariant = true;
                }
                break;
            }
            at += 7;
        }
    }

    return result;
}

GLint glslComponentCount(GLenum type) {
    for (const auto& [_, entry] : typeTable()) {
        if (entry.type == type) {
            return entry.components;
        }
    }
    return 1;
}

const char* glslTypeKeyword(GLenum type) {
    for (const auto& [_, entry] : typeTable()) {
        if (entry.type == type) {
            return entry.keyword;
        }
    }
    return "float";
}

}  // namespace appgl
