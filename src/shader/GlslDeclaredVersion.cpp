#include "GlslDeclaredVersion.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace appgl {
namespace {

// ── Text ────────────────────────────────────────────────────────────────

// Comments become spaces so that line numbers and token positions hold.
std::string stripComments(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    std::size_t i = 0;
    const std::size_t n = s.size();
    while (i < n) {
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') {
            while (i < n && s[i] != '\n') { out.push_back(' '); ++i; }
        } else if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
            const std::size_t end = s.find("*/", i + 2);
            const std::size_t stop = end == std::string_view::npos ? n : end + 2;
            for (; i < stop; ++i) out.push_back(s[i] == '\n' ? '\n' : ' ');
        } else {
            out.push_back(s[i]);
            ++i;
        }
    }
    return out;
}

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

enum class TokKind { Ident, Number, Op };

struct RawTok {
    TokKind kind;
    std::string text;
};

// Identifiers, numbers (with any letter suffix), then the operator table by
// longest match; other characters are skipped.
std::vector<RawTok> lexLine(std::string_view text) {
    static const char* const kOps[] = {
        "<<=", ">>=", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "^^",
        "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=",
        "-", "+", "*", "/", "%", "&", "|", "^", "~", "!", "<", ">", "=", "?", ":", ";", ",",
        ".", "(", ")", "{", "}", "[", "]", "#"};
    std::vector<RawTok> out;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        const char c = text[i];
        if (isIdentStart(c)) {
            std::size_t j = i + 1;
            while (j < n && isIdentChar(text[j])) ++j;
            out.push_back({TokKind::Ident, std::string(text.substr(i, j - i))});
            i = j;
            continue;
        }
        if (isDigit(c) || (c == '.' && i + 1 < n && isDigit(text[i + 1]))) {
            std::size_t j = i;
            if (c == '0' && i + 1 < n && (text[i + 1] == 'x' || text[i + 1] == 'X') &&
                i + 2 < n && std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
                j = i + 2;
                while (j < n && std::isxdigit(static_cast<unsigned char>(text[j]))) ++j;
                if (j < n && (text[j] == 'u' || text[j] == 'U')) ++j;
            } else {
                while (j < n && isDigit(text[j])) ++j;
                if (j < n && text[j] == '.') {
                    ++j;
                    while (j < n && isDigit(text[j])) ++j;
                }
                if (j < n && (text[j] == 'e' || text[j] == 'E')) {
                    std::size_t k = j + 1;
                    if (k < n && (text[k] == '+' || text[k] == '-')) ++k;
                    if (k < n && isDigit(text[k])) {
                        while (k < n && isDigit(text[k])) ++k;
                        j = k;
                    }
                }
                while (j < n && std::isalpha(static_cast<unsigned char>(text[j]))) ++j;
            }
            out.push_back({TokKind::Number, std::string(text.substr(i, j - i))});
            i = j;
            continue;
        }
        bool matched = false;
        for (const char* op : kOps) {
            const std::string_view sv(op);
            if (text.substr(i, sv.size()) == sv) {
                out.push_back({TokKind::Op, std::string(sv)});
                i += sv.size();
                matched = true;
                break;
            }
        }
        if (!matched) ++i;
    }
    return out;
}

// ── Vocabulary ──────────────────────────────────────────────────────────

const std::set<std::string>& basicTypes() {
    static const std::set<std::string> kTypes = [] {
        std::set<std::string> t = {"void", "bool", "int", "uint", "float", "double"};
        for (const char* p : {"", "b", "i", "u", "d"}) {
            for (int k = 2; k <= 4; ++k) t.insert(std::string(p) + "vec" + std::to_string(k));
        }
        for (int a = 2; a <= 4; ++a) {
            t.insert("mat" + std::to_string(a));
            t.insert("dmat" + std::to_string(a));
            for (int b = 2; b <= 4; ++b) {
                t.insert("mat" + std::to_string(a) + "x" + std::to_string(b));
                t.insert("dmat" + std::to_string(a) + "x" + std::to_string(b));
            }
        }
        for (const char* p : {"", "i", "u"}) {
            for (const char* s : {"1D", "2D", "3D", "Cube", "2DRect", "1DArray", "2DArray", "Buffer",
                                  "2DMS", "2DMSArray", "CubeArray"}) {
                t.insert(std::string(p) + "sampler" + s);
            }
        }
        for (const char* s : {"1DShadow", "2DShadow", "2DRectShadow", "CubeShadow", "1DArrayShadow",
                              "2DArrayShadow", "CubeArrayShadow"}) {
            t.insert(std::string("sampler") + s);
        }
        return t;
    }();
    return kTypes;
}

bool isIntType(const std::string& t) {
    static const std::set<std::string> k = {"int", "uint", "bool", "ivec2", "ivec3", "ivec4",
                                            "uvec2", "uvec3", "uvec4", "bvec2", "bvec3", "bvec4"};
    return k.count(t) != 0;
}

// matNxM with N != M is spelled out; mat2x2 is also "non-square" here, as
// the 1.10 grammar has no NxM spelling at all.
bool isNonSquareMatrixToken(const std::string& t) {
    return t.size() == 6 && t.compare(0, 3, "mat") == 0 && t[3] >= '2' && t[3] <= '4' &&
           t[4] == 'x' && t[5] >= '2' && t[5] <= '4';
}

bool isQualifier(const std::string& t) {
    static const std::set<std::string> k = {
        "const", "attribute", "varying", "uniform", "in", "out", "inout", "centroid", "invariant",
        "flat", "smooth", "noperspective", "lowp", "mediump", "highp", "precision", "layout",
        "buffer", "patch", "sample"};
    return k.count(t) != 0;
}

// The storage qualifiers of the GLSL 1.40 grammar's storage_qualifier
// production that a declaration at global scope can carry.
bool isStorageWord(const std::string& t) {
    return t == "in" || t == "out" || t == "attribute" || t == "varying" || t == "uniform" ||
           t == "const";
}

bool isPrecisionWord(const std::string& t) {
    return t == "lowp" || t == "mediump" || t == "highp" || t == "precision";
}

// The qualifier words that may stand next to `varying` in one declaration.
bool isVaryingQualifierWord(const std::string& t) {
    return t == "invariant" || t == "centroid" || t == "smooth" || t == "flat" ||
           t == "noperspective" || t == "highp" || t == "mediump" || t == "lowp";
}

bool isLodFunction(const std::string& t) {
    static const std::set<std::string> k = {
        "texture1DLod", "texture1DProjLod", "texture2DLod", "texture2DProjLod", "texture3DLod",
        "texture3DProjLod", "textureCubeLod", "shadow1DLod", "shadow2DLod", "shadow1DProjLod",
        "shadow2DProjLod"};
    return k.count(t) != 0;
}

// GLSL 1.30 (section 3.6) reserves these words for future use, and using
// one is an error. The front end compiles a 1.30 source under a later
// version and knows none of them as a keyword or a reserved word, so it
// takes each for an identifier. It refuses the other words of the 1.30
// list itself; 'packed' is the rule A4 below.
bool isReservedWordAt130(const std::string& t) {
    static const std::set<std::string> k = {
        "image1DShadow", "image2DShadow", "image1DArrayShadow", "image2DArrayShadow", "row_major"};
    return k.count(t) != 0;
}

constexpr const char* kExtDrawInstanced = "GL_ARB_draw_instanced";
constexpr const char* kExtGpuShader4 = "GL_EXT_gpu_shader4";
constexpr const char* kExtMesaInt = "GL_MESA_shader_integer_functions";
constexpr const char* kExtExplicitAttrib = "GL_ARB_explicit_attrib_location";
constexpr const char* kExtExplicitUniform = "GL_ARB_explicit_uniform_location";
constexpr const char* kExtUbo = "GL_ARB_uniform_buffer_object";
constexpr const char* kExtSsbo = "GL_ARB_shader_storage_buffer_object";
constexpr const char* kExtRect = "GL_ARB_texture_rectangle";
constexpr const char* kExtTextureLod = "GL_ARB_shader_texture_lod";
constexpr const char* kExt420Pack = "GL_ARB_shading_language_420pack";

// ── Preprocessor ────────────────────────────────────────────────────────

// A conditional's value: decided true, decided false, or unknown (it
// mentions something only the driver's preprocessor could resolve).
enum class Tri { False, True, Unknown };

struct CondFrame {
    Tri current;
    Tri anyTaken;
};

Tri triOfBool(bool b) { return b ? Tri::True : Tri::False; }

Tri stateOf(const std::vector<CondFrame>& stack) {
    bool unknown = false;
    for (const auto& f : stack) {
        if (f.current == Tri::False) return Tri::False;
        if (f.current == Tri::Unknown) unknown = true;
    }
    return unknown ? Tri::Unknown : Tri::True;
}

class Preprocessor {
public:
    explicit Preprocessor(int version) : version_(version) {}

    Tri state() const { return stateOf(stack_); }

    // "1", "0" or unknown, mirroring the macro tests of the driver.
    std::optional<int> defined(const std::string& name) const {
        if (defines_.count(name)) return 1;
        if (name == "GL_ES") return 0;
        if (name.compare(0, 3, "GL_") == 0) return std::nullopt;
        if (name == "__VERSION__") return 1;
        return 0;
    }

    struct Result {
        enum class Kind { None, Define, Extension } kind = Kind::None;
        std::string name;
        std::string behaviour;
        Tri certainty = Tri::True;
    };

    Result directive(const std::vector<RawTok>& toks) {
        Result none;
        if (toks.size() < 2) return none;
        const std::string& d = toks[1].text;
        const std::size_t restBegin = 2;
        if (d == "if" || d == "ifdef" || d == "ifndef") {
            if (state() == Tri::False) {
                stack_.push_back({Tri::False, Tri::True});
                return none;
            }
            Tri v = Tri::Unknown;
            if (d == "if") {
                v = evalExpr(toks, restBegin);
            } else {
                std::optional<int> dv;
                if (toks.size() > restBegin) dv = defined(toks[restBegin].text);
                if (dv.has_value()) v = triOfBool(*dv == 1);
                if (d == "ifndef" && v != Tri::Unknown) v = (v == Tri::True) ? Tri::False : Tri::True;
            }
            stack_.push_back({v, v});
            return none;
        }
        if (d == "elif") {
            if (stack_.empty()) return none;
            std::vector<CondFrame> outer(stack_.begin(), stack_.end() - 1);
            if (stateOf(outer) == Tri::False) return none;
            CondFrame& top = stack_.back();
            if (top.anyTaken == Tri::True) {
                top.current = Tri::False;
            } else {
                Tri v = evalExpr(toks, restBegin);
                if (top.anyTaken == Tri::Unknown) v = (v == Tri::False) ? Tri::False : Tri::Unknown;
                top.current = v;
                if (v == Tri::True) top.anyTaken = Tri::True;
                else if (v == Tri::Unknown || top.anyTaken == Tri::Unknown) top.anyTaken = Tri::Unknown;
                else top.anyTaken = Tri::False;
            }
            return none;
        }
        if (d == "else") {
            if (stack_.empty()) return none;
            CondFrame& top = stack_.back();
            if (top.anyTaken == Tri::True) top.current = Tri::False;
            else if (top.anyTaken == Tri::Unknown) top.current = Tri::Unknown;
            else top.current = Tri::True;
            return none;
        }
        if (d == "endif") {
            if (!stack_.empty()) stack_.pop_back();
            return none;
        }
        const Tri st = state();
        if (st == Tri::False) return none;
        if (d == "define" && toks.size() > restBegin) {
            const std::string& name = toks[restBegin].text;
            const bool functionLike = toks.size() > restBegin + 1 && toks[restBegin + 1].text == "(";
            std::optional<std::string> body;
            if (!functionLike) {
                std::string b;
                for (std::size_t k = restBegin + 1; k < toks.size(); ++k) b += toks[k].text;
                body = b;
            }
            if (st == Tri::True || !defines_.count(name)) defines_[name] = body;
            Result r;
            r.kind = Result::Kind::Define;
            r.name = name;
            return r;
        }
        if (d == "undef" && toks.size() > restBegin) {
            if (st == Tri::True) defines_.erase(toks[restBegin].text);
            return none;
        }
        if (d == "extension" && toks.size() >= restBegin + 3 && toks[restBegin + 1].text == ":") {
            Result r;
            r.kind = Result::Kind::Extension;
            r.name = toks[restBegin].text;
            r.behaviour = toks[restBegin + 2].text;
            r.certainty = st;
            return r;
        }
        return none;
    }

private:
    // Operand of a conditional: an integer or unknown.
    using Val = std::optional<long long>;

    struct ExprParser {
        const Preprocessor& pp;
        const std::vector<RawTok>& toks;
        std::size_t pos;
        bool bad = false;

        const std::string& peek() const {
            static const std::string kEnd;
            return pos < toks.size() ? toks[pos].text : kEnd;
        }
        bool atEnd() const { return pos >= toks.size(); }

        Val orExpr() {
            Val v = andExpr();
            while (peek() == "||") {
                ++pos;
                Val r = andExpr();
                if (!v || !r) v = std::nullopt;
                else v = (*v != 0 || *r != 0) ? 1 : 0;
            }
            return v;
        }
        Val andExpr() {
            Val v = notExpr();
            while (peek() == "&&") {
                ++pos;
                Val r = notExpr();
                if (!v || !r) v = std::nullopt;
                else v = (*v != 0 && *r != 0) ? 1 : 0;
            }
            return v;
        }
        Val notExpr() {
            if (peek() == "!") {
                ++pos;
                Val v = notExpr();
                if (!v) return std::nullopt;
                return *v == 0 ? 1 : 0;
            }
            return cmpExpr();
        }
        Val cmpExpr() {
            Val v = addExpr();
            while (peek() == "<" || peek() == ">" || peek() == "<=" || peek() == ">=" ||
                   peek() == "==" || peek() == "!=") {
                const std::string op = peek();
                ++pos;
                Val r = addExpr();
                if (!v || !r) { v = std::nullopt; continue; }
                bool res = false;
                if (op == "<") res = *v < *r;
                else if (op == ">") res = *v > *r;
                else if (op == "<=") res = *v <= *r;
                else if (op == ">=") res = *v >= *r;
                else if (op == "==") res = *v == *r;
                else res = *v != *r;
                v = res ? 1 : 0;
            }
            return v;
        }
        Val addExpr() {
            Val v = mulExpr();
            while (peek() == "+" || peek() == "-") {
                const std::string op = peek();
                ++pos;
                Val r = mulExpr();
                if (!v || !r) { v = std::nullopt; continue; }
                v = op == "+" ? *v + *r : *v - *r;
            }
            return v;
        }
        Val mulExpr() {
            Val v = unaryExpr();
            while (peek() == "*" || peek() == "/") {
                const std::string op = peek();
                ++pos;
                Val r = unaryExpr();
                if (!v || !r) { v = std::nullopt; continue; }
                if (op == "*") v = *v * *r;
                else if (*r == 0) v = std::nullopt;
                else v = *v / *r;
            }
            return v;
        }
        Val unaryExpr() {
            if (peek() == "-") { ++pos; Val v = unaryExpr(); return v ? Val(-*v) : v; }
            if (peek() == "+") { ++pos; return unaryExpr(); }
            return primary();
        }
        Val primary() {
            if (atEnd()) { bad = true; return std::nullopt; }
            const RawTok& t = toks[pos];
            if (t.text == "(") {
                ++pos;
                Val v = orExpr();
                if (peek() == ")") ++pos; else bad = true;
                return v;
            }
            if (t.text == "defined") {
                ++pos;
                const bool paren = peek() == "(";
                if (paren) ++pos;
                if (atEnd()) { bad = true; return std::nullopt; }
                const std::string name = toks[pos].text;
                ++pos;
                if (paren) { if (peek() == ")") ++pos; else bad = true; }
                std::optional<int> d = pp.defined(name);
                return d ? Val(*d) : std::nullopt;
            }
            ++pos;
            if (t.kind == TokKind::Ident) {
                if (t.text == "__VERSION__") return pp.version_;
                if (t.text == "GL_ES") return 0;
                auto it = pp.defines_.find(t.text);
                if (it != pp.defines_.end() && it->second && !it->second->empty() &&
                    std::all_of(it->second->begin(), it->second->end(), isDigit)) {
                    return std::strtoll(it->second->c_str(), nullptr, 10);
                }
                return std::nullopt;
            }
            if (t.kind == TokKind::Number) {
                if (!std::all_of(t.text.begin(), t.text.end(), isDigit)) return std::nullopt;
                return std::strtoll(t.text.c_str(), nullptr, 10);
            }
            bad = true;
            return std::nullopt;
        }
    };

    Tri evalExpr(const std::vector<RawTok>& toks, std::size_t begin) const {
        ExprParser p{*this, toks, begin};
        Val v = p.orExpr();
        if (p.bad || !p.atEnd() || !v) return Tri::Unknown;
        return triOfBool(*v != 0);
    }

    int version_;
    std::map<std::string, std::optional<std::string>> defines_;
    std::vector<CondFrame> stack_;
};

// ── Scan ────────────────────────────────────────────────────────────────

struct Tok {
    TokKind kind;
    std::string text;
    int line;
    bool uncertain;   // inside a conditional of unknown value
    int brace = 0;
    int paren = 0;
};

struct ExtEvent {
    std::size_t tokenIndex;
    std::string name;
    std::string behaviour;
    bool certain;
};

// A '#pragma' line in a region that is reached: the tokens after 'pragma'
// (never macro-expanded), the position of the next token, and what the
// lexical view can vouch for at that point.
struct PragmaEvent {
    std::size_t tokenIndex;
    int line;
    std::vector<std::string> words;
    bool certain;            // not under an undecided conditional
    bool afterHiddenBraces;  // a macro with a brace, or an #include, came first
};

struct DeclaredVersion {
    int number = 110;
    std::string profile;
};

DeclaredVersion declaredVersion(const std::string& clean) {
    DeclaredVersion v;
    std::size_t pos = 0;
    while (pos < clean.size()) {
        std::size_t eol = clean.find('\n', pos);
        if (eol == std::string::npos) eol = clean.size();
        std::string_view line(clean.data() + pos, eol - pos);
        std::size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i < line.size() && line[i] == '#') {
            ++i;
            while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
            if (line.substr(i, 7) == "version" && i + 7 < line.size() &&
                (line[i + 7] == ' ' || line[i + 7] == '\t')) {
                i += 7;
                while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
                std::size_t j = i;
                while (j < line.size() && isDigit(line[j])) ++j;
                if (j > i) {
                    v.number = std::atoi(std::string(line.substr(i, j - i)).c_str());
                    std::size_t k = j;
                    bool ws = false;
                    while (k < line.size() && (line[k] == ' ' || line[k] == '\t')) { ++k; ws = true; }
                    std::size_t m = k;
                    while (m < line.size() && isIdentChar(line[m])) ++m;
                    if (ws && m > k) v.profile = std::string(line.substr(k, m - k));
                    return v;
                }
            }
        }
        pos = eol + 1;
    }
    return v;
}

const char* stageName(GlslDeclaredVersionStage s) {
    switch (s) {
        case GlslDeclaredVersionStage::Vertex: return "vertex";
        case GlslDeclaredVersionStage::Fragment: return "fragment";
        default: return "other";
    }
}

}  // namespace

std::vector<GlslDeclaredVersionHit> scanGlslDeclaredVersion(
    std::string_view source, GlslDeclaredVersionStage stage)
{
    std::vector<GlslDeclaredVersionHit> hits;
    std::string normalized;
    normalized.reserve(source.size());
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (source[i] == '\r' && i + 1 < source.size() && source[i + 1] == '\n') continue;
        normalized.push_back(source[i]);
    }
    const std::string clean = stripComments(normalized);
    const DeclaredVersion ver = declaredVersion(clean);
    const int V = ver.number;
    if (V == 100 || (ver.profile == "es" && V >= 300)) return hits;
    // An `es` profile on a desktop version number is itself the error.
    if (ver.profile == "es") {
        hits.push_back({"A5-profile-token", 1, std::to_string(V) + " es"});
        return hits;
    }
    const bool vertexStage = stage == GlslDeclaredVersionStage::Vertex;
    const bool fragmentStage = stage == GlslDeclaredVersionStage::Fragment;
    const bool geometryStage = stage == GlslDeclaredVersionStage::Geometry;

    Preprocessor pp(V);
    std::vector<Tok> toks;
    std::vector<ExtEvent> extEvents;
    std::set<std::string> macros;
    // The first #include (GL_ARB_shading_language_include) of a region that is
    // reached: the position of the next token. The text such a directive
    // inserts is not part of this scan, so a rule that reads what that text
    // could enable, declare or enclose stops there.
    std::size_t firstIncludeToken = std::string::npos;
    std::vector<PragmaEvent> pragmaEvents;
    bool braceMacroSeen = false;

    // Logical lines: a trailing backslash joins the next physical line.
    std::vector<std::string> lines;
    {
        std::size_t pos = 0;
        while (pos <= clean.size()) {
            std::size_t eol = clean.find('\n', pos);
            if (eol == std::string::npos) eol = clean.size();
            lines.emplace_back(clean.substr(pos, eol - pos));
            if (eol == clean.size()) break;
            pos = eol + 1;
        }
    }
    for (std::size_t i = 0; i < lines.size();) {
        const int ln = static_cast<int>(i) + 1;
        std::string text = lines[i];
        while (!text.empty() && text.back() == '\\' && i + 1 < lines.size()) {
            ++i;
            text.pop_back();
            text += lines[i];
        }
        ++i;
        std::vector<RawTok> lt = lexLine(text);
        // For the pragma rule (P1 below), in regions that are reached:
        // pragma lines, and text that may hold braces this scan cannot see
        // (a macro with a brace in its replacement list; an #include, whose
        // position the scan records below).
        if (lt.size() > 1 && lt[0].text == "#" && pp.state() != Tri::False) {
            if (lt[1].text == "define") {
                for (std::size_t k = 3; k < lt.size(); ++k) {
                    if (lt[k].text == "{" || lt[k].text == "}") braceMacroSeen = true;
                }
            } else if (lt[1].text == "pragma") {
                PragmaEvent e{toks.size(), ln, {}, pp.state() == Tri::True,
                              braceMacroSeen || firstIncludeToken != std::string::npos};
                for (std::size_t k = 2; k < lt.size(); ++k) e.words.push_back(lt[k].text);
                pragmaEvents.push_back(std::move(e));
            }
        }
        if (!lt.empty() && lt[0].text == "#") {
            Preprocessor::Result r = pp.directive(lt);
            if (lt.size() > 1 && lt[1].text == "include" && pp.state() != Tri::False &&
                firstIncludeToken == std::string::npos) {
                firstIncludeToken = toks.size();
            }
            if (r.kind == Preprocessor::Result::Kind::Define) {
                macros.insert(r.name);
            } else if (r.kind == Preprocessor::Result::Kind::Extension) {
                extEvents.push_back({toks.size(), r.name, r.behaviour, r.certainty == Tri::True});
            }
            continue;
        }
        const Tri st = pp.state();
        if (st == Tri::False) continue;
        for (const RawTok& rt : lt) {
            toks.push_back({rt.kind, rt.text, ln, st == Tri::Unknown});
        }
    }

    // Extensions in effect before token `pos`: enable/require/warn count
    // wherever they appear; a disable only when its line was certainly
    // reached. The rectangle extension is on by default.
    auto extsAt = [&](std::size_t pos) {
        std::set<std::string> en = {kExtRect};
        for (const ExtEvent& e : extEvents) {
            if (e.tokenIndex > pos) break;
            if (e.name == "all") {
                if (e.behaviour == "disable" && e.certain) en.clear();
                continue;
            }
            if (e.behaviour == "enable" || e.behaviour == "require" || e.behaviour == "warn") en.insert(e.name);
            else if (e.behaviour == "disable" && e.certain) en.erase(e.name);
        }
        return en;
    };
    auto anyExtensionEnabled = [&](std::size_t pos) {
        std::set<std::string> en = extsAt(pos);
        en.erase(kExtRect);
        return !en.empty();
    };

    // A hit is dropped for a token under an undecided conditional, for a
    // token that names a macro, and when one of the granting extensions is
    // enabled at that point.
    auto hit = [&](const char* rule, std::size_t j, std::initializer_list<const char*> grants = {}) {
        const Tok& tk = toks[j];
        if (tk.uncertain) return;
        if (macros.count(tk.text)) return;
        if (grants.size() != 0) {
            const std::set<std::string> en = extsAt(j);
            for (const char* g : grants) {
                if (en.count(g)) return;
            }
        }
        hits.push_back({rule, tk.line, tk.text});
    };


    // Structural depths.
    {
        int brace = 0, paren = 0;
        for (Tok& tk : toks) {
            tk.brace = brace;
            tk.paren = paren;
            if (tk.text == "{") ++brace;
            else if (tk.text == "}") brace = std::max(0, brace - 1);
            else if (tk.text == "(") ++paren;
            else if (tk.text == ")") paren = std::max(0, paren - 1);
        }
    }
    const std::size_t n = toks.size();
    auto T = [&](std::ptrdiff_t j) -> const std::string& {
        static const std::string kEmpty;
        return (j >= 0 && static_cast<std::size_t>(j) < n) ? toks[static_cast<std::size_t>(j)].text : kEmpty;
    };
    auto K = [&](std::ptrdiff_t j, TokKind k) {
        return j >= 0 && static_cast<std::size_t>(j) < n && toks[static_cast<std::size_t>(j)].kind == k;
    };

    std::set<std::string> structNames;
    for (std::size_t j = 0; j + 1 < n; ++j) {
        if (toks[j].text == "struct" && toks[j + 1].kind == TokKind::Ident) structNames.insert(toks[j + 1].text);
    }
    const std::set<std::string>& basic = basicTypes();
    auto isType = [&](const std::string& t) { return basic.count(t) != 0 || structNames.count(t) != 0; };
    std::set<std::string> userFunctions;
    for (std::size_t j = 1; j + 1 < n; ++j) {
        if (toks[j].brace == 0 && toks[j].paren == 0 && toks[j].kind == TokKind::Ident &&
            toks[j + 1].text == "(" && isType(toks[j - 1].text)) {
            userFunctions.insert(toks[j].text);
        }
    }
    auto stmtEnd = [&](std::size_t j) {
        int depth = 0;
        for (std::size_t k = j; k < n; ++k) {
            const std::string& t = toks[k].text;
            if (t == "{") ++depth;
            else if (t == "}") --depth;
            else if (t == ";" && depth == 0) return k;
        }
        return n;
    };

    // The functions the source declares or defines: a name at file scope
    // followed by a parenthesized list, and the body when a '{' follows the
    // list. With each: whether the name follows a type (an identifier or
    // ']'), whether a #define names it, and which parameters are 'out' or
    // 'inout' ('()' and '(void)' have none). A rule that needs to know whether
    // a token is inside a function body, or which arguments a call writes,
    // reads this table.
    struct FunctionInfo {
        std::size_t name;
        std::size_t bodyOpen;    // the body's '{', or n when the list ends a declaration
        std::size_t bodyClose;   // the body's '}', or n when it is missing
        bool afterType;
        bool nameIsMacro;
        std::vector<bool> outParams;
    };
    std::vector<FunctionInfo> functions;
    for (std::size_t j = 0; j + 1 < n; ++j) {
        if (toks[j].brace != 0 || toks[j].paren != 0 || toks[j].kind != TokKind::Ident ||
            toks[j + 1].text != "(") {
            continue;
        }
        FunctionInfo f{j, n, n, j > 0 && (toks[j - 1].kind == TokKind::Ident || toks[j - 1].text == "]"),
                       macros.count(toks[j].text) != 0, {}};
        bool cur = false;
        std::size_t curCount = 0;
        bool curVoid = false;
        std::size_t q = j + 2;
        for (; q < n && !(toks[q].text == ")" && toks[q].paren == 1); ++q) {
            if (toks[q].paren == 1 && toks[q].text == ",") {
                f.outParams.push_back(cur);
                cur = false;
                curCount = 0;
                curVoid = false;
                continue;
            }
            if (toks[q].paren == 1 && (toks[q].text == "out" || toks[q].text == "inout")) cur = true;
            ++curCount;
            curVoid = curCount == 1 && toks[q].text == "void";
        }
        if (curCount != 0 && !(f.outParams.empty() && curVoid)) f.outParams.push_back(cur);
        if (q + 1 < n && toks[q + 1].text == "{") {
            f.bodyOpen = q + 1;
            for (std::size_t k = q + 2; k < n; ++k) {
                if (toks[k].text == "}" && toks[k].brace == 1) {
                    f.bodyClose = k;
                    break;
                }
            }
        }
        functions.push_back(std::move(f));
    }

    // Names declared with a type keyword, with the scope they were declared
    // in: a name inside a parameter list belongs to the body that follows.
    // A use resolves to the closest enclosing declaration made before it.
    struct DeclInfo {
        std::size_t index;
        int scope;
        bool isArray;
        bool isMatrix;
        bool isConst;   // `const` among the qualifiers of its declaration
    };
    std::map<std::string, std::vector<DeclInfo>> decls;
    auto isSquareOrRectMatrix = [](const std::string& t) {
        return t.size() >= 4 && t.compare(0, 3, "mat") == 0 && t[3] >= '2' && t[3] <= '4' &&
               (t.size() == 4 || (t.size() == 6 && t[4] == 'x' && t[5] >= '2' && t[5] <= '4'));
    };
    auto scopeOf = [&](std::size_t j) { return toks[j].brace + (toks[j].paren > 0 ? 1 : 0); };
    for (std::size_t j = 0; j + 1 < n; ++j) {
        const std::string& tname = toks[j].text;
        if (!isType(tname)) continue;
        bool typeIsArray = false;
        std::size_t nameIdx = j + 1;
        if (toks[nameIdx].text == "[") {                       // `float[2] x`
            while (nameIdx < n && toks[nameIdx].text != "]") ++nameIdx;
            ++nameIdx;
            typeIsArray = true;
        }
        if (nameIdx >= n || toks[nameIdx].kind != TokKind::Ident || isType(toks[nameIdx].text)) continue;
        if (T(static_cast<std::ptrdiff_t>(nameIdx) + 1) == "(") continue;   // a function
        bool typeIsConst = false;
        for (std::size_t q = j; q > 0 && toks[q - 1].kind == TokKind::Ident &&
                                isQualifier(toks[q - 1].text); --q) {
            if (toks[q - 1].text == "const") typeIsConst = true;
        }
        const int basePar = toks[nameIdx].paren;
        std::size_t cur = nameIdx;
        while (cur < n) {
            const bool arr = typeIsArray || T(static_cast<std::ptrdiff_t>(cur) + 1) == "[";
            decls[toks[cur].text].push_back({cur, scopeOf(cur), arr, isSquareOrRectMatrix(tname), typeIsConst});
            std::size_t q = cur + 1;
            int dp = 0;
            while (q < n) {
                const std::string& tq = toks[q].text;
                if (tq == "(" || tq == "[" || tq == "{") ++dp;
                else if (tq == ")" || tq == "]" || tq == "}") { if (dp == 0) break; --dp; }
                else if (dp == 0 && (tq == "," || tq == ";")) break;
                ++q;
            }
            if (q < n && toks[q].text == "," && toks[q].paren == basePar && basePar == 0 &&
                q + 1 < n && toks[q + 1].kind == TokKind::Ident) {
                cur = q + 1;
                continue;
            }
            break;
        }
    }
    auto declOf = [&](const std::string& name, std::size_t use) -> const DeclInfo* {
        auto it = decls.find(name);
        if (it == decls.end()) return nullptr;
        const DeclInfo* best = nullptr;
        const int useScope = toks[use].brace;
        for (const DeclInfo& d : it->second) {
            if (d.index >= use || d.scope > useScope) continue;
            if (best == nullptr || d.scope > best->scope || (d.scope == best->scope && d.index > best->index)) best = &d;
        }
        return best;
    };
    auto isArrayName = [&](std::ptrdiff_t j) {
        if (j < 0 || static_cast<std::size_t>(j) >= n || toks[static_cast<std::size_t>(j)].kind != TokKind::Ident) return false;
        const DeclInfo* d = declOf(toks[static_cast<std::size_t>(j)].text, static_cast<std::size_t>(j));
        return d != nullptr && d->isArray;
    };
    auto isMatrixName = [&](std::ptrdiff_t j) {
        if (j < 0 || static_cast<std::size_t>(j) >= n || toks[static_cast<std::size_t>(j)].kind != TokKind::Ident) return false;
        const DeclInfo* d = declOf(toks[static_cast<std::size_t>(j)].text, static_cast<std::size_t>(j));
        return d != nullptr && d->isMatrix;
    };
    // The token sits between the parentheses of a layout qualifier: the
    // nearest opening parenthesis one level out follows the word layout.
    auto inLayoutQualifier = [&](std::size_t j) {
        const int depth = toks[j].paren;
        if (depth == 0) return false;
        for (std::size_t k = j; k-- > 0;) {
            if (toks[k].text == "(" && toks[k].paren == depth - 1) return k > 0 && toks[k - 1].text == "layout";
        }
        return false;
    };

    // The first sized declaration of gl_TexCoord, a global redeclaration or a
    // member of a redeclared block: `vec4 gl_TexCoord[N]`.
    std::size_t firstSizedTexCoord = n;
    for (std::size_t k = 0; k + 3 < n; ++k) {
        if (toks[k].text == "vec4" && toks[k + 1].text == "gl_TexCoord" &&
            toks[k + 2].text == "[" && toks[k + 3].text != "]") {
            firstSizedTexCoord = k + 1;
            break;
        }
    }
    // The declaration a name refers to at a use: the closest one made before
    // it whose block is still open there (a '}' between them that closes the
    // declaring block hides it; a parameter or a for-loop variable belongs to
    // the body that follows its parentheses, and to none after a prototype).
    auto visibleDeclOf = [&](const std::string& name, std::size_t use) -> const DeclInfo* {
        auto it = decls.find(name);
        if (it == decls.end()) return nullptr;
        auto visible = [&](const DeclInfo& d) {
            const int base = toks[d.index].brace;
            const bool headed = toks[d.index].paren > 0;
            bool entered = false;
            for (std::size_t q = d.index; q < use; ++q) {
                const std::string& x = toks[q].text;
                if (headed && !entered && x == ";" && toks[q].paren == 0 && toks[q].brace == base) return false;
                if (x == "{" && toks[q].brace == base) entered = true;
                if (x != "}") continue;
                if (toks[q].brace == base) return false;
                if (headed && entered && toks[q].brace == base + 1) return false;
            }
            return true;
        };
        const DeclInfo* best = nullptr;
        const int useScope = toks[use].brace;
        for (const DeclInfo& d : it->second) {
            if (d.index >= use || d.scope > useScope || !visible(d)) continue;
            if (best == nullptr || d.scope > best->scope || (d.scope == best->scope && d.index > best->index)) best = &d;
        }
        return best;
    };

    for (std::size_t j = 0; j < n; ++j) {
        const Tok& tk = toks[j];
        const std::string& t = tk.text;
        const std::ptrdiff_t sj = static_cast<std::ptrdiff_t>(j);
        const bool global = tk.brace == 0 && tk.paren == 0;

        // A1: matNxM is an identifier at 1.10; fire in type position only.
        if (V == 110 && isNonSquareMatrixToken(t) && !isType(T(sj - 1)) &&
            (K(sj + 1, TokKind::Ident) || T(sj + 1) == "(" || T(sj + 1) == "[")) {
            hit("A1-nonsquare-110", j);
        }
        // A2: integer operators below 1.30.
        if (V < 130 && (t == "%" || t == "%=" || t == "~")) {
            hit("A2-intop-<130", j, {kExtGpuShader4, kExtMesaInt});
        }
        // A3: precision words below 1.30; at 1.10 they are identifiers, so
        // only in qualifier position.
        if (V < 130 && isPrecisionWord(t)) {
            if (V >= 120 || (!isType(T(sj - 1)) && (isType(T(sj + 1)) || isPrecisionWord(T(sj + 1))))) {
                hit("A3-precision-<130", j);
            }
        }
        // A4: packed below 1.40.
        if (V < 140 && t == "packed") hit("A4-packed-<140", j, {kExtUbo});
        // A6: centroid at 1.10.
        if (V == 110 && t == "centroid" && (isQualifier(T(sj + 1)) || basic.count(T(sj + 1)))) {
            hit("A6-centroid-110", j, {kExtGpuShader4});
        }
        // A7: global in / out / inout below 1.30; any enabled extension
        // other than the default rectangle one may provide them.
        if (V < 130 && (t == "in" || t == "out" || t == "inout") && global && T(sj - 1) != "varying") {
            if (!anyExtensionEnabled(j)) hit("A7-global-inout-<130", j);
        }
        // A8 / A9 / A10: global interface declarations.
        if (global && (t == "attribute" || t == "varying" || t == "in" || t == "out")) {
            const std::size_t e = stmtEnd(j);
            bool block = false;
            for (std::size_t q = j + 1; q < e; ++q) if (toks[q].text == "{") { block = true; break; }
            if (!block && !((T(sj + 1) == "in" || T(sj + 1) == "out") && t == "varying")) {
                std::string ty;
                bool hasArray = false;
                for (std::size_t q = j + 1; q < e; ++q) {
                    const std::string& x = toks[q].text;
                    if (ty.empty() && !isQualifier(x) && x != "(") ty = x;
                    if (x == "[") hasArray = true;
                }
                const bool vsInput = vertexStage && (t == "attribute" || (t == "in" && T(sj - 1) != "varying"));
                if (V < 120 && vsInput && isIntType(ty)) hit("A8-int-attribute-<130", j, {kExtGpuShader4});
                if (V < 150 && vsInput && hasArray) hit("A9-vs-input-array-<150", j);
                if (V < 150 && (structNames.count(ty) || ty == "struct")) hit("A10-struct-interface-<150", j);
            }
        }
        // A11: uniform initializer at 1.10.
        if (V == 110 && t == "uniform" && global) {
            const std::size_t e = stmtEnd(j);
            int depth = 0;
            for (std::size_t q = j + 1; q < e; ++q) {
                const std::string& x = toks[q].text;
                if (x == "(" || x == "{" || x == "[") ++depth;
                else if (x == ")" || x == "}" || x == "]") --depth;
                else if (x == "=" && depth == 0) { hit("A11-uniform-init-110", j); break; }
            }
        }
        // A12: the layout keyword below 1.40 needs an extension; a
        // `location` id needs the explicit-location extension of its use.
        if (V < 140 && t == "layout" && T(sj + 1) == "(") {
            const std::set<std::string> en = extsAt(j);
            std::set<std::string> other = en;
            other.erase(kExtRect);
            if (other.empty()) {
                hit("A12-layout-keyword-<140", j);
            } else {
                std::size_t q = j + 2;
                std::vector<std::string> ids;
                while (q < n && toks[q].text != ")") {
                    if (toks[q].kind == TokKind::Ident && (T(static_cast<std::ptrdiff_t>(q) - 1) == "(" ||
                                                          T(static_cast<std::ptrdiff_t>(q) - 1) == ",")) {
                        ids.push_back(toks[q].text);
                    }
                    ++q;
                }
                std::vector<std::string> after;
                for (std::size_t r = q + 1; r < std::min(n, q + 4); ++r) after.push_back(toks[r].text);
                auto afterHas = [&](const char* w) { return std::find(after.begin(), after.end(), w) != after.end(); };
                for (const std::string& id : ids) {
                    if (id != "location") continue;
                    std::optional<std::string> grant;
                    if (afterHas("uniform")) grant = kExtExplicitUniform;
                    else if ((vertexStage && afterHas("in")) || (fragmentStage && afterHas("out"))) grant = kExtExplicitAttrib;
                    if (grant && !en.count(*grant) && !tk.uncertain) {
                        hits.push_back({"A12b-layout-id-<140", tk.line, id});
                    }
                }
                // A12c: the grammar the layout qualifier comes from (GLSL
                // 1.40 and 1.50, which the extensions that provide 'layout'
                // below 1.40 are written against) puts it in front of the
                // storage qualifier: 'layout-qualifier storage-qualifier',
                // never the reverse. Qualifiers come in any order only from
                // GLSL 4.20 or with GL_ARB_shading_language_420pack. The
                // version promotion hands the front end a later version, and
                // the front end takes qualifiers in any order without
                // checking where the layout qualifier stands, so a
                // declaration such as 'in layout(location = 0) vec4 v;' is
                // refused here. The walk goes back over the qualifiers of
                // the declaration, steps over an earlier layout(...) list
                // and stops at the first token that is not a qualifier. Like
                // the validator's other rules of this kind it stops at the
                // first #include, whose text could enable the extension.
                if (global && !en.count(kExt420Pack) && j < firstIncludeToken) {
                    std::size_t p = j;
                    while (p > 0) {
                        const std::size_t b = p - 1;
                        const std::string& bt = toks[b].text;
                        if (bt == ")") {
                            std::size_t r = b;
                            int depth = 0;
                            bool opened = false;
                            for (;;) {
                                if (toks[r].text == ")") {
                                    ++depth;
                                } else if (toks[r].text == "(" && --depth == 0) {
                                    opened = true;
                                    break;
                                }
                                if (r == 0) break;
                                --r;
                            }
                            if (opened && r >= 1 && toks[r - 1].text == "layout") {
                                p = r - 1;
                                continue;
                            }
                            break;
                        }
                        if (isStorageWord(bt)) {
                            if (!toks[b].uncertain) hit("A12c-layout-after-storage-<140", j);
                            break;
                        }
                        if (!isQualifier(bt)) break;
                        p = b;
                    }
                }
            }
        }
        // A13: a named uniform block below 1.40.
        if (V < 140 && t == "uniform" && global && K(sj + 1, TokKind::Ident) && T(sj + 2) == "{" &&
            !isType(T(sj + 1)) && T(sj + 1) != "struct") {
            hit("A13-uniform-block-<140", j, {kExtUbo});
        }
        // A14: gl_ClipDistance below 1.30.
        if (V < 130 && t == "gl_ClipDistance") hit("A14-clipdistance-<130", j);
        // D1: gl_InstanceIDARB is a vertex-shader built-in of
        // GL_ARB_draw_instanced, available only while the extension is
        // enabled by its #extension directive (no core version declares it).
        // The runtime renames it to gl_InstanceID before the front end runs,
        // which would accept it without the directive.
        if (vertexStage && t == "gl_InstanceIDARB" && j < firstIncludeToken) {
            hit("D1-instanceidarb-extension", j, {kExtDrawInstanced});
        }
        // A15: rectangle samplers after the extension was disabled.
        if (V < 140 && (t == "sampler2DRect" || t == "sampler2DRectShadow")) {
            if (!extsAt(j).count(kExtRect)) hit("A15-rect-disabled", j);
        }
        // D2: an interpolation qualifier on `varying`. GLSL 1.30 and 1.40,
        // section 4.3: the interpolation qualifiers "do not apply to the
        // deprecated storage qualifiers varying or centroid varying"; below
        // 1.30 they are not qualifiers at all. GL_EXT_gpu_shader4 adds
        // `flat varying` and `noperspective varying`, not `smooth varying`.
        // The runtime rewrites a global `varying` to `in` or `out` before the
        // front end runs, which would make the declaration legal. Later
        // versions are left to the front end.
        if (V <= 140 && t == "varying" && global && j < firstIncludeToken) {
            auto interpolationOnVarying = [&](std::size_t q) {
                const std::string& w = toks[q].text;
                if (isType(w)) return;
                if (w == "smooth") {
                    hit("D2-interpolation-varying", q);
                } else if (w == "flat" || w == "noperspective") {
                    hit("D2-interpolation-varying", q, {kExtGpuShader4});
                }
            };
            for (std::size_t q = j; q > 0 && toks[q - 1].kind == TokKind::Ident &&
                                    isVaryingQualifierWord(toks[q - 1].text); --q) {
                interpolationOnVarying(q - 1);
            }
            for (std::size_t q = j + 1; q < n && toks[q].kind == TokKind::Ident &&
                                        isVaryingQualifierWord(toks[q].text); ++q) {
                interpolationOnVarying(q);
            }
        }
        // D5: under GL_EXT_gpu_shader4, "The flat keyword cannot be used
        // together with either the noperspective or centroid keywords to
        // further qualify a single varying variable" (its change to GLSL
        // 1.10 section 4.3.6). The runtime rewrites a global `varying` to
        // `in` or `out` before the front end runs, and from GLSL 1.30 on
        // `flat centroid in` is legal there. Read where D2 reads; without the
        // extension D2 refuses `flat` on a `varying` already.
        if (V <= 140 && t == "varying" && global && j < firstIncludeToken &&
            extsAt(j).count(kExtGpuShader4)) {
            bool flat = false;
            bool centroidOrNoperspective = false;
            auto note = [&](const std::string& w) {
                flat = flat || w == "flat";
                centroidOrNoperspective =
                    centroidOrNoperspective || w == "centroid" || w == "noperspective";
            };
            for (std::size_t q = j; q > 0 && toks[q - 1].kind == TokKind::Ident &&
                                    isVaryingQualifierWord(toks[q - 1].text); --q) {
                note(toks[q - 1].text);
            }
            for (std::size_t q = j + 1; q < n && toks[q].kind == TokKind::Ident &&
                                        isVaryingQualifierWord(toks[q].text); ++q) {
                note(toks[q].text);
            }
            if (flat && centroidOrNoperspective) hit("D5-flat-centroid-noperspective", j);
        }
        // D4: in a fragment shader `varying out` declares an output only
        // under GL_EXT_gpu_shader4 (its changes to GLSL 1.10 sections 4.3 and
        // 4.3.6); no version of the language has the form otherwise. The
        // extension also says "Structures or arrays cannot be declared as
        // varying out". The runtime rewrites the pair to `out` before the
        // front end runs, and the front end takes an output array from GLSL
        // 1.30 on (a structure is refused by A10 below 1.50 and by the front
        // end), so the array is refused here.
        if (fragmentStage && t == "varying" && global && T(sj + 1) == "out" &&
            j < firstIncludeToken) {
            hit("D4-varying-out", j, {kExtGpuShader4});
            for (std::size_t q = j + 2; q < n && toks[q].text != ";" && toks[q].text != "="; ++q) {
                if (toks[q].text == "[") {
                    hit("D4b-varying-out-array", q);
                    break;
                }
            }
        }
        // A16: fragment-stage texture*Lod below 1.30.
        if (fragmentStage && V < 130 && isLodFunction(t) && T(sj + 1) == "(" && !userFunctions.count(t)) {
            hit("A16-fs-lod-<130", j, {kExtTextureLod, kExtGpuShader4});
        }
        // A17: a word GLSL 1.30 reserves, used at 1.30. Inside a layout
        // qualifier, row_major is a layout of uniform blocks and of storage
        // blocks, which their extensions provide; everywhere else the word
        // stays reserved. The rule stops at the first #include, whose text
        // could enable either extension.
        if (V == 130 && tk.kind == TokKind::Ident && isReservedWordAt130(t) && j < firstIncludeToken) {
            if (t == "row_major" && inLayoutQualifier(j)) hit("A17-reserved-130", j, {kExtUbo, kExtSsbo});
            else hit("A17-reserved-130", j);
        }
        // D3: gl_TexCoord is declared without a size. GLSL 1.10 section 7.6
        // (the same text through the 4.60 compatibility profile): "indices
        // used to subscript gl_TexCoord must either be an integral constant
        // expressions, or this array must be re-declared by the shader with a
        // size", and 4.1.9: an array indexed with a non-constant expression
        // needs its size declared before that use. The runtime replaces
        // gl_TexCoord with a sized array of its own, which takes any index.
        // A subscript naming a variable declared without `const` is not a
        // constant expression; a name the scan cannot resolve is left alone.
        if ((vertexStage || fragmentStage || geometryStage) && t == "gl_TexCoord" &&
            T(sj - 1) != "." && T(sj + 1) == "[" && j < firstSizedTexCoord &&
            j < firstIncludeToken) {
            int depth = 0;
            for (std::size_t q = j + 1; q < n; ++q) {
                const std::string& x = toks[q].text;
                if (x == "[") {
                    ++depth;
                    continue;
                }
                if (x == "]") {
                    if (--depth == 0) break;
                    continue;
                }
                const std::ptrdiff_t sq = static_cast<std::ptrdiff_t>(q);
                if (toks[q].kind != TokKind::Ident || T(sq - 1) == "." || T(sq + 1) == "(" ||
                    macros.count(x)) {
                    continue;
                }
                const DeclInfo* d = visibleDeclOf(x, q);
                if (d != nullptr && !d->isConst) {
                    hit("D3-texcoord-variable-index", j);
                    break;
                }
            }
        }
        // B tier: 1.10 only.
        if (V == 110) {
            if (isType(t) && T(sj + 1) == "[") hit("B1-array-syntax-110", j);
            if (t == "." && T(sj + 1) == "length" && T(sj + 2) == "(") hit("B2-length-110", j);
            if ((t == "out" || t == "inout") && tk.paren > 0) {
                for (std::size_t q = j + 1; q < n && toks[q].text != "," && toks[q].text != ")"; ++q) {
                    if (toks[q].text == "[") { hit("B3-outparam-array-110", j); break; }
                }
            }
            // B4: a matrix constructed from a matrix needs GLSL 1.20.
            if (isSquareOrRectMatrix(t) && T(sj + 1) == "(" && T(sj + 3) == ")" && isMatrixName(sj + 2)) {
                hit("B4-matrix-from-matrix-110", j);
            }
            // B5: arrays cannot be compared, assigned or selected whole at 1.10.
            if ((t == "==" || t == "!=" || t == "=") && isArrayName(sj - 1) && isArrayName(sj + 1) &&
                T(sj - 2) != "." && T(sj - 2) != "]" && T(sj + 2) != "[" && T(sj + 2) != "." && T(sj + 2) != "(" &&
                !isType(T(sj - 2)) && T(sj - 2) != ",") {
                hit("B5-array-op-110", j);
            }
            if (t == "?" && isArrayName(sj + 1) && T(sj + 2) == ":" && isArrayName(sj + 3) && T(sj + 4) != "[") {
                hit("B5-array-op-110", j);
            }
            if (t == "const" && tk.paren == 0) {
                std::size_t e = stmtEnd(j);
                for (std::size_t q = j + 1; q < e; ++q) if (toks[q].text == "{") { e = q; break; }
                std::size_t eq = n;
                for (std::size_t q = j + 1; q < e; ++q) if (toks[q].text == "=") { eq = q; break; }
                if (eq < e) {
                    for (std::size_t q = eq + 1; q < e; ++q) {
                        if (toks[q].kind == TokKind::Ident && T(static_cast<std::ptrdiff_t>(q) + 1) == "(" &&
                            !isType(toks[q].text)) {
                            hit("B6-const-call-110", q);
                            break;
                        }
                    }
                }
            }
        }
    }

    // C1-C3: a fragment shader statically assigns at most one of
    // gl_FragColor, gl_FragData and its user-defined outputs. GLSL 1.10
    // section 7.2 forbids assigning both built-ins; GLSL 1.30 section 7.2
    // adds the user-defined outputs and makes every such use a compile
    // error, and GL_EXT_gpu_shader4 says the same of 'varying out'. A static
    // assignment is a statement that would write the variable whether or
    // not it can run (GLSL 1.30 section 3.8): a write under 'if (false)' or
    // in a function nothing calls counts, text the preprocessor removes does
    // not. The compatibility rewrite turns both built-ins into declared
    // outputs before the front end sees the source, so only the original
    // text shows the rule broken. A write is an assignment, an increment or
    // a decrement, or an argument to an 'out' or 'inout' parameter, of the
    // variable or of an element, a swizzle or a member of it. As for every
    // rule here, a token under an undecided conditional or named by a
    // #define counts for nothing, so a write that only macro expansion
    // makes is not seen, and neither is a write after the first #include.
    // Every hit needs a write of one of the two built-ins, so a shader that
    // does not name one is left alone.
    bool namesBuiltinOutput = false;
    if (fragmentStage) {
        for (const Tok& tk : toks) {
            if (!tk.uncertain && (tk.text == "gl_FragColor" || tk.text == "gl_FragData")) {
                namesBuiltinOutput = true;
                break;
            }
        }
    }
    if (namesBuiltinOutput) {
        static const std::set<std::string> kAssignOps = {
            "=", "+=", "-=", "*=", "/=", "%=", "<<=", ">>=", "&=", "|=", "^="};
        auto at = [&](std::size_t j) -> const std::string& {
            return T(static_cast<std::ptrdiff_t>(j));
        };
        auto closeOf = [&](std::size_t open, const char* o, const char* c) {
            int depth = 0;
            for (std::size_t q = open; q < n; ++q) {
                if (toks[q].text == o) {
                    ++depth;
                } else if (toks[q].text == c && --depth == 0) {
                    return q;
                }
            }
            return n;
        };

        // User-defined outputs: global 'out' or 'inout' declarations that are
        // not blocks. A built-in redeclared with a layout (gl_FragDepth, say)
        // is not user-defined.
        std::map<std::string, std::size_t> userOutputs;
        std::set<std::size_t> outputDeclTokens;
        for (std::size_t j = 0; j < n; ++j) {
            const Tok& tk = toks[j];
            if (tk.brace != 0 || tk.paren != 0 || tk.uncertain || (tk.text != "out" && tk.text != "inout")) {
                continue;
            }
            const std::size_t e = stmtEnd(j);
            bool block = false;
            for (std::size_t q = j + 1; q < e; ++q) {
                if (toks[q].text == "{") { block = true; break; }
            }
            if (block) continue;
            std::size_t q = j + 1;
            while (q < e) {
                if (toks[q].text == "layout" && at(q + 1) == "(") {
                    q = closeOf(q + 1, "(", ")") + 1;
                } else if (isQualifier(toks[q].text) || toks[q].text == "precise") {
                    ++q;
                } else {
                    break;
                }
            }
            if (q >= e || toks[q].kind != TokKind::Ident) continue;
            if (toks[q].text == "unsigned" && at(q + 1) == "int") ++q;   // GL_EXT_gpu_shader4
            ++q;
            if (at(q) == "[") q = closeOf(q, "[", "]") + 1;
            while (q < e && toks[q].kind == TokKind::Ident) {
                const std::size_t nameIdx = q;
                ++q;
                if (at(q) == "(") break;
                while (at(q) == "[") q = closeOf(q, "[", "]") + 1;
                if (at(q) == "=") {
                    int depth = 0;
                    for (; q < e; ++q) {
                        const std::string& x = toks[q].text;
                        if (x == "(" || x == "[" || x == "{") ++depth;
                        else if (x == ")" || x == "]" || x == "}") --depth;
                        else if (x == "," && depth == 0) break;
                    }
                }
                const std::string& name = toks[nameIdx].text;
                if (name.compare(0, 3, "gl_") != 0 && !macros.count(name) && !toks[nameIdx].uncertain) {
                    userOutputs.emplace(name, nameIdx);
                    outputDeclTokens.insert(nameIdx);
                }
                if (at(q) != ",") break;
                ++q;
            }
        }
        // A name the shader also declares elsewhere (a local, a parameter, a
        // member, another global) is left out: a use of it may not be the
        // output.
        for (auto it = userOutputs.begin(); it != userOutputs.end();) {
            bool elsewhere = false;
            const auto d = decls.find(it->first);
            if (d != decls.end()) {
                for (const DeclInfo& info : d->second) {
                    if (!outputDeclTokens.count(info.index)) { elsewhere = true; break; }
                }
            }
            for (std::size_t j = 0; j < n && !elsewhere; ++j) {
                if (toks[j].text != it->first || outputDeclTokens.count(j)) continue;
                const std::ptrdiff_t sj = static_cast<std::ptrdiff_t>(j);
                const std::string& prev = T(sj - 1);
                if ((K(sj - 1, TokKind::Ident) && prev != "return" && prev != "else" && prev != "do" &&
                     prev != "case") || prev == "]") {
                    elsewhere = true;
                }
            }
            if (elsewhere) {
                it = userOutputs.erase(it);
            } else {
                ++it;
            }
        }

        // Built-in functions with 'out' parameters (GLSL 4.60 sections 8.3
        // and 8.8): name, argument count, first and last position written.
        struct BuiltinOut {
            const char* name;
            std::size_t arity;
            std::size_t first;
            std::size_t last;
        };
        static const BuiltinOut kBuiltinOut[] = {
            {"modf", 2, 1, 1}, {"frexp", 2, 1, 1}, {"uaddCarry", 3, 2, 2}, {"usubBorrow", 3, 2, 2},
            {"umulExtended", 4, 2, 3}, {"imulExtended", 4, 2, 3}};

        // The end of the variable's own element, swizzle and member selectors.
        auto postfixEnd = [&](std::size_t j) {
            std::size_t k = j + 1;
            while (k < n) {
                if (toks[k].text == "[") {
                    const std::size_t c = closeOf(k, "[", "]");
                    if (c >= n) return n;
                    k = c + 1;
                } else if (toks[k].text == "." && k + 1 < n && toks[k + 1].kind == TokKind::Ident) {
                    k += 2;
                } else {
                    break;
                }
            }
            return k;
        };
        // The variable is a whole argument of a call whose parameter there is
        // 'out' or 'inout'.
        auto isOutArgument = [&](std::size_t j, std::size_t k) {
            const std::ptrdiff_t sj = static_cast<std::ptrdiff_t>(j);
            if (!((T(sj - 1) == "(" || T(sj - 1) == ",") && (at(k) == ")" || at(k) == ","))) return false;
            const int d = toks[j].paren;
            if (d == 0) return false;
            std::ptrdiff_t p = sj - 1;
            while (p >= 0 && !(toks[static_cast<std::size_t>(p)].text == "(" &&
                               toks[static_cast<std::size_t>(p)].paren == d - 1)) {
                --p;
            }
            if (p < 1 || !K(p - 1, TokKind::Ident)) return false;
            const std::string& callee = T(p - 1);
            const std::size_t open = static_cast<std::size_t>(p);
            std::size_t arg = 0;
            for (std::size_t q = open + 1; q < j; ++q) {
                if (toks[q].text == "," && toks[q].paren == d) ++arg;
            }
            std::size_t arity = 1;
            for (std::size_t q = open + 1; q < n && !(toks[q].text == ")" && toks[q].paren == d); ++q) {
                if (toks[q].text == "," && toks[q].paren == d) ++arity;
            }
            // The shader's own functions of that name (the function table: a
            // name that follows a type): every declaration with that many
            // parameters must write the argument.
            bool declared = false;
            bool any = false;
            for (const FunctionInfo& f : functions) {
                if (!f.afterType || toks[f.name].text != callee) continue;
                declared = true;
                if (f.outParams.size() != arity) continue;
                any = true;
                if (!f.outParams[arg]) return false;
            }
            if (declared) return any;
            for (const BuiltinOut& b : kBuiltinOut) {
                if (callee == b.name) return b.arity == arity && arg >= b.first && arg <= b.last;
            }
            return false;
        };

        enum { kFragColor = 0, kFragData = 1, kUserOutput = 2 };
        bool written[3] = {false, false, false};
        int firstKind = -1;
        for (std::size_t j = 0; j < n && j < firstIncludeToken; ++j) {
            const Tok& tk = toks[j];
            if (tk.kind != TokKind::Ident || tk.uncertain) continue;
            int kind = -1;
            if (tk.text == "gl_FragColor") kind = kFragColor;
            else if (tk.text == "gl_FragData") kind = kFragData;
            else if (userOutputs.count(tk.text)) kind = kUserOutput;
            else continue;
            const std::ptrdiff_t sj = static_cast<std::ptrdiff_t>(j);
            if (T(sj - 1) == "." || macros.count(tk.text) || outputDeclTokens.count(j)) continue;
            const std::size_t k = postfixEnd(j);
            const bool write = kAssignOps.count(at(k)) != 0 || at(k) == "++" || at(k) == "--" ||
                               T(sj - 1) == "++" || T(sj - 1) == "--" || isOutArgument(j, k);
            if (!write || written[kind]) continue;
            written[kind] = true;
            if (firstKind < 0) {
                firstKind = kind;
                continue;
            }
            const int lo = std::min(firstKind, kind);
            const int hi = std::max(firstKind, kind);
            const char* rule = (lo == kFragColor && hi == kFragData) ? "C1-fragcolor-fragdata"
                             : (lo == kFragColor) ? "C2-fragcolor-user-output"
                             : "C3-fragdata-user-output";
            hits.push_back({rule, tk.line, tk.text});
        }
    }
    // E1, GLSL 1.20 and every later version, section 4.2: "Function
    // declarations (prototypes) cannot occur inside of functions; they must
    // be at global scope". GLSL 1.10 has no such rule, and its grammar takes
    // a prototype as a declaration statement. The front end compiles a 1.10
    // and a 1.20 source at the same later version, where it takes a
    // prototype inside a function, so the declared version decides here. A
    // prototype inside a body is a type (a basic type or a structure this
    // source declares), a name and a parenthesized list closed by ';': no
    // expression or other declaration has that shape. The bodies are those of
    // the scan's function table whose name no #define names. The rule stays
    // silent where the lexical view cannot vouch for that shape: a type or a
    // name that a #define names, a token under an undecided conditional, a
    // brace under one before it, a macro with a brace in its replacement
    // list, or an #include before it.
    if (V >= 120 && !braceMacroSeen) {
        std::vector<char> braceUnsure(n + 1, 0);
        bool unsure = false;
        for (std::size_t j = 0; j < n; ++j) {
            braceUnsure[j] = unsure;
            if ((toks[j].text == "{" || toks[j].text == "}") && toks[j].uncertain) unsure = true;
        }
        for (const FunctionInfo& f : functions) {
            if (f.nameIsMacro || f.bodyOpen >= n || f.bodyClose >= n) continue;
            for (std::size_t k = f.bodyOpen + 2; k + 2 < f.bodyClose; ++k) {
                if (toks[k].kind != TokKind::Ident || toks[k + 1].text != "(") continue;
                const Tok& type = toks[k - 1];
                if (!isType(type.text) || macros.count(type.text) || type.uncertain) continue;
                if (braceUnsure[k] || k >= firstIncludeToken) continue;
                std::size_t q = k + 2;
                for (int depth = 1; q < f.bodyClose; ++q) {
                    if (toks[q].text == "(") {
                        ++depth;
                    } else if (toks[q].text == ")" && --depth == 0) {
                        break;
                    }
                }
                if (q + 1 < f.bodyClose && toks[q].text == ")" && toks[q + 1].text == ";") {
                    hit("E1-local-function-declaration-120", k);
                }
            }
        }
    }
    // R1, every version, section 3.7: "Identifiers starting with "gl_" are
    // reserved for use by OpenGL, and may not be declared in a shader as either
    // a variable or a function." The compatibility rewrite renames the legacy
    // built-ins it replaces before the front end reads the text, so a function
    // the source names after one of them would reach the front end under the
    // replacement name; the source as the application handed it over decides
    // here. A function of the scan's function table that follows a type (a
    // declaration or a definition) and whose name no #define names; the hit
    // drops a name under an undecided conditional, and a name after an
    // #include is not read.
    for (const FunctionInfo& f : functions) {
        if (!f.afterType || f.nameIsMacro || f.name >= firstIncludeToken) continue;
        if (toks[f.name].text.compare(0, 3, "gl_") == 0) hit("R1-reserved-function-name", f.name);
    }
    // P1, GLSL section 3.3 at every version: '#pragma optimize(on|off)' and
    // '#pragma debug(on|off)' can only be used outside function definitions.
    // A file-scope '{' that follows the ')' of a list opened after a name
    // opens a function body; a struct, an interface block or an initializer
    // opens after a name or '='. When a macro names the token before that
    // list, the macro may have built the header, so the brace is not taken
    // for a body. Pragma tokens are never macro-expanded, so the four forms
    // are matched as written; any other pragma, or another form of these
    // two, is one the language says to ignore. The rule stays silent where
    // the lexical view cannot vouch for the braces: a pragma under an
    // undecided conditional, a brace (or the token before a file-scope
    // brace) under one before it, or a macro with a brace in its replacement
    // list or an #include before it. The function bodies are those of the
    // scan's function table whose name no #define names.
    if (!pragmaEvents.empty()) {
        std::vector<char> inBody(n + 1, 0);
        for (const FunctionInfo& f : functions) {
            if (f.nameIsMacro || f.bodyOpen >= n) continue;
            for (std::size_t k = f.bodyOpen + 1; k <= f.bodyClose && k <= n; ++k) inBody[k] = 1;
        }
        std::vector<char> braceUnsure(n + 1, 0);
        int depth = 0;
        bool unsure = false;
        for (std::size_t j = 0; j < n; ++j) {
            braceUnsure[j] = unsure;
            const Tok& tk = toks[j];
            if (tk.text == "{") {
                if (tk.uncertain) unsure = true;
                if (depth == 0 && j > 0 && toks[j - 1].uncertain) unsure = true;
                ++depth;
            } else if (tk.text == "}") {
                if (tk.uncertain) unsure = true;
                if (depth > 0) --depth;
            }
        }
        braceUnsure[n] = unsure;
        for (const PragmaEvent& e : pragmaEvents) {
            const std::vector<std::string>& w = e.words;
            const bool known = w.size() == 4 && (w[0] == "debug" || w[0] == "optimize") &&
                               w[1] == "(" && (w[2] == "on" || w[2] == "off") && w[3] == ")";
            if (!known || !e.certain || e.afterHiddenBraces) continue;
            if (inBody[e.tokenIndex] && !braceUnsure[e.tokenIndex]) {
                hits.push_back({"P1-pragma-in-function", e.line, w[0]});
            }
        }
    }
    return hits;
}

GlslFragmentBuiltinOutputUse scanGlslFragmentBuiltinOutputUse(std::string_view source)
{
    // GLSL 1.10 section 7.2 and GLSL 1.30 section 3.8: what a shader uses or
    // assigns is judged after preprocessing, so text a false conditional
    // removes is not part of the shader, and a name defined as a macro stands
    // for its replacement. The answer stays 'may be used' wherever this
    // lexical view cannot settle it.
    GlslFragmentBuiltinOutputUse use;
    std::string normalized;
    normalized.reserve(source.size());
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (source[i] == '\r' && i + 1 < source.size() && source[i + 1] == '\n') continue;
        normalized.push_back(source[i]);
    }
    const std::string clean = stripComments(normalized);
    const DeclaredVersion ver = declaredVersion(clean);
    // An ES source has GL_ES defined, which the preprocessor model reads as 0.
    if (ver.number == 100 || ver.profile == "es") return use;
    // Names the front end defines while the source does not.
    static const std::set<std::string> kFrontEndMacros = {"VULKAN", "__FILE__", "__LINE__"};
    auto builtinOf = [](const std::string& t) {
        return t == "gl_FragColor" ? 0 : (t == "gl_FragData" ? 1 : -1);
    };
    Preprocessor pp(ver.number);
    // Macros defined or undefined under an undecided conditional: whether
    // they are defined, and as what, is not known.
    std::set<std::string> undecidedMacros;
    bool used[2] = {false, false};
    // An object-like macro of the built-in's name, defined in text that is
    // certainly kept: its uses expand to other text.
    bool isMacro[2] = {false, false};
    std::vector<std::string> lines;
    {
        std::size_t pos = 0;
        while (pos <= clean.size()) {
            std::size_t eol = clean.find('\n', pos);
            if (eol == std::string::npos) eol = clean.size();
            lines.emplace_back(clean.substr(pos, eol - pos));
            if (eol == clean.size()) break;
            pos = eol + 1;
        }
    }
    for (std::size_t i = 0; i < lines.size();) {
        std::string text = lines[i];
        while (!text.empty() && text.back() == '\\' && i + 1 < lines.size()) {
            ++i;
            text.pop_back();
            text += lines[i];
        }
        ++i;
        const std::vector<RawTok> lt = lexLine(text);
        if (!lt.empty() && lt[0].text == "#") {
            const Tri st = pp.state();
            const std::string d = lt.size() > 1 ? lt[1].text : std::string();
            if (d == "if" || d == "ifdef" || d == "ifndef" || d == "elif") {
                // A test is not a use. A test of a name the front end or the
                // runtime's rewrite may define (the gl_ names among them) is
                // not decided here.
                for (std::size_t k = 2; k < lt.size(); ++k) {
                    const std::string& w = lt[k].text;
                    if (kFrontEndMacros.count(w) || undecidedMacros.count(w) || w.compare(0, 3, "gl_") == 0) {
                        return use;
                    }
                }
            } else if (st != Tri::False) {
                if (d == "include") return use;   // the text it inserts is not read here
                if ((d == "define" || d == "undef") && lt.size() > 2) {
                    const std::string& name = lt[2].text;
                    if (st != Tri::True) undecidedMacros.insert(name);
                    for (std::size_t k = 3; k < lt.size(); ++k) {
                        if (lt[k].text == "#" && k + 1 < lt.size() && lt[k + 1].text == "#") return use;
                        // A replacement list may expand into the built-in.
                        const int bodyName = builtinOf(lt[k].text);
                        if (bodyName >= 0) used[bodyName] = true;
                    }
                    const int macroName = builtinOf(name);
                    if (macroName >= 0) {
                        isMacro[macroName] = d == "define" && st == Tri::True &&
                                             !(lt.size() > 3 && lt[3].text == "(");
                    }
                } else if (d != "else" && d != "endif") {
                    for (std::size_t k = 1; k < lt.size(); ++k) {
                        const int named = builtinOf(lt[k].text);
                        if (named >= 0) used[named] = true;
                    }
                }
            }
            pp.directive(lt);
            continue;
        }
        if (pp.state() == Tri::False) continue;
        for (const RawTok& rt : lt) {
            const int named = builtinOf(rt.text);
            if (named >= 0 && !isMacro[named]) used[named] = true;
        }
    }
    use.fragColor = used[0];
    use.fragData = used[1];
    return use;
}

// The replacement list of one #define line (comments removed, continuations joined) holds a '#' directly before a
// name that is not part of a '##'.
static bool defineReplacementStringifies(const std::string& line)
{
    std::size_t p = line.find('#');
    if (p == std::string::npos) return false;
    p = line.find("define", p + 1);
    if (p == std::string::npos) return false;
    p += 6;
    while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) ++p;
    while (p < line.size() && isIdentChar(line[p])) ++p;
    if (p < line.size() && line[p] == '(') {
        const std::size_t close = line.find(')', p);
        if (close == std::string::npos) return false;
        p = close + 1;
    }
    for (std::size_t k = p; k < line.size(); ++k) {
        if (line[k] != '#') continue;
        if (k + 1 < line.size() && line[k + 1] == '#') {
            ++k;
            continue;
        }
        if (k + 1 < line.size() && isIdentStart(line[k + 1])) return true;
    }
    return false;
}

bool glslSourceUsesStringification(std::string_view source)
{
    // GLSL 4.60 section 3.3: "#define and #undef functionality are defined as is standard for C++ preprocessors",
    // the conditionals "operate as is standard for C++ preprocessors", and token pasting is the only number sign
    // based operator. A directive in a group that a false conditional skips is not processed. The model below decides
    // a conditional where the text decides it, and counts a #define under any other conditional as processed.
    std::string normalized;
    normalized.reserve(source.size());
    for (std::size_t i = 0; i < source.size(); ++i) {
        if (source[i] == '\r' && i + 1 < source.size() && source[i + 1] == '\n') continue;
        normalized.push_back(source[i]);
    }
    const std::string clean = stripComments(normalized);
    Preprocessor pp(declaredVersion(clean).number);
    std::vector<std::string> lines;
    {
        std::size_t pos = 0;
        while (pos <= clean.size()) {
            std::size_t eol = clean.find('\n', pos);
            if (eol == std::string::npos) eol = clean.size();
            lines.emplace_back(clean.substr(pos, eol - pos));
            if (eol == clean.size()) break;
            pos = eol + 1;
        }
    }
    for (std::size_t i = 0; i < lines.size();) {
        std::string text = lines[i];
        while (!text.empty() && text.back() == '\\' && i + 1 < lines.size()) {
            ++i;
            text.pop_back();
            text += lines[i];
        }
        ++i;
        const std::vector<RawTok> lt = lexLine(text);
        if (lt.empty() || lt[0].text != "#") continue;
        if (lt.size() > 1 && lt[1].text == "define" && pp.state() != Tri::False &&
            defineReplacementStringifies(text)) {
            return true;
        }
        pp.directive(lt);
    }
    return false;
}

std::string glslDeclaredVersionDiagnostic(std::string_view source, GlslDeclaredVersionStage stage)
{
    std::vector<GlslDeclaredVersionHit> hits = scanGlslDeclaredVersion(source, stage);
    if (hits.empty()) return std::string();
    const GlslDeclaredVersionHit* first = &hits[0];
    for (const auto& h : hits) if (h.line < first->line) first = &h;
    static const std::map<std::string, const char*> kText = {
        {"P1-pragma-in-function", "this pragma can only be used outside function definitions"},
        {"E1-local-function-declaration-120",
         "function declarations cannot occur inside of functions in GLSL 1.20 and later"},
        {"A1-nonsquare-110", "non-square matrix types require GLSL 1.20"},
        {"A2-intop-<130", "integer operators require GLSL 1.30 or GL_EXT_gpu_shader4"},
        {"A3-precision-<130", "precision qualifiers require GLSL 1.30"},
        {"A4-packed-<140", "the 'packed' layout requires GLSL 1.40 or GL_ARB_uniform_buffer_object"},
        {"A5-profile-token", "the 'es' profile is not valid for this version"},
        {"A6-centroid-110", "'centroid' requires GLSL 1.20 or GL_EXT_gpu_shader4"},
        {"A7-global-inout-<130", "global 'in'/'out' declarations require GLSL 1.30"},
        {"A8-int-attribute-<130", "integer vertex inputs require GLSL 1.30 or GL_EXT_gpu_shader4"},
        {"A9-vs-input-array-<150", "vertex input arrays require GLSL 1.50"},
        {"A10-struct-interface-<150", "struct-typed shader inputs and outputs require GLSL 1.50"},
        {"A11-uniform-init-110", "uniform initializers require GLSL 1.20"},
        {"A12-layout-keyword-<140", "'layout' qualifiers require GLSL 1.40 or an extension that provides them"},
        {"A12b-layout-id-<140", "the 'location' layout qualifier requires GLSL 1.40 or an explicit-location extension"},
        {"A12c-layout-after-storage-<140", "a 'layout' qualifier must come before the storage qualifier below GLSL 4.20 without GL_ARB_shading_language_420pack"},
        {"A13-uniform-block-<140", "named uniform blocks require GLSL 1.40 or GL_ARB_uniform_buffer_object"},
        {"A14-clipdistance-<130", "gl_ClipDistance requires GLSL 1.30"},
        {"D1-instanceidarb-extension", "'gl_InstanceIDARB' requires #extension GL_ARB_draw_instanced"},
        {"A15-rect-disabled", "rectangle samplers are not available after GL_ARB_texture_rectangle is disabled"},
        {"D2-interpolation-varying", "interpolation qualifiers do not apply to 'varying' (GL_EXT_gpu_shader4 allows flat and noperspective)"},
        {"D4-varying-out", "'varying out' in a fragment shader requires GL_EXT_gpu_shader4"},
        {"D4b-varying-out-array", "a 'varying out' variable cannot be an array"},
        {"A16-fs-lod-<130", "texture*Lod in a fragment shader requires GLSL 1.30, GL_ARB_shader_texture_lod or GL_EXT_gpu_shader4"},
        {"A17-reserved-130", "reserved for future use in GLSL 1.30"},
        {"D3-texcoord-variable-index", "a non-constant index into gl_TexCoord requires a sized redeclaration of gl_TexCoord before it"},
        {"D5-flat-centroid-noperspective", "'flat' cannot qualify a varying together with 'centroid' or 'noperspective' (GL_EXT_gpu_shader4)"},
        {"B1-array-syntax-110", "array type syntax requires GLSL 1.20"},
        {"B2-length-110", "'.length()' requires GLSL 1.20"},
        {"B3-outparam-array-110", "array 'out'/'inout' parameters require GLSL 1.20"},
        {"B4-matrix-from-matrix-110", "constructing a matrix from a matrix requires GLSL 1.20"},
        {"B5-array-op-110", "comparing, assigning or selecting whole arrays requires GLSL 1.20"},
        {"B6-const-call-110", "a const initializer must be a constant expression in GLSL 1.10"},
        {"R1-reserved-function-name", "identifiers starting with \"gl_\" are reserved and cannot name a function"},
        {"C1-fragcolor-fragdata", "a fragment shader may not statically assign both gl_FragColor and gl_FragData"},
        {"C2-fragcolor-user-output",
         "a fragment shader may not statically assign both gl_FragColor and a user-defined output"},
        {"C3-fragdata-user-output",
         "a fragment shader may not statically assign both gl_FragData and a user-defined output"},
    };
    auto it = kText.find(first->rule);
    std::string msg = "ERROR: 0:" + std::to_string(first->line) + ": '" + first->token + "' : " +
                      (it != kText.end() ? it->second : "not available in the declared GLSL version") +
                      " (declared #version " + std::to_string(declaredVersion(stripComments(std::string(source))).number) +
                      ", " + stageName(stage) + " shader)\n";
    return msg;
}

}  // namespace appgl
