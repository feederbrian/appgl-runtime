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

bool isPrecisionWord(const std::string& t) {
    return t == "lowp" || t == "mediump" || t == "highp" || t == "precision";
}

bool isLodFunction(const std::string& t) {
    static const std::set<std::string> k = {
        "texture1DLod", "texture1DProjLod", "texture2DLod", "texture2DProjLod", "texture3DLod",
        "texture3DProjLod", "textureCubeLod", "shadow1DLod", "shadow2DLod", "shadow1DProjLod",
        "shadow2DProjLod"};
    return k.count(t) != 0;
}

constexpr const char* kExtGpuShader4 = "GL_EXT_gpu_shader4";
constexpr const char* kExtMesaInt = "GL_MESA_shader_integer_functions";
constexpr const char* kExtExplicitAttrib = "GL_ARB_explicit_attrib_location";
constexpr const char* kExtExplicitUniform = "GL_ARB_explicit_uniform_location";
constexpr const char* kExtUbo = "GL_ARB_uniform_buffer_object";
constexpr const char* kExtRect = "GL_ARB_texture_rectangle";
constexpr const char* kExtTextureLod = "GL_ARB_shader_texture_lod";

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

    Preprocessor pp(V);
    std::vector<Tok> toks;
    std::vector<ExtEvent> extEvents;
    std::set<std::string> macros;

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
        if (!lt.empty() && lt[0].text == "#") {
            Preprocessor::Result r = pp.directive(lt);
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

    // Names declared with a type keyword, with the scope they were declared
    // in: a name inside a parameter list belongs to the body that follows.
    // A use resolves to the closest enclosing declaration made before it.
    struct DeclInfo {
        std::size_t index;
        int scope;
        bool isArray;
        bool isMatrix;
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
        const int basePar = toks[nameIdx].paren;
        std::size_t cur = nameIdx;
        while (cur < n) {
            const bool arr = typeIsArray || T(static_cast<std::ptrdiff_t>(cur) + 1) == "[";
            decls[toks[cur].text].push_back({cur, scopeOf(cur), arr, isSquareOrRectMatrix(tname)});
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
            }
        }
        // A13: a named uniform block below 1.40.
        if (V < 140 && t == "uniform" && global && K(sj + 1, TokKind::Ident) && T(sj + 2) == "{" &&
            !isType(T(sj + 1)) && T(sj + 1) != "struct") {
            hit("A13-uniform-block-<140", j, {kExtUbo});
        }
        // A14: gl_ClipDistance below 1.30.
        if (V < 130 && t == "gl_ClipDistance") hit("A14-clipdistance-<130", j);
        // A15: rectangle samplers after the extension was disabled.
        if (V < 140 && (t == "sampler2DRect" || t == "sampler2DRectShadow")) {
            if (!extsAt(j).count(kExtRect)) hit("A15-rect-disabled", j);
        }
        // A16: fragment-stage texture*Lod below 1.30.
        if (fragmentStage && V < 130 && isLodFunction(t) && T(sj + 1) == "(" && !userFunctions.count(t)) {
            hit("A16-fs-lod-<130", j, {kExtTextureLod, kExtGpuShader4});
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
    return hits;
}

std::string glslDeclaredVersionDiagnostic(std::string_view source, GlslDeclaredVersionStage stage)
{
    std::vector<GlslDeclaredVersionHit> hits = scanGlslDeclaredVersion(source, stage);
    if (hits.empty()) return std::string();
    const GlslDeclaredVersionHit* first = &hits[0];
    for (const auto& h : hits) if (h.line < first->line) first = &h;
    static const std::map<std::string, const char*> kText = {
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
        {"A13-uniform-block-<140", "named uniform blocks require GLSL 1.40 or GL_ARB_uniform_buffer_object"},
        {"A14-clipdistance-<130", "gl_ClipDistance requires GLSL 1.30"},
        {"A15-rect-disabled", "rectangle samplers are not available after GL_ARB_texture_rectangle is disabled"},
        {"A16-fs-lod-<130", "texture*Lod in a fragment shader requires GLSL 1.30, GL_ARB_shader_texture_lod or GL_EXT_gpu_shader4"},
        {"B1-array-syntax-110", "array type syntax requires GLSL 1.20"},
        {"B2-length-110", "'.length()' requires GLSL 1.20"},
        {"B3-outparam-array-110", "array 'out'/'inout' parameters require GLSL 1.20"},
        {"B4-matrix-from-matrix-110", "constructing a matrix from a matrix requires GLSL 1.20"},
        {"B5-array-op-110", "comparing, assigning or selecting whole arrays requires GLSL 1.20"},
        {"B6-const-call-110", "a const initializer must be a constant expression in GLSL 1.10"},
    };
    auto it = kText.find(first->rule);
    std::string msg = "ERROR: 0:" + std::to_string(first->line) + ": '" + first->token + "' : " +
                      (it != kText.end() ? it->second : "not available in the declared GLSL version") +
                      " (declared #version " + std::to_string(declaredVersion(stripComments(std::string(source))).number) +
                      ", " + stageName(stage) + " shader)\n";
    return msg;
}

}  // namespace appgl
