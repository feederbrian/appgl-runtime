// Lexer and parser of ARB_vertex_program / ARB_fragment_program text.
// See AssemblyProgram.h. The grammar followed is section 2.14.2 of the
// vertex program text and section 3.11.2 of the fragment program text,
// with the additions of the three NV option profiles and the shadow
// targets where the caller accepts them.

#include "AssemblyProgram.h"

#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace appgl::assembly {

namespace {

// ---------------------------------------------------------------- tables

enum class Form : uint8_t {
    Vector, Scalar, BinScalar, Bin, Tri, Swz, Arl, Ara, Tex, Txd, Kil,
    Branch, Ret, Stack
};

enum : uint8_t {
    kVp = 1,     // ARB vertex programs
    kFp = 2,     // ARB fragment programs
    kNvVp2 = 4,  // OPTION NV_vertex_program2
    kNvVp3 = 8,  // OPTION NV_vertex_program3
    kNvFp = 16   // OPTION NV_fragment_program
};

// Modifiers of the NV fragment profile (its instruction summary table).
enum : uint8_t { kModR = 1, kModH = 2, kModX = 4, kModC = 8, kModS = 16 };
constexpr uint8_t kModAll = kModR | kModH | kModX | kModC | kModS;
constexpr uint8_t kModNoX = kModR | kModH | kModC | kModS;
constexpr uint8_t kModCS = kModC | kModS;

struct OpInfo {
    const char* name;
    Opcode op;
    Form form;
    uint8_t profiles;
    uint8_t nvFpModifiers;
};

const OpInfo kOps[] = {
    {"ABS", Opcode::ABS, Form::Vector, kVp | kFp, kModAll},
    {"ADD", Opcode::ADD, Form::Bin, kVp | kFp, kModAll},
    {"ARA", Opcode::ARA, Form::Ara, kNvVp2, 0},
    {"ARL", Opcode::ARL, Form::Arl, kVp, 0},
    {"ARR", Opcode::ARR, Form::Arl, kNvVp2, 0},
    {"BRA", Opcode::BRA, Form::Branch, kNvVp2, 0},
    {"CAL", Opcode::CAL, Form::Branch, kNvVp2, 0},
    {"CMP", Opcode::CMP, Form::Tri, kFp, kModS},
    {"COS", Opcode::COS, Form::Scalar, kFp | kNvVp2, kModNoX},
    {"DDX", Opcode::DDX, Form::Vector, kNvFp, kModNoX},
    {"DDY", Opcode::DDY, Form::Vector, kNvFp, kModNoX},
    {"DP3", Opcode::DP3, Form::Bin, kVp | kFp, kModAll},
    {"DP4", Opcode::DP4, Form::Bin, kVp | kFp, kModAll},
    {"DPH", Opcode::DPH, Form::Bin, kVp | kFp, kModAll},
    {"DST", Opcode::DST, Form::Bin, kVp | kFp, kModNoX},
    {"EX2", Opcode::EX2, Form::Scalar, kVp | kFp, kModNoX},
    {"EXP", Opcode::EXP, Form::Scalar, kVp, 0},
    {"FLR", Opcode::FLR, Form::Vector, kVp | kFp, kModAll},
    {"FRC", Opcode::FRC, Form::Vector, kVp | kFp, kModAll},
    {"KIL", Opcode::KIL, Form::Kil, kFp, 0},
    {"LG2", Opcode::LG2, Form::Scalar, kVp | kFp, kModNoX},
    {"LIT", Opcode::LIT, Form::Vector, kVp | kFp, kModNoX},
    {"LOG", Opcode::LOG, Form::Scalar, kVp, 0},
    {"LRP", Opcode::LRP, Form::Tri, kFp, kModAll},
    {"MAD", Opcode::MAD, Form::Tri, kVp | kFp, kModAll},
    {"MAX", Opcode::MAX, Form::Bin, kVp | kFp, kModAll},
    {"MIN", Opcode::MIN, Form::Bin, kVp | kFp, kModAll},
    {"MOV", Opcode::MOV, Form::Vector, kVp | kFp, kModAll},
    {"MUL", Opcode::MUL, Form::Bin, kVp | kFp, kModAll},
    {"PK2H", Opcode::PK2H, Form::Vector, kNvFp, 0},
    {"PK2US", Opcode::PK2US, Form::Vector, kNvFp, 0},
    {"PK4B", Opcode::PK4B, Form::Vector, kNvFp, 0},
    {"PK4UB", Opcode::PK4UB, Form::Vector, kNvFp, 0},
    {"POPA", Opcode::POPA, Form::Stack, kNvVp3, 0},
    {"POW", Opcode::POW, Form::BinScalar, kVp | kFp, kModNoX},
    {"PUSHA", Opcode::PUSHA, Form::Stack, kNvVp3, 0},
    {"RCC", Opcode::RCC, Form::Scalar, kNvVp2, 0},
    {"RCP", Opcode::RCP, Form::Scalar, kVp | kFp, kModNoX},
    {"RET", Opcode::RET, Form::Ret, kNvVp2, 0},
    {"RFL", Opcode::RFL, Form::Bin, kNvFp, kModNoX},
    {"RSQ", Opcode::RSQ, Form::Scalar, kVp | kFp, kModNoX},
    {"SCS", Opcode::SCS, Form::Scalar, kFp, kModS},
    {"SEQ", Opcode::SEQ, Form::Bin, kNvVp2 | kNvFp, kModAll},
    {"SFL", Opcode::SFL, Form::Bin, kNvVp2 | kNvFp, kModAll},
    {"SGE", Opcode::SGE, Form::Bin, kVp | kFp, kModAll},
    {"SGT", Opcode::SGT, Form::Bin, kNvVp2 | kNvFp, kModAll},
    {"SIN", Opcode::SIN, Form::Scalar, kFp | kNvVp2, kModNoX},
    {"SLE", Opcode::SLE, Form::Bin, kNvVp2 | kNvFp, kModAll},
    {"SLT", Opcode::SLT, Form::Bin, kVp | kFp, kModAll},
    {"SNE", Opcode::SNE, Form::Bin, kNvVp2 | kNvFp, kModAll},
    {"SSG", Opcode::SSG, Form::Vector, kNvVp2, 0},
    {"STR", Opcode::STR, Form::Bin, kNvVp2 | kNvFp, kModAll},
    {"SUB", Opcode::SUB, Form::Bin, kVp | kFp, kModAll},
    {"SWZ", Opcode::SWZ, Form::Swz, kVp | kFp, kModS},
    {"TEX", Opcode::TEX, Form::Tex, kFp | kNvVp3, kModCS},
    {"TXB", Opcode::TXB, Form::Tex, kFp | kNvVp3, kModCS},
    {"TXD", Opcode::TXD, Form::Txd, kNvFp, kModCS},
    {"TXL", Opcode::TXL, Form::Tex, kNvVp3, 0},
    {"TXP", Opcode::TXP, Form::Tex, kFp | kNvVp3, kModCS},
    {"UP2H", Opcode::UP2H, Form::Scalar, kNvFp, kModCS},
    {"UP2US", Opcode::UP2US, Form::Scalar, kNvFp, kModCS},
    {"UP4B", Opcode::UP4B, Form::Scalar, kNvFp, kModCS},
    {"UP4UB", Opcode::UP4UB, Form::Scalar, kNvFp, kModCS},
    {"X2D", Opcode::X2D, Form::Tri, kNvFp, kModNoX},
    {"XPD", Opcode::XPD, Form::Bin, kVp | kFp, kModS},
};

const OpInfo* findOp(std::string_view name) {
    for (const OpInfo& info : kOps) {
        if (name == info.name)
            return &info;
    }
    return nullptr;
}

// ----------------------------------------------------------------- lexer

enum class Tok : uint8_t {
    End, Ident, Integer, Float, Target,  // Target: 1D 2D 3D
    Semicolon, Comma, Dot, DotDot, LBracket, RBracket, LBrace, RBrace,
    Equal, Plus, Minus, LParen, RParen, Bar, Colon, Bad
};

struct Token {
    Tok type = Tok::End;
    int pos = 0;
    std::string_view text;
    double number = 0.0;
};

bool isIdentStart(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$';
}
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isIdentChar(char c) { return isIdentStart(c) || isDigit(c); }

class Lexer {
public:
    explicit Lexer(std::string_view text) : text_(text) {}

    void seek(int pos) { pos_ = pos; }
    int tell() const { return pos_; }
    // The offset of the next token.
    int peekOffset() {
        const int save = pos_;
        skipBlank();
        const int at = pos_;
        pos_ = save;
        return at;
    }

    Token next() {
        skipBlank();
        Token t;
        t.pos = pos_;
        if (pos_ >= size()) {
            t.type = Tok::End;
            return t;
        }
        const char c = text_[pos_];
        if (isIdentStart(c)) {
            int e = pos_ + 1;
            while (e < size() && isIdentChar(text_[e]))
                ++e;
            return finish(t, Tok::Ident, e);
        }
        if (isDigit(c) || (c == '.' && pos_ + 1 < size() && isDigit(text_[pos_ + 1])))
            return number(t);
        Tok type = Tok::Bad;
        int length = 1;
        switch (c) {
        case ';': type = Tok::Semicolon; break;
        case ',': type = Tok::Comma; break;
        case '.':
            if (pos_ + 1 < size() && text_[pos_ + 1] == '.') {
                type = Tok::DotDot;
                length = 2;
            } else {
                type = Tok::Dot;
            }
            break;
        case '[': type = Tok::LBracket; break;
        case ']': type = Tok::RBracket; break;
        case '{': type = Tok::LBrace; break;
        case '}': type = Tok::RBrace; break;
        case '=': type = Tok::Equal; break;
        case '+': type = Tok::Plus; break;
        case '-': type = Tok::Minus; break;
        case '(': type = Tok::LParen; break;
        case ')': type = Tok::RParen; break;
        case '|': type = Tok::Bar; break;
        case ':': type = Tok::Colon; break;
        default: break;
        }
        return finish(t, type, pos_ + length);
    }

private:
    int size() const { return static_cast<int>(text_.size()); }

    Token finish(Token t, Tok type, int end) {
        t.type = type;
        t.text = text_.substr(static_cast<size_t>(t.pos), static_cast<size_t>(end - t.pos));
        pos_ = end;
        return t;
    }

    void skipBlank() {
        while (pos_ < size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
                ++pos_;
            } else if (c == '#') {
                while (pos_ < size() && text_[pos_] != '\n' && text_[pos_] != '\r')
                    ++pos_;
            } else {
                break;
            }
        }
    }

    // <integer>, <float> and the texture targets 1D 2D 3D. A number that
    // runs into identifier characters is a bad token.
    Token number(Token t) {
        int e = pos_;
        bool isFloat = false;
        while (e < size() && isDigit(text_[e]))
            ++e;
        const int digitsEnd = e;
        if (digitsEnd == pos_ + 1 && e < size() && text_[e] == 'D' &&
            (text_[pos_] == '1' || text_[pos_] == '2' || text_[pos_] == '3') &&
            !(e + 1 < size() && isIdentChar(text_[e + 1]))) {
            return finish(t, Tok::Target, e + 1);
        }
        // A fraction, unless the dot starts a ".." range.
        if (e < size() && text_[e] == '.' && !(e + 1 < size() && text_[e + 1] == '.')) {
            // "1.x" is the integer 1 with a component suffix only when
            // no digit follows; a float needs no digit after the dot.
            int f = e + 1;
            while (f < size() && isDigit(text_[f]))
                ++f;
            const bool suffixFollows = f == e + 1 && f < size() && isIdentStart(text_[f]) &&
                                       text_[f] != 'e' && text_[f] != 'E';
            if (!suffixFollows) {
                isFloat = true;
                e = f;
            }
        }
        if (e < size() && (text_[e] == 'e' || text_[e] == 'E')) {
            int x = e + 1;
            if (x < size() && (text_[x] == '+' || text_[x] == '-'))
                ++x;
            if (x < size() && isDigit(text_[x])) {
                while (x < size() && isDigit(text_[x]))
                    ++x;
                isFloat = true;
                e = x;
            }
        }
        if (e < size() && isIdentStart(text_[e])) {
            while (e < size() && isIdentChar(text_[e]))
                ++e;
            return finish(t, Tok::Bad, e);
        }
        t = finish(t, isFloat ? Tok::Float : Tok::Integer, e);
        t.number = std::strtod(std::string(t.text).c_str(), nullptr);
        return t;
    }

    std::string_view text_;
    int pos_ = 0;
};

// ---------------------------------------------------------------- parser

enum class SymbolKind : uint8_t { Temporary, Attribute, Parameter, ParameterArray, Output, Address };

struct Symbol {
    SymbolKind kind = SymbolKind::Temporary;
    int index = 0;        // temporary, slot, parameter, address register
    int size = 0;         // ParameterArray
    int declaredAt = 0;
    bool relativelyAddressed = false;
};

struct StateItemName {
    const char* name;
    StateItem item;
};

class Parser {
public:
    Parser(ProgramKind kind, std::string_view text, const ParseOptions& options)
        : kind_(kind), text_(text), lexer_(text), options_(options), limits_(options.limits) {
        program_.kind = kind;
        // The slot numbering of AssemblyProgram.h bounds what a caller
        // may ask for: a larger limit is taken as the bound.
        auto bound = [](int& value, int most) {
            if (value > most)
                value = most;
        };
        bound(limits_.maxGenericAttributes, kMaxSlots - kGenericAttributeBase);
        bound(limits_.maxTextureCoords, kGenericAttributeBase - kVertexTexCoordBase);
        bound(limits_.maxClipPlanes, 32);
        bound(limits_.maxDrawBuffers, kMaxSlots - kResultColorBase);
    }

    ParseResult run() {
        ParseResult result;
        parseAll();
        // The counts raise the limits that are known only after the
        // whole text is scanned.
        if (!failed_)
            finishCounts();
        if (failed_) {
            result.ok = false;
            result.errorPosition = errorPosition_;
            result.errorString = errorString_;
            return result;
        }
        result.ok = true;
        result.program = std::move(program_);
        return result;
    }

private:
    bool vertex() const { return kind_ == ProgramKind::Vertex; }
    bool nvVertex() const { return program_.nvVertexProgram2 || program_.nvVertexProgram3; }
    bool nv() const { return nvVertex() || program_.nvFragmentProgram; }

    uint8_t activeProfiles() const {
        uint8_t p = vertex() ? kVp : kFp;
        if (program_.nvVertexProgram2 || program_.nvVertexProgram3)
            p |= kNvVp2;
        if (program_.nvVertexProgram3)
            p |= kNvVp3;
        if (program_.nvFragmentProgram)
            p |= kNvFp;
        return p;
    }

    // ------------------------------------------------------------ errors

    bool fail(int pos, std::string message) {
        if (!failed_) {
            failed_ = true;
            errorPosition_ = pos;
            int line = 1;
            for (int i = 0; i < pos && i < static_cast<int>(text_.size()); ++i) {
                if (text_[static_cast<size_t>(i)] == '\n')
                    ++line;
            }
            errorString_ = "line " + std::to_string(line) + ": " + message;
        }
        return false;
    }
    bool fail(const Token& t, const std::string& message) { return fail(t.pos, message); }

    // ------------------------------------------------------------ tokens

    Token peek() {
        const int save = lexer_.tell();
        Token t = lexer_.next();
        lexer_.seek(save);
        return t;
    }
    Token peek2() {
        const int save = lexer_.tell();
        lexer_.next();
        Token t = lexer_.next();
        lexer_.seek(save);
        return t;
    }
    Token take() { return lexer_.next(); }

    bool expect(Tok type, const char* what) {
        Token t = take();
        if (t.type != type)
            return fail(t, std::string("expected ") + what);
        return true;
    }
    bool accept(Tok type) {
        if (peek().type == type) {
            take();
            return true;
        }
        return false;
    }
    // ".word" where word is one of the listed identifiers: consumed only
    // when it matches, so that a component suffix is left alone.
    bool acceptDotWord(std::string_view word) {
        if (peek().type != Tok::Dot)
            return false;
        Token second = peek2();
        if (second.type != Tok::Ident || second.text != word)
            return false;
        take();
        take();
        return true;
    }
    bool expectDotWord(std::string_view& word) {
        if (!expect(Tok::Dot, "'.'"))
            return false;
        Token t = take();
        if (t.type != Tok::Ident)
            return fail(t, "expected a name after '.'");
        word = t.text;
        lastWordPos_ = t.pos;
        return true;
    }
    bool integerInBrackets(int& value, int limit, const char* what) {
        if (!expect(Tok::LBracket, "'['"))
            return false;
        if (!integer(value, limit, what))
            return false;
        return expect(Tok::RBracket, "']'");
    }
    bool integer(int& value, int limit, const char* what) {
        Token t = take();
        if (t.type != Tok::Integer)
            return fail(t, std::string("expected an integer for ") + what);
        if (t.text.size() > 9 || t.number >= limit)
            return fail(t, std::string(what) + " is out of range");
        value = static_cast<int>(t.number);
        return true;
    }
    bool optionalIndex(int& value, int limit, const char* what) {
        value = 0;
        if (peek().type != Tok::LBracket)
            return true;
        return integerInBrackets(value, limit, what);
    }

    // ----------------------------------------------------------- program

    void parseAll() {
        const std::string_view header = vertex() ? "!!ARBvp1.0" : "!!ARBfp1.0";
        // A zero byte ends the text.
        const size_t zero = text_.find('\0');
        if (zero != std::string_view::npos) {
            text_ = text_.substr(0, zero);
            lexer_ = Lexer(text_);
        }
        // Blank space and comments may come before the header.
        const int start = lexer_.peekOffset();
        const std::string_view rest = text_.substr(static_cast<size_t>(start));
        if (rest.substr(0, header.size()) != header ||
            (rest.size() > header.size() && isIdentChar(rest[header.size()]))) {
            fail(start, std::string("the program does not start with ") + std::string(header));
            return;
        }
        lexer_.seek(start + static_cast<int>(header.size()));
        bool optionsOpen = true;
        for (;;) {
            Token t = peek();
            if (t.type == Tok::End) {
                fail(t, "the program has no END");
                return;
            }
            if (t.type != Tok::Ident) {
                fail(t, "expected a statement");
                return;
            }
            if (t.text == "END") {
                take();
                break;
            }
            if (t.text == "OPTION") {
                if (!optionsOpen) {
                    fail(t, "OPTION after the first statement");
                    return;
                }
                take();
                if (!parseOption())
                    return;
                continue;
            }
            optionsOpen = false;
            if (!parseStatement())
                return;
        }
        if (failed_)
            return;
        // Labels a branch names must exist.
        for (const Label& label : program_.labels) {
            if (label.instruction < 0) {
                fail(labelUse_[label.name], "branch to the undefined label " + label.name);
                return;
            }
        }
        // A state vector may not be bound twice in an array that is read
        // through an address register (section 2.14.3.2 of the vertex text).
        for (const auto& entry : symbols_) {
            const Symbol& s = entry.second;
            if (s.kind != SymbolKind::ParameterArray || !s.relativelyAddressed)
                continue;
            for (int i = 0; i < s.size; ++i) {
                const Parameter& a = program_.parameters[static_cast<size_t>(s.index + i)];
                if (a.kind == ParameterKind::Constant)
                    continue;
                for (int j = i + 1; j < s.size; ++j) {
                    const Parameter& b = program_.parameters[static_cast<size_t>(s.index + j)];
                    if (a.kind == b.kind && a.index == b.index &&
                        (a.kind != ParameterKind::State || a.state == b.state)) {
                        fail(s.declaredAt, "a parameter is bound twice in the relatively addressed array " + entry.first);
                        return;
                    }
                }
            }
        }
        // A generic attribute and the conventional attribute it aliases
        // may not both be bound (section 2.14.3.1 of the vertex text).
        if (vertex()) {
            for (int i = 0; i < 16; ++i) {
                const uint64_t conventional = uint64_t(1) << i;
                const uint64_t generic = uint64_t(1) << (kGenericAttributeBase + i);
                if ((attributesBound_ & conventional) && (attributesBound_ & generic)) {
                    fail(attributeBoundAt_[kGenericAttributeBase + i] > attributeBoundAt_[i]
                             ? attributeBoundAt_[kGenericAttributeBase + i]
                             : attributeBoundAt_[i],
                         "vertex.attrib[" + std::to_string(i) + "] and the conventional attribute it aliases are both bound");
                    return;
                }
            }
        }
        // One texture image unit serves one target.
        // (Checked as the instructions are read.)
    }

    bool parseOption() {
        Token t = take();
        if (t.type != Tok::Ident)
            return fail(t, "expected an option name");
        const std::string_view n = t.text;
        bool known = false;
        if (vertex()) {
            if (n == "ARB_position_invariant") {
                program_.positionInvariant = true;
                known = true;
            } else if (n == "NV_vertex_program2" && options_.acceptNvVertexProgram2) {
                program_.nvVertexProgram2 = true;
                known = true;
            } else if (n == "NV_vertex_program3" && options_.acceptNvVertexProgram3) {
                program_.nvVertexProgram3 = true;
                known = true;
            }
        } else {
            FogOption fog = FogOption::None;
            PrecisionHint hint = PrecisionHint::None;
            if (n == "ARB_fog_exp")
                fog = FogOption::Exp;
            else if (n == "ARB_fog_exp2")
                fog = FogOption::Exp2;
            else if (n == "ARB_fog_linear")
                fog = FogOption::Linear;
            else if (n == "ARB_precision_hint_fastest")
                hint = PrecisionHint::Fastest;
            else if (n == "ARB_precision_hint_nicest")
                hint = PrecisionHint::Nicest;
            if (fog != FogOption::None) {
                if (program_.fog != FogOption::None && program_.fog != fog)
                    return fail(t, "two different fog options");
                program_.fog = fog;
                known = true;
            } else if (hint != PrecisionHint::None) {
                if (program_.precisionHint != PrecisionHint::None && program_.precisionHint != hint)
                    return fail(t, "two different precision hints");
                program_.precisionHint = hint;
                known = true;
            } else if (n == "NV_fragment_program" && options_.acceptNvFragmentProgram) {
                program_.nvFragmentProgram = true;
                known = true;
            } else if ((n == "ARB_draw_buffers" && options_.acceptDrawBuffers) ||
                       (n == "ATI_draw_buffers" && options_.acceptAtiDrawBuffers)) {
                program_.drawBuffersOption = true;
                known = true;
            } else if (n == "ARB_fragment_coord_origin_upper_left" && options_.acceptFragmentCoordConventions) {
                program_.fragCoordOriginUpperLeft = true;
                known = true;
            } else if (n == "ARB_fragment_coord_pixel_center_integer" &&
                       options_.acceptFragmentCoordConventions) {
                program_.fragCoordPixelCenterInteger = true;
                known = true;
            }
        }
        if (!known && n == "ARB_fragment_program_shadow" && options_.acceptFragmentProgramShadow &&
            (!vertex() || options_.acceptNvVertexProgram3)) {
            program_.shadowOption = true;
            known = true;
        }
        if (!known)
            return fail(t, "unknown option " + std::string(n));
        if (program_.nvVertexProgram2 || program_.nvVertexProgram3) {
            if (limits_.maxAddressRegisters < 2)
                limits_.maxAddressRegisters = 2;
            if (limits_.maxRelativeOffset < 255)
                limits_.maxRelativeOffset = 255;
            if (limits_.minRelativeOffset > -256)
                limits_.minRelativeOffset = -256;
        }
        return expect(Tok::Semicolon, "';' after the option");
    }

    // A mnemonic with its modifiers, or nullptr when the word is not an
    // instruction of the active profiles.
    const OpInfo* mnemonic(std::string_view word, bool& saturate, bool& condition, char& precision) const {
        saturate = false;
        condition = false;
        precision = 0;
        const uint8_t active = activeProfiles();
        if (const OpInfo* info = findOp(word))
            return (info->profiles & active) ? info : nullptr;
        std::string_view base = word;
        if (!vertex() && base.size() > 4 && base.substr(base.size() - 4) == "_SAT") {
            saturate = true;
            base = base.substr(0, base.size() - 4);
            if (const OpInfo* info = findOp(base)) {
                if (!(info->profiles & active) || info->form == Form::Kil)
                    return nullptr;
                if (program_.nvFragmentProgram && !(info->nvFpModifiers & kModS))
                    return nullptr;
                return info;
            }
        }
        if (!nv())
            return nullptr;
        if (base.size() > 1 && base.back() == 'C') {
            condition = true;
            base = base.substr(0, base.size() - 1);
        }
        const OpInfo* info = findOp(base);
        if (!info && program_.nvFragmentProgram && base.size() > 1 &&
            (base.back() == 'R' || base.back() == 'H' || base.back() == 'X')) {
            precision = base.back();
            base = base.substr(0, base.size() - 1);
            info = findOp(base);
        }
        if (!info || !(info->profiles & active))
            return nullptr;
        if (vertex()) {
            if (saturate || precision)
                return nullptr;
            if (info->form == Form::Branch || info->form == Form::Ret || info->form == Form::Stack)
                return nullptr;
            return info;
        }
        const uint8_t m = info->nvFpModifiers;
        if (condition && !(m & kModC))
            return nullptr;
        if (saturate && !(m & kModS))
            return nullptr;
        if (precision == 'R' && !(m & kModR))
            return nullptr;
        if (precision == 'H' && !(m & kModH))
            return nullptr;
        if (precision == 'X' && !(m & kModX))
            return nullptr;
        return info;
    }

    bool isReserved(std::string_view word) const {
        static const char* const kCommon[] = {"ALIAS", "ATTRIB", "END", "OPTION", "OUTPUT",
                                              "PARAM", "TEMP", "program", "result", "state"};
        for (const char* k : kCommon) {
            if (word == k)
                return true;
        }
        if (vertex()) {
            if (word == "ADDRESS" || word == "vertex")
                return true;
        } else {
            if (word == "fragment" || word == "texture")
                return true;
            if (program_.nvFragmentProgram && (word == "SHORT" || word == "LONG"))
                return true;
        }
        bool s = false, c = false;
        char p = 0;
        return mnemonic(word, s, c, p) != nullptr;
    }

    bool establishName(std::string& name, int& pos) {
        Token t = take();
        if (t.type != Tok::Ident)
            return fail(t, "expected a name");
        if (isReserved(t.text))
            return fail(t, std::string(t.text) + " is a reserved word");
        name = std::string(t.text);
        if (symbols_.count(name))
            return fail(t, name + " is declared twice");
        pos = t.pos;
        return true;
    }

    bool parseStatement() {
        Token t = take();
        const std::string_view w = t.text;
        if (w == "TEMP" || w == "ADDRESS" || w == "SHORT" || w == "LONG") {
            Token keyword = t;
            if (w == "SHORT" || w == "LONG") {
                if (!program_.nvFragmentProgram)
                    return fail(t, std::string(w) + " is not a statement");
                keyword = take();
                if (keyword.type != Tok::Ident || (keyword.text != "TEMP" && keyword.text != "OUTPUT"))
                    return fail(keyword, "expected TEMP or OUTPUT after the size");
                if (keyword.text == "OUTPUT")
                    return parseOutput();
            }
            if (keyword.text == "ADDRESS" && !vertex())
                return parseInstructionOrLabel(t);
            const bool address = keyword.text == "ADDRESS";
            for (;;) {
                std::string name;
                int pos = 0;
                if (!establishName(name, pos))
                    return false;
                Symbol s;
                s.declaredAt = pos;
                if (address) {
                    s.kind = SymbolKind::Address;
                    s.index = program_.addressRegisterCount++;
                    if (program_.addressRegisterCount > limits_.maxAddressRegisters)
                        return fail(pos, "too many address registers");
                } else {
                    s.kind = SymbolKind::Temporary;
                    s.index = program_.temporaryCount++;
                    if (program_.temporaryCount > limits_.maxTemporaries)
                        return fail(pos, "too many temporaries");
                }
                symbols_[name] = s;
                if (accept(Tok::Comma))
                    continue;
                return expect(Tok::Semicolon, "';'");
            }
        }
        if (w == "ATTRIB") {
            std::string name;
            int pos = 0;
            if (!establishName(name, pos) || !expect(Tok::Equal, "'='"))
                return false;
            Token b = take();
            if (b.type != Tok::Ident || b.text != (vertex() ? "vertex" : "fragment"))
                return fail(b, "expected an attribute binding");
            int slot = 0;
            if (!parseAttributeBinding(slot, b.pos))
                return false;
            Symbol s;
            s.kind = SymbolKind::Attribute;
            s.index = slot;
            s.declaredAt = pos;
            symbols_[name] = s;
            return expect(Tok::Semicolon, "';'");
        }
        if (w == "OUTPUT")
            return parseOutput();
        if (w == "ALIAS") {
            std::string name;
            int pos = 0;
            if (!establishName(name, pos) || !expect(Tok::Equal, "'='"))
                return false;
            Token target = take();
            if (target.type != Tok::Ident)
                return fail(target, "expected a declared name");
            auto it = symbols_.find(std::string(target.text));
            if (it == symbols_.end())
                return fail(target, std::string(target.text) + " is not declared");
            Symbol s = it->second;
            symbols_[name] = s;
            aliases_[name] = it->first;
            return expect(Tok::Semicolon, "';'");
        }
        if (w == "PARAM")
            return parseParam();
        return parseInstructionOrLabel(t);
    }

    bool parseOutput() {
        std::string name;
        int pos = 0;
        if (!establishName(name, pos) || !expect(Tok::Equal, "'='"))
            return false;
        Token b = take();
        if (b.type != Tok::Ident || b.text != "result")
            return fail(b, "expected a result binding");
        int slot = 0;
        if (!parseResultBinding(slot, b.pos))
            return false;
        Symbol s;
        s.kind = SymbolKind::Output;
        s.index = slot;
        s.declaredAt = pos;
        symbols_[name] = s;
        return expect(Tok::Semicolon, "';'");
    }

    // ---------------------------------------------------------- bindings

    bool bindAttribute(int slot, int pos) {
        if (!(attributesBound_ & (uint64_t(1) << slot))) {
            attributesBound_ |= uint64_t(1) << slot;
            attributeBoundAt_[slot] = pos;
        }
        return true;
    }

    // After "vertex" / "fragment".
    bool parseAttributeBinding(int& slot, int pos) {
        std::string_view w;
        if (!expectDotWord(w))
            return false;
        int n = 0;
        if (vertex()) {
            if (w == "position") {
                slot = kVertexPosition;
            } else if (w == "weight") {
                if (!optionalIndex(n, limits_.maxVertexUnits, "the vertex weight number"))
                    return false;
                slot = kVertexWeight;
            } else if (w == "normal") {
                slot = kVertexNormal;
            } else if (w == "color") {
                slot = kVertexColor;
                if (acceptDotWord("secondary"))
                    slot = kVertexSecondaryColor;
                else
                    acceptDotWord("primary");
            } else if (w == "fogcoord") {
                slot = kVertexFogCoord;
            } else if (w == "texcoord") {
                if (!optionalIndex(n, limits_.maxTextureCoords, "the texture coordinate number"))
                    return false;
                slot = kVertexTexCoordBase + n;
            } else if (w == "matrixindex") {
                if (!integerInBrackets(n, limits_.maxPaletteMatrices, "the matrix index number"))
                    return false;
                return fail(lastWordPos_, "vertex.matrixindex is not supported");
            } else if (w == "attrib") {
                if (!integerInBrackets(n, limits_.maxGenericAttributes, "the generic attribute number"))
                    return false;
                slot = kGenericAttributeBase + n;
            } else {
                return fail(lastWordPos_, "unknown vertex attribute " + std::string(w));
            }
        } else {
            if (w == "color") {
                slot = kFragmentColor;
                if (acceptDotWord("secondary"))
                    slot = kFragmentSecondaryColor;
                else
                    acceptDotWord("primary");
            } else if (w == "texcoord") {
                if (!optionalIndex(n, limits_.maxTextureCoords, "the texture coordinate number"))
                    return false;
                slot = kFragmentTexCoordBase + n;
            } else if (w == "fogcoord") {
                slot = kFragmentFogCoord;
            } else if (w == "position") {
                slot = kFragmentPosition;
            } else {
                return fail(lastWordPos_, "unknown fragment attribute " + std::string(w));
            }
        }
        return bindAttribute(slot, pos);
    }

    // After "result".
    bool parseResultBinding(int& slot, int pos) {
        std::string_view w;
        if (!expectDotWord(w))
            return false;
        int n = 0;
        if (vertex()) {
            if (w == "position") {
                if (program_.positionInvariant)
                    return fail(pos, "a position invariant program may not write result.position");
                slot = kResultPosition;
            } else if (w == "fogcoord") {
                slot = kResultFogCoord;
            } else if (w == "pointsize") {
                slot = kResultPointSize;
            } else if (w == "color") {
                bool back = false;
                if (acceptDotWord("back"))
                    back = true;
                else
                    acceptDotWord("front");
                bool secondary = false;
                if (acceptDotWord("secondary"))
                    secondary = true;
                else
                    acceptDotWord("primary");
                slot = back ? (secondary ? kResultBackSecondaryColor : kResultBackColor)
                            : (secondary ? kResultFrontSecondaryColor : kResultFrontColor);
            } else if (w == "texcoord") {
                if (!optionalIndex(n, limits_.maxTextureCoords, "the texture coordinate number"))
                    return false;
                slot = kResultTexCoordBase + n;
            } else if (w == "clip" && nvVertex()) {
                if (!integerInBrackets(n, limits_.maxClipPlanes, "the clip plane number"))
                    return false;
                slot = kResultClipBase + n;
            } else {
                return fail(lastWordPos_, "unknown vertex result " + std::string(w));
            }
        } else {
            if (w == "color") {
                // An indexed colour result needs the draw buffers
                // option; without it the one colour goes to every
                // draw buffer.
                if (peek().type == Tok::LBracket && !program_.drawBuffersOption)
                    return fail(peek(), "result.color[n] needs the draw buffers option");
                if (!optionalIndex(n, limits_.maxDrawBuffers, "the draw buffer number"))
                    return false;
                slot = kResultColorBase + n;
            } else if (w == "depth") {
                slot = kResultDepth;
            } else {
                return fail(lastWordPos_, "unknown fragment result " + std::string(w));
            }
        }
        return true;
    }

    bool face(uint8_t& value) {
        value = 0;
        if (acceptDotWord("back"))
            value = 1;
        else
            acceptDotWord("front");
        return true;
    }

    // After "state": one item, or the rows of a matrix. rowsAllowed says
    // whether several rows may come back (a parameter array initializer).
    bool parseState(std::vector<StateBinding>& out, bool rowsAllowed, int pos) {
        std::string_view w;
        if (!expectDotWord(w))
            return false;
        StateBinding b;
        std::string_view p;
        if (w == "material") {
            face(b.face);
            if (!expectDotWord(p))
                return false;
            if (p == "ambient") b.item = StateItem::MaterialAmbient;
            else if (p == "diffuse") b.item = StateItem::MaterialDiffuse;
            else if (p == "specular") b.item = StateItem::MaterialSpecular;
            else if (p == "emission") b.item = StateItem::MaterialEmission;
            else if (p == "shininess") b.item = StateItem::MaterialShininess;
            else return fail(lastWordPos_, "unknown material property " + std::string(p));
        } else if (w == "light") {
            if (!integerInBrackets(b.index, limits_.maxLights, "the light number") || !expectDotWord(p))
                return false;
            if (p == "ambient") b.item = StateItem::LightAmbient;
            else if (p == "diffuse") b.item = StateItem::LightDiffuse;
            else if (p == "specular") b.item = StateItem::LightSpecular;
            else if (p == "position") b.item = StateItem::LightPosition;
            else if (p == "attenuation") b.item = StateItem::LightAttenuation;
            else if (p == "half") b.item = StateItem::LightHalf;
            else if (p == "spot") {
                if (!expectDotWord(p))
                    return false;
                if (p != "direction")
                    return fail(lastWordPos_, "unknown spot property " + std::string(p));
                b.item = StateItem::LightSpotDirection;
            } else {
                return fail(lastWordPos_, "unknown light property " + std::string(p));
            }
        } else if (w == "lightmodel") {
            if (acceptDotWord("ambient")) {
                b.item = StateItem::LightModelAmbient;
            } else {
                face(b.face);
                if (!expectDotWord(p))
                    return false;
                if (p != "scenecolor")
                    return fail(lastWordPos_, "unknown light model property " + std::string(p));
                b.item = StateItem::LightModelSceneColor;
            }
        } else if (w == "lightprod") {
            if (!integerInBrackets(b.index, limits_.maxLights, "the light number"))
                return false;
            face(b.face);
            if (!expectDotWord(p))
                return false;
            if (p == "ambient") b.item = StateItem::LightProductAmbient;
            else if (p == "diffuse") b.item = StateItem::LightProductDiffuse;
            else if (p == "specular") b.item = StateItem::LightProductSpecular;
            else return fail(lastWordPos_, "unknown light product property " + std::string(p));
        } else if (w == "texgen") {
            if (!optionalIndex(b.index, limits_.maxTextureCoords, "the texture coordinate number") || !expectDotWord(p))
                return false;
            if (p == "eye") b.item = StateItem::TexGenEye;
            else if (p == "object") b.item = StateItem::TexGenObject;
            else return fail(lastWordPos_, "unknown texgen plane set " + std::string(p));
            if (!expectDotWord(p))
                return false;
            if (p == "s") b.coord = 0;
            else if (p == "t") b.coord = 1;
            else if (p == "r") b.coord = 2;
            else if (p == "q") b.coord = 3;
            else return fail(lastWordPos_, "unknown texgen coordinate " + std::string(p));
        } else if (w == "fog") {
            if (!expectDotWord(p))
                return false;
            if (p == "color") b.item = StateItem::FogColor;
            else if (p == "params") b.item = StateItem::FogParams;
            else return fail(lastWordPos_, "unknown fog property " + std::string(p));
        } else if (w == "clip") {
            if (!integerInBrackets(b.index, limits_.maxClipPlanes, "the clip plane number") || !expectDotWord(p))
                return false;
            if (p != "plane")
                return fail(lastWordPos_, "unknown clip property " + std::string(p));
            b.item = StateItem::ClipPlane;
        } else if (w == "point") {
            if (!expectDotWord(p))
                return false;
            if (p == "size") b.item = StateItem::PointSize;
            else if (p == "attenuation") b.item = StateItem::PointAttenuation;
            else return fail(lastWordPos_, "unknown point property " + std::string(p));
        } else if (w == "texenv" && !vertex()) {
            if (!optionalIndex(b.index, limits_.maxTextureUnits, "the texture unit number") || !expectDotWord(p))
                return false;
            if (p != "color")
                return fail(lastWordPos_, "unknown texenv property " + std::string(p));
            b.item = StateItem::TexEnvColor;
        } else if (w == "depth" && !vertex()) {
            if (!expectDotWord(p))
                return false;
            if (p != "range")
                return fail(lastWordPos_, "unknown depth property " + std::string(p));
            b.item = StateItem::DepthRange;
        } else if (w == "matrix") {
            b.item = StateItem::MatrixRow;
            if (!expectDotWord(p))
                return false;
            if (p == "modelview") {
                b.matrix = MatrixName::ModelView;
                if (!optionalIndex(b.index, limits_.maxVertexUnits, "the modelview matrix number"))
                    return false;
            } else if (p == "projection") {
                b.matrix = MatrixName::Projection;
            } else if (p == "mvp") {
                b.matrix = MatrixName::ModelViewProjection;
            } else if (p == "texture") {
                b.matrix = MatrixName::Texture;
                if (!optionalIndex(b.index, limits_.maxTextureCoords, "the texture matrix number"))
                    return false;
            } else if (p == "palette") {
                b.matrix = MatrixName::Palette;
                if (!integerInBrackets(b.index, limits_.maxPaletteMatrices, "the palette matrix number"))
                    return false;
            } else if (p == "program") {
                b.matrix = MatrixName::Program;
                if (!integerInBrackets(b.index, limits_.maxProgramMatrices, "the program matrix number"))
                    return false;
            } else {
                return fail(lastWordPos_, "unknown matrix " + std::string(p));
            }
            if (acceptDotWord("inverse")) b.modifier = MatrixModifier::Inverse;
            else if (acceptDotWord("transpose")) b.modifier = MatrixModifier::Transpose;
            else if (acceptDotWord("invtrans")) b.modifier = MatrixModifier::InverseTranspose;
            int first = 0, last = 3;
            if (acceptDotWord("row")) {
                if (!expect(Tok::LBracket, "'['") || !integer(first, 4, "the matrix row"))
                    return false;
                last = first;
                if (peek().type == Tok::DotDot) {
                    Token dots = take();
                    if (!rowsAllowed)
                        return fail(dots, "a row range needs a parameter array");
                    if (!integer(last, 4, "the matrix row"))
                        return false;
                    if (last < first)
                        return fail(dots, "the matrix row range runs backwards");
                }
                if (!expect(Tok::RBracket, "']'"))
                    return false;
            } else if (!rowsAllowed) {
                return fail(pos, "a whole matrix needs a parameter array");
            }
            for (int row = first; row <= last; ++row) {
                b.coord = static_cast<uint8_t>(row);
                out.push_back(b);
            }
            return true;
        } else {
            return fail(lastWordPos_, "unknown state " + std::string(w));
        }
        out.push_back(b);
        return true;
    }

    // After "program": env or local parameters.
    bool parseProgramParameters(std::vector<Parameter>& out, bool rangeAllowed) {
        std::string_view w;
        if (!expectDotWord(w))
            return false;
        Parameter p;
        int limit = 0;
        if (w == "env") {
            p.kind = ParameterKind::Environment;
            limit = limits_.maxEnvParameters;
        } else if (w == "local") {
            p.kind = ParameterKind::Local;
            limit = limits_.maxLocalParameters;
        } else {
            return fail(lastWordPos_, "expected env or local");
        }
        int first = 0;
        if (!expect(Tok::LBracket, "'['") || !integer(first, limit, "the program parameter number"))
            return false;
        int last = first;
        if (peek().type == Tok::DotDot) {
            Token dots = take();
            if (!rangeAllowed)
                return fail(dots, "a parameter range needs a parameter array");
            if (!integer(last, limit, "the program parameter number"))
                return false;
            if (last < first)
                return fail(dots, "the parameter range runs backwards");
        }
        if (!expect(Tok::RBracket, "']'"))
            return false;
        for (int i = first; i <= last; ++i) {
            p.index = i;
            out.push_back(p);
        }
        return true;
    }

    bool signedNumber(float& value) {
        bool negative = false;
        Token t = take();
        if (t.type == Tok::Minus || t.type == Tok::Plus) {
            negative = t.type == Tok::Minus;
            t = take();
        }
        if (t.type != Tok::Integer && t.type != Tok::Float)
            return fail(t, "expected a number");
        value = static_cast<float>(negative ? -t.number : t.number);
        return true;
    }

    // "{" a [, b [, c [, d]]] "}": missing components are 0, 0, 1.
    bool vectorConstant(Parameter& p) {
        p.kind = ParameterKind::Constant;
        p.value = {{0.0f, 0.0f, 0.0f, 1.0f}};
        if (!expect(Tok::LBrace, "'{'"))
            return false;
        for (int i = 0;; ++i) {
            if (i == 4)
                return fail(peek(), "a constant vector has at most four components");
            if (!signedNumber(p.value[static_cast<size_t>(i)]))
                return false;
            if (accept(Tok::Comma))
                continue;
            break;
        }
        return expect(Tok::RBrace, "'}'");
    }

    // One item of a PARAM initializer.
    bool parameterItems(std::vector<Parameter>& out, bool multiple) {
        Token t = peek();
        if (t.type == Tok::Ident && t.text == "state") {
            take();
            std::vector<StateBinding> states;
            if (!parseState(states, multiple, t.pos))
                return false;
            for (const StateBinding& s : states) {
                Parameter p;
                p.kind = ParameterKind::State;
                p.state = s;
                out.push_back(p);
            }
            return true;
        }
        if (t.type == Tok::Ident && t.text == "program") {
            take();
            return parseProgramParameters(out, multiple);
        }
        Parameter p;
        if (t.type == Tok::LBrace) {
            if (!vectorConstant(p))
                return false;
        } else if (t.type == Tok::Integer || t.type == Tok::Float || t.type == Tok::Minus || t.type == Tok::Plus) {
            float v = 0.0f;
            if (!signedNumber(v))
                return false;
            p.kind = ParameterKind::Constant;
            p.value = {{v, v, v, v}};
        } else {
            return fail(t, "expected a parameter binding");
        }
        out.push_back(p);
        return true;
    }

    static bool sameParameter(const Parameter& a, const Parameter& b) {
        if (a.kind != b.kind)
            return false;
        switch (a.kind) {
        case ParameterKind::Constant:
            return std::memcmp(a.value.data(), b.value.data(), sizeof(float) * 4) == 0;
        case ParameterKind::State:
            return a.state == b.state;
        default:
            return a.index == b.index;
        }
    }

    // The slot of a binding outside an array: one slot per distinct
    // binding.
    bool addParameter(const Parameter& p, int pos, int& index) {
        for (size_t i = 0; i < program_.parameters.size(); ++i) {
            if (!program_.parameters[i].arrayElement && sameParameter(program_.parameters[i], p)) {
                index = static_cast<int>(i);
                return true;
            }
        }
        if (static_cast<int>(program_.parameters.size()) >= limits_.maxParameters)
            return fail(pos, "too many parameter bindings");
        index = static_cast<int>(program_.parameters.size());
        program_.parameters.push_back(p);
        return true;
    }

    bool parseParam() {
        std::string name;
        int pos = 0;
        if (!establishName(name, pos))
            return false;
        Symbol s;
        s.declaredAt = pos;
        if (peek().type == Tok::LBracket) {
            take();
            int declared = -1;
            if (peek().type != Tok::RBracket) {
                Token sizeToken = peek();
                if (!integer(declared, limits_.maxParameters + 1, "the array size"))
                    return false;
                if (declared < 1)
                    return fail(sizeToken, "the array size is zero");
            }
            if (!expect(Tok::RBracket, "']'") || !expect(Tok::Equal, "'='") || !expect(Tok::LBrace, "'{'"))
                return false;
            std::vector<Parameter> items;
            for (;;) {
                if (!parameterItems(items, true))
                    return false;
                if (accept(Tok::Comma))
                    continue;
                break;
            }
            Token close = take();
            if (close.type != Tok::RBrace)
                return fail(close, "expected '}'");
            if (declared >= 0 && declared != static_cast<int>(items.size()))
                return fail(close, "the array size does not match its initializer");
            if (static_cast<int>(program_.parameters.size() + items.size()) > limits_.maxParameters)
                return fail(pos, "too many parameter bindings");
            s.kind = SymbolKind::ParameterArray;
            s.index = static_cast<int>(program_.parameters.size());
            s.size = static_cast<int>(items.size());
            for (Parameter& p : items) {
                p.arrayElement = true;
                program_.parameters.push_back(p);
            }
        } else {
            if (!expect(Tok::Equal, "'='"))
                return false;
            std::vector<Parameter> items;
            if (!parameterItems(items, false))
                return false;
            s.kind = SymbolKind::Parameter;
            if (!addParameter(items[0], pos, s.index))
                return false;
        }
        symbols_[name] = s;
        return expect(Tok::Semicolon, "';'");
    }

    // ---------------------------------------------------------- operands

    static int componentOf(char c, bool& rgba) {
        switch (c) {
        case 'x': rgba = false; return 0;
        case 'y': rgba = false; return 1;
        case 'z': rgba = false; return 2;
        case 'w': rgba = false; return 3;
        case 'r': rgba = true; return 0;
        case 'g': rgba = true; return 1;
        case 'b': rgba = true; return 2;
        case 'a': rgba = true; return 3;
        default: return -1;
        }
    }

    // The word after a dot as components: one or four of xyzw, or of
    // rgba in a fragment program, never mixed.
    bool components(const Token& t, uint8_t out[4], int& count) {
        if (t.type != Tok::Ident || (t.text.size() != 1 && t.text.size() != 4))
            return fail(t, "expected one or four components");
        bool firstRgba = false;
        for (size_t i = 0; i < t.text.size(); ++i) {
            bool rgba = false;
            const int c = componentOf(t.text[i], rgba);
            if (c < 0 || (rgba && vertex()))
                return fail(t, "bad component selection " + std::string(t.text));
            if (i == 0)
                firstRgba = rgba;
            else if (rgba != firstRgba)
                return fail(t, "xyzw and rgba are mixed in " + std::string(t.text));
            out[i] = static_cast<uint8_t>(c);
        }
        count = static_cast<int>(t.text.size());
        return true;
    }

    bool swizzleSuffix(SourceOperand& o, bool scalarRequired, bool bareAllowed, int operandPos) {
        if (peek().type != Tok::Dot) {
            if (scalarRequired && !bareAllowed)
                return fail(operandPos, "a scalar operand needs one component");
            o.scalar = scalarRequired;
            return true;
        }
        take();
        Token t = take();
        uint8_t c[4] = {0, 1, 2, 3};
        int count = 0;
        if (!components(t, c, count))
            return false;
        if (count == 1) {
            o.swizzle = {{c[0], c[0], c[0], c[0]}};
            o.scalar = scalarRequired;
        } else {
            if (scalarRequired)
                return fail(t, "a scalar operand needs one component");
            o.swizzle = {{c[0], c[1], c[2], c[3]}};
        }
        return true;
    }

    bool writeMask(uint8_t& mask) {
        mask = 0xf;
        if (peek().type != Tok::Dot)
            return true;
        take();
        Token t = take();
        if (t.type != Tok::Ident || t.text.empty() || t.text.size() > 4)
            return fail(t, "expected a write mask");
        mask = 0;
        int previous = -1;
        bool firstRgba = false;
        for (size_t i = 0; i < t.text.size(); ++i) {
            bool rgba = false;
            const int c = componentOf(t.text[i], rgba);
            if (c < 0 || (rgba && vertex()) || c <= previous || (i > 0 && rgba != firstRgba))
                return fail(t, "bad write mask " + std::string(t.text));
            if (i == 0)
                firstRgba = rgba;
            previous = c;
            mask = static_cast<uint8_t>(mask | (1u << c));
        }
        return true;
    }

    static ConditionRule conditionRule(std::string_view w) {
        if (w == "EQ") return ConditionRule::EQ;
        if (w == "GE") return ConditionRule::GE;
        if (w == "GT") return ConditionRule::GT;
        if (w == "LE") return ConditionRule::LE;
        if (w == "LT") return ConditionRule::LT;
        if (w == "NE") return ConditionRule::NE;
        if (w == "TR") return ConditionRule::TR;
        if (w == "FL") return ConditionRule::FL;
        return ConditionRule::None;
    }

    // <ccTest>: a rule and an optional swizzle.
    bool conditionTest(ConditionRule& rule, std::array<uint8_t, 4>& swizzle) {
        Token t = take();
        rule = t.type == Tok::Ident ? conditionRule(t.text) : ConditionRule::None;
        if (rule == ConditionRule::None)
            return fail(t, "expected a condition rule");
        if (peek().type == Tok::Dot) {
            take();
            Token s = take();
            uint8_t c[4] = {0, 1, 2, 3};
            int count = 0;
            if (!components(s, c, count))
                return false;
            if (count == 1)
                swizzle = {{c[0], c[0], c[0], c[0]}};
            else
                swizzle = {{c[0], c[1], c[2], c[3]}};
        }
        return true;
    }

    bool optionalConditionMask(ConditionRule& rule, std::array<uint8_t, 4>& swizzle) {
        if (!nv() || peek().type != Tok::LParen)
            return true;
        take();
        if (!conditionTest(rule, swizzle))
            return false;
        return expect(Tok::RParen, "')'");
    }

    const Symbol* lookup(const Token& t) {
        if (t.type != Tok::Ident)
            return nullptr;
        auto it = symbols_.find(std::string(t.text));
        return it == symbols_.end() ? nullptr : &it->second;
    }

    bool markArrayRelative(std::string name) {
        auto alias = aliases_.find(name);
        if (alias != aliases_.end())
            name = alias->second;
        symbols_[name].relativelyAddressed = true;
        return true;
    }

    // name "[" index "]" of a parameter array.
    bool arrayElement(const Token& nameToken, const Symbol& array, SourceOperand& o) {
        if (!expect(Tok::LBracket, "'['"))
            return false;
        o.file = RegisterFile::Parameter;
        Token t = take();
        if (t.type == Tok::Integer) {
            if (t.text.size() > 9 || t.number >= array.size)
                return fail(t, "the array index is out of bounds");
            o.index = array.index + static_cast<int>(t.number);
            return expect(Tok::RBracket, "']'");
        }
        const Symbol* reg = lookup(t);
        if (!vertex() || !reg || reg->kind != SymbolKind::Address)
            return fail(t, "expected an array index or an address register");
        o.relative = true;
        o.index = array.index;
        o.arraySize = array.size;
        o.addressRegister = reg->index;
        o.addressComponent = 0;
        if (peek().type == Tok::Dot) {
            take();
            Token c = take();
            bool rgba = false;
            const int component = c.type == Tok::Ident && c.text.size() == 1 ? componentOf(c.text[0], rgba) : -1;
            if (component < 0 || rgba || (component != 0 && !nvVertex()))
                return fail(c, "bad address register component");
            o.addressComponent = static_cast<uint8_t>(component);
        } else if (!nvVertex()) {
            return fail(t, "the address register needs the component x");
        }
        Token sign = peek();
        if (sign.type == Tok::Plus || sign.type == Tok::Minus) {
            take();
            Token n = take();
            if (n.type != Tok::Integer || n.text.size() > 9)
                return fail(n, "expected an integer offset");
            const int offset = sign.type == Tok::Minus ? -static_cast<int>(n.number) : static_cast<int>(n.number);
            if (offset > limits_.maxRelativeOffset || offset < limits_.minRelativeOffset)
                return fail(n, "the relative offset is out of range");
            o.addressOffset = offset;
        }
        markArrayRelative(std::string(nameToken.text));
        return expect(Tok::RBracket, "']'");
    }

    // One source operand. scalarRequired: the instruction reads one
    // component. noSuffix: the SWZ source takes no swizzle.
    bool source(SourceOperand& o, bool scalarRequired, bool noSuffix = false) {
        Token t = take();
        if (t.type == Tok::Minus || t.type == Tok::Plus) {
            o.negate = t.type == Tok::Minus;
            t = take();
        }
        bool closeBar = false;
        if (t.type == Tok::Bar) {
            if (!nv())
                return fail(t, "unexpected '|'");
            o.absolute = true;
            closeBar = true;
            t = take();
            if (t.type == Tok::Minus || t.type == Tok::Plus)
                t = take();
        }
        const int operandPos = t.pos;
        bool bareScalarAllowed = false;
        if (t.type == Tok::Integer || t.type == Tok::Float) {
            Parameter p;
            p.kind = ParameterKind::Constant;
            const float v = static_cast<float>(t.number);
            p.value = {{v, v, v, v}};
            o.file = RegisterFile::Parameter;
            if (!addParameter(p, t.pos, o.index))
                return false;
            bareScalarAllowed = nv();
        } else if (t.type == Tok::LBrace) {
            lexer_.seek(t.pos);
            Parameter p;
            if (!vectorConstant(p))
                return false;
            o.file = RegisterFile::Parameter;
            if (!addParameter(p, t.pos, o.index))
                return false;
        } else if (t.type == Tok::Ident && t.text == (vertex() ? "vertex" : "fragment")) {
            o.file = RegisterFile::Attribute;
            if (!parseAttributeBinding(o.index, t.pos))
                return false;
        } else if (t.type == Tok::Ident && t.text == "state") {
            std::vector<StateBinding> states;
            if (!parseState(states, false, t.pos))
                return false;
            Parameter p;
            p.kind = ParameterKind::State;
            p.state = states[0];
            o.file = RegisterFile::Parameter;
            if (!addParameter(p, t.pos, o.index))
                return false;
        } else if (t.type == Tok::Ident && t.text == "program") {
            std::vector<Parameter> items;
            if (!parseProgramParameters(items, false))
                return false;
            o.file = RegisterFile::Parameter;
            if (!addParameter(items[0], t.pos, o.index))
                return false;
        } else if (const Symbol* s = lookup(t)) {
            switch (s->kind) {
            case SymbolKind::Temporary:
                o.file = RegisterFile::Temporary;
                o.index = s->index;
                break;
            case SymbolKind::Attribute:
                o.file = RegisterFile::Attribute;
                o.index = s->index;
                break;
            case SymbolKind::Parameter:
                o.file = RegisterFile::Parameter;
                o.index = s->index;
                break;
            case SymbolKind::ParameterArray: {
                const Symbol array = *s;
                if (!arrayElement(t, array, o))
                    return false;
                break;
            }
            case SymbolKind::Output:
                return fail(t, "a result may not be read");
            case SymbolKind::Address:
                return fail(t, "an address register may not be read here");
            }
        } else {
            if (t.type == Tok::Ident)
                return fail(t, std::string(t.text) + " is not declared");
            return fail(t, "expected an operand");
        }
        if (o.file == RegisterFile::Attribute)
            program_.attributesRead |= uint64_t(1) << o.index;
        if (noSuffix) {
            if (peek().type == Tok::Dot)
                return fail(peek(), "this operand takes no component selection");
        } else if (!swizzleSuffix(o, scalarRequired, bareScalarAllowed, operandPos)) {
            return false;
        }
        if (closeBar && !expect(Tok::Bar, "'|'"))
            return false;
        return true;
    }

    bool destination(DestOperand& d) {
        Token t = take();
        if (t.type == Tok::Ident && t.text == "result") {
            d.file = RegisterFile::Result;
            if (!parseResultBinding(d.index, t.pos))
                return false;
        } else if (const Symbol* s = lookup(t)) {
            if (s->kind == SymbolKind::Temporary) {
                d.file = RegisterFile::Temporary;
                d.index = s->index;
            } else if (s->kind == SymbolKind::Output) {
                d.file = RegisterFile::Result;
                d.index = s->index;
            } else {
                return fail(t, std::string(t.text) + " may not be written");
            }
        } else {
            if (t.type == Tok::Ident)
                return fail(t, std::string(t.text) + " is not declared");
            return fail(t, "expected a destination");
        }
        if (d.file == RegisterFile::Result)
            program_.resultsWritten |= uint64_t(1) << d.index;
        if (!writeMask(d.writeMask))
            return false;
        return optionalConditionMask(d.conditionRule, d.conditionSwizzle);
    }

    // The address register destination of ARL, ARR, ARA.
    bool addressDestination(DestOperand& d) {
        Token t = take();
        const Symbol* s = lookup(t);
        if (!s || s->kind != SymbolKind::Address)
            return fail(t, "expected an address register");
        d.file = RegisterFile::Address;
        d.index = s->index;
        if (nvVertex()) {
            if (!writeMask(d.writeMask))
                return false;
            return optionalConditionMask(d.conditionRule, d.conditionSwizzle);
        }
        // Without the NV profile the mask is exactly ".x".
        if (!expect(Tok::Dot, "'.x' after the address register"))
            return false;
        Token c = take();
        if (c.type != Tok::Ident || c.text != "x")
            return fail(c, "the address register is written through .x only");
        d.writeMask = 1;
        return true;
    }

    bool addressSource(SourceOperand& o) {
        Token t = take();
        const Symbol* s = lookup(t);
        if (!s || s->kind != SymbolKind::Address)
            return fail(t, "expected an address register");
        o.file = RegisterFile::Address;
        o.index = s->index;
        if (peek().type == Tok::Dot)
            return fail(peek(), "this operand takes no component selection");
        return true;
    }

    bool comma() { return expect(Tok::Comma, "','"); }

    bool textureTarget(Instruction& inst) {
        Token t = take();
        if (t.type != Tok::Ident || t.text != "texture")
            return fail(t, "expected texture");
        if (!optionalIndex(inst.textureUnit, limits_.maxTextureImageUnits, "the texture image unit"))
            return false;
        if (!comma())
            return false;
        Token target = take();
        const std::string_view w = target.text;
        TextureTarget value = TextureTarget::None;
        if (target.type == Tok::Target) {
            value = w == "1D" ? TextureTarget::Tex1D : w == "2D" ? TextureTarget::Tex2D : TextureTarget::Tex3D;
        } else if (target.type == Tok::Ident) {
            if (w == "CUBE") value = TextureTarget::Cube;
            else if (w == "RECT") value = TextureTarget::Rect;
            else if (program_.shadowOption && w == "SHADOW1D") value = TextureTarget::Shadow1D;
            else if (program_.shadowOption && w == "SHADOW2D") value = TextureTarget::Shadow2D;
            else if (program_.shadowOption && w == "SHADOWRECT") value = TextureTarget::ShadowRect;
        }
        if (value == TextureTarget::None)
            return fail(target, "unknown texture target");
        inst.textureTarget = value;
        for (const TextureUse& use : program_.textures) {
            if (use.unit == inst.textureUnit) {
                if (use.target != value)
                    return fail(target, "texture image unit " + std::to_string(use.unit) + " is used with two targets");
                return true;
            }
        }
        program_.textures.push_back(TextureUse{inst.textureUnit, value});
        return true;
    }

    bool swzSelectors(SourceOperand& o) {
        bool firstRgba = false;
        bool haveSet = false;
        for (int i = 0; i < 4; ++i) {
            if (!comma())
                return false;
            Token t = take();
            bool negative = false;
            if (t.type == Tok::Minus || t.type == Tok::Plus) {
                negative = t.type == Tok::Minus;
                t = take();
            }
            uint8_t selector = 0;
            if (t.type == Tok::Integer && t.text == "0") {
                selector = kSelectZero;
            } else if (t.type == Tok::Integer && t.text == "1") {
                selector = kSelectOne;
            } else {
                bool rgba = false;
                const int c = t.type == Tok::Ident && t.text.size() == 1 ? componentOf(t.text[0], rgba) : -1;
                if (c < 0 || (rgba && vertex()) || (haveSet && rgba != firstRgba))
                    return fail(t, "bad extended swizzle selector");
                firstRgba = rgba;
                haveSet = true;
                selector = static_cast<uint8_t>(c);
            }
            o.swizzle[static_cast<size_t>(i)] = selector;
            if (negative)
                o.swzNegate = static_cast<uint8_t>(o.swzNegate | (1u << i));
        }
        return true;
    }

    int labelIndex(std::string_view name) {
        for (size_t i = 0; i < program_.labels.size(); ++i) {
            if (program_.labels[i].name == name)
                return static_cast<int>(i);
        }
        Label label;
        label.name = std::string(name);
        program_.labels.push_back(label);
        return static_cast<int>(program_.labels.size() - 1);
    }

    bool parseInstructionOrLabel(const Token& first) {
        bool saturate = false, condition = false;
        char precision = 0;
        const OpInfo* info = mnemonic(first.text, saturate, condition, precision);
        if (!info) {
            // A label of the NV vertex profile: "name:".
            if (vertex() && nvVertex() && first.type == Tok::Ident && peek().type == Tok::Colon &&
                !isReserved(first.text)) {
                take();
                const int index = labelIndex(first.text);
                if (program_.labels[static_cast<size_t>(index)].instruction >= 0)
                    return fail(first, "the label " + std::string(first.text) + " is defined twice");
                program_.labels[static_cast<size_t>(index)].instruction = static_cast<int>(program_.instructions.size());
                return true;
            }
            return fail(first, "unknown instruction " + std::string(first.text));
        }
        Instruction inst;
        inst.op = info->op;
        inst.saturate = saturate;
        inst.updatesCondition = condition;
        inst.precision = precision;
        inst.textOffset = first.pos;
        bool ok = true;
        switch (info->form) {
        case Form::Vector:
            ok = destination(inst.dst) && comma() && source(inst.src[0], false);
            inst.srcCount = 1;
            break;
        case Form::Scalar:
            ok = destination(inst.dst) && comma() && source(inst.src[0], true);
            inst.srcCount = 1;
            break;
        case Form::BinScalar:
            ok = destination(inst.dst) && comma() && source(inst.src[0], true) && comma() && source(inst.src[1], true);
            inst.srcCount = 2;
            break;
        case Form::Bin:
            ok = destination(inst.dst) && comma() && source(inst.src[0], false) && comma() && source(inst.src[1], false);
            inst.srcCount = 2;
            break;
        case Form::Tri:
            ok = destination(inst.dst) && comma() && source(inst.src[0], false) && comma() &&
                 source(inst.src[1], false) && comma() && source(inst.src[2], false);
            inst.srcCount = 3;
            break;
        case Form::Swz:
            ok = destination(inst.dst) && comma() && source(inst.src[0], false, true) && swzSelectors(inst.src[0]);
            inst.srcCount = 1;
            break;
        case Form::Arl:
            ok = addressDestination(inst.dst) && comma() &&
                 source(inst.src[0], !nvVertex());
            inst.srcCount = 1;
            break;
        case Form::Ara:
            ok = addressDestination(inst.dst) && comma() && addressSource(inst.src[0]);
            inst.srcCount = 1;
            break;
        case Form::Tex:
            ok = destination(inst.dst) && comma() && source(inst.src[0], false) && comma() && textureTarget(inst);
            inst.srcCount = 1;
            break;
        case Form::Txd:
            ok = destination(inst.dst) && comma() && source(inst.src[0], false) && comma() &&
                 source(inst.src[1], false) && comma() && source(inst.src[2], false) && comma() && textureTarget(inst);
            inst.srcCount = 3;
            break;
        case Form::Kil: {
            Token t = peek();
            if (program_.nvFragmentProgram && t.type == Tok::Ident && !lookup(t) &&
                conditionRule(t.text) != ConditionRule::None) {
                ok = conditionTest(inst.conditionRule, inst.conditionSwizzle);
            } else {
                ok = source(inst.src[0], false);
                inst.srcCount = 1;
            }
            break;
        }
        case Form::Branch: {
            Token label = take();
            if (label.type != Tok::Ident)
                return fail(label, "expected a label");
            inst.branchLabel = labelIndex(label.text);
            if (!labelUse_.count(std::string(label.text)))
                labelUse_[std::string(label.text)] = label.pos;
            ok = optionalConditionMask(inst.conditionRule, inst.conditionSwizzle);
            break;
        }
        case Form::Ret:
            ok = optionalConditionMask(inst.conditionRule, inst.conditionSwizzle);
            break;
        case Form::Stack:
            if (info->op == Opcode::PUSHA) {
                ok = addressSource(inst.src[0]);
                inst.srcCount = 1;
            } else {
                Token t = take();
                const Symbol* s = lookup(t);
                if (!s || s->kind != SymbolKind::Address)
                    return fail(t, "expected an address register");
                inst.dst.file = RegisterFile::Address;
                inst.dst.index = s->index;
                // The whole register is restored: a mask is .xyzw.
                Token maskToken = peek2();
                if (peek().type == Tok::Dot) {
                    if (!writeMask(inst.dst.writeMask))
                        return false;
                    if (inst.dst.writeMask != 0xf)
                        return fail(maskToken, "POPA writes the whole address register");
                }
                ok = optionalConditionMask(inst.dst.conditionRule, inst.dst.conditionSwizzle);
            }
            break;
        }
        if (!ok)
            return false;
        if (!expect(Tok::Semicolon, "';'"))
            return false;
        program_.instructions.push_back(inst);
        if (static_cast<int>(program_.instructions.size()) > limits_.maxInstructions)
            return fail(first, "too many instructions");
        return true;
    }

    // ------------------------------------------------------------ counts

    static bool isTexInstruction(Opcode op) {
        return op == Opcode::TEX || op == Opcode::TXB || op == Opcode::TXP || op == Opcode::TXD ||
               op == Opcode::TXL || op == Opcode::KIL;
    }

    void finishCounts() {
        Program& p = program_;
        p.instructionCount = static_cast<int>(p.instructions.size());
        p.parameterCount = static_cast<int>(p.parameters.size());
        int attributes = 0;
        for (int i = 0; i < kMaxSlots; ++i) {
            if (attributesBound_ & (uint64_t(1) << i))
                ++attributes;
        }
        p.attributeCount = attributes;
        // Uniform slots: every binding the lowered text cannot spell as
        // a literal, and every element of an array.
        int slots = 0;
        for (Parameter& parameter : p.parameters) {
            if (parameter.kind != ParameterKind::Constant || parameter.arrayElement)
                parameter.uniformSlot = slots++;
        }
        p.uniformSlotCount = slots;
        if (p.kind != ProgramKind::Fragment)
            return;
        // Texture indirections, section 3.11.6 of the fragment text: a
        // new node starts at a texture instruction whose coordinate was
        // computed in the current node, or whose result temporary was
        // read or written earlier in the current node.
        std::vector<bool> written(static_cast<size_t>(p.temporaryCount) + 1, false);
        std::vector<bool> touched(static_cast<size_t>(p.temporaryCount) + 1, false);
        int indirections = 1;
        for (const Instruction& inst : p.instructions) {
            const bool tex = isTexInstruction(inst.op);
            if (tex)
                ++p.texInstructionCount;
            else
                ++p.aluInstructionCount;
            const bool dstTemp = inst.dst.file == RegisterFile::Temporary && inst.op != Opcode::KIL;
            if (tex) {
                bool dependent = false;
                for (int i = 0; i < inst.srcCount; ++i) {
                    const SourceOperand& s = inst.src[static_cast<size_t>(i)];
                    if (s.file == RegisterFile::Temporary && written[static_cast<size_t>(s.index)])
                        dependent = true;
                }
                if (dstTemp && touched[static_cast<size_t>(inst.dst.index)])
                    dependent = true;
                if (dependent) {
                    ++indirections;
                    written.assign(written.size(), false);
                    touched.assign(touched.size(), false);
                }
            } else {
                for (int i = 0; i < inst.srcCount; ++i) {
                    const SourceOperand& s = inst.src[static_cast<size_t>(i)];
                    if (s.file == RegisterFile::Temporary)
                        touched[static_cast<size_t>(s.index)] = true;
                }
                if (dstTemp)
                    touched[static_cast<size_t>(inst.dst.index)] = true;
            }
            if (dstTemp)
                written[static_cast<size_t>(inst.dst.index)] = true;
        }
        p.texIndirectionCount = p.texInstructionCount > 0 ? indirections : 0;
        // A limit that is known only once the whole text is scanned is
        // reported at the length of the text.
        const int end = static_cast<int>(text_.size());
        if (p.texIndirectionCount > limits_.maxTexIndirections)
            fail(end, "too many texture indirections");
        else if (p.texInstructionCount > limits_.maxTexInstructions)
            fail(end, "too many texture instructions");
        else if (p.aluInstructionCount > limits_.maxAluInstructions)
            fail(end, "too many arithmetic instructions");
    }

    ProgramKind kind_;
    std::string_view text_;
    Lexer lexer_;
    ParseOptions options_;
    Limits limits_;
    Program program_;
    std::unordered_map<std::string, Symbol> symbols_;
    std::unordered_map<std::string, std::string> aliases_;
    std::unordered_map<std::string, int> labelUse_;
    uint64_t attributesBound_ = 0;
    int attributeBoundAt_[kMaxSlots] = {};
    int lastWordPos_ = 0;
    bool failed_ = false;
    int errorPosition_ = -1;
    std::string errorString_;
};

}  // namespace

Limits defaultLimits(ProgramKind kind) {
    Limits limits;
    if (kind == ProgramKind::Fragment)
        limits.maxAddressRegisters = 0;
    return limits;
}

const char* opcodeName(Opcode op) {
    for (const OpInfo& info : kOps) {
        if (info.op == op)
            return info.name;
    }
    return "?";
}

ParseResult parseProgram(ProgramKind kind, std::string_view text, const ParseOptions& options) {
    Parser parser(kind, text, options);
    ParseResult result = parser.run();
    return result;
}

}  // namespace appgl::assembly
