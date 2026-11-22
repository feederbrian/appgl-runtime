// Lowering of a parsed ARB_vertex_program / ARB_fragment_program text to
// the text of one GLSL shader. See AssemblyProgram.h.
//
// The shader is written against the compatibility built-ins of GLSL
// 1.30 (gl_Vertex, gl_Color, gl_TexCoord, ftransform, gl_FragData ...),
// which the existing compile path already carries to the back end.
// Every register is a vec4 local of main, every instruction a block
// that evaluates its operands, computes one vec4 and stores it through
// the write mask. Bindings that are not literal constants read one
// uniform vec4 array, whose elements the program object fills in the
// order of Parameter::uniformSlot.
//
// Choices where the program text leaves a value undefined:
//   - temporaries, address registers and the condition register start
//     at LowerOptions::undefinedValue; a result starts at (0, 0, 0, 1);
//   - a relative address outside its array is clamped to the array;
//   - SCS writes 0 to z and w, XPD and RFL write 1 to w;
//   - LIT and POW take 0 to the power 0 as 1; RSQ and LOG read |x|;
//   - the precision suffixes of the NV fragment profile are ignored;
//   - a shadow lookup returns (r, r, r, 1), and a shadow lookup of a unit
//     in LowerOptions::plainShadowUnits is a lookup of the plain target.

#include "AssemblyProgram.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace appgl::assembly {

namespace {

const char kComponent[4] = {'x', 'y', 'z', 'w'};

std::string number(int v) {
    return std::to_string(v);
}

// A float literal that reads back as the same value.
std::string literal(float v) {
    if (std::isnan(v))
        return "uintBitsToFloat(0x7fc00000u)";
    if (std::isinf(v))
        return v > 0 ? "uintBitsToFloat(0x7f800000u)" : "uintBitsToFloat(0xff800000u)";
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.9g", static_cast<double>(v));
    std::string s(buffer);
    if (s.find_first_of(".e") == std::string::npos)
        s += ".0";
    if (s[0] == '-')
        s = "(" + s + ")";
    return s;
}

std::string maskLetters(uint8_t mask) {
    std::string s;
    for (int i = 0; i < 4; ++i) {
        if (mask & (1u << i))
            s += kComponent[i];
    }
    return s;
}

const char* samplerType(TextureTarget target) {
    switch (target) {
    case TextureTarget::Tex1D: return "sampler1D";
    case TextureTarget::Tex2D: return "sampler2D";
    case TextureTarget::Tex3D: return "sampler3D";
    case TextureTarget::Cube: return "samplerCube";
    case TextureTarget::Rect: return "sampler2DRect";
    case TextureTarget::Shadow1D: return "sampler1DShadow";
    case TextureTarget::Shadow2D: return "sampler2DShadow";
    case TextureTarget::ShadowRect: return "sampler2DRectShadow";
    case TextureTarget::None: break;
    }
    return nullptr;
}

bool isShadow(TextureTarget target) {
    return target == TextureTarget::Shadow1D || target == TextureTarget::Shadow2D ||
           target == TextureTarget::ShadowRect;
}

bool isRect(TextureTarget target) {
    return target == TextureTarget::Rect || target == TextureTarget::ShadowRect;
}

// The target without the comparison: SHADOW1D reads as 1D, SHADOW2D as 2D
// and SHADOWRECT as RECT.
TextureTarget plainTarget(TextureTarget target) {
    switch (target) {
    case TextureTarget::Shadow1D: return TextureTarget::Tex1D;
    case TextureTarget::Shadow2D: return TextureTarget::Tex2D;
    case TextureTarget::ShadowRect: return TextureTarget::Rect;
    default: break;
    }
    return target;
}

bool isBranch(Opcode op) {
    return op == Opcode::BRA || op == Opcode::CAL || op == Opcode::RET;
}

constexpr int kCallDepth = 8;
constexpr int kAddressStackDepth = 8;

class Lowering {
public:
    Lowering(const Program& program, const LowerOptions& options)
        : p_(program), options_(options), vertex_(program.kind == ProgramKind::Vertex) {}

    LoweredProgram run() {
        LoweredProgram out;
        scan();
        std::string body;
        if (!emitBody(body)) {
            out.error = error_;
            return out;
        }
        std::string text = options_.versionLine + "\n";
        bool rect = false;
        for (const TextureUse& use : p_.textures)
            rect = rect || isRect(use.target);
        if (rect)
            text += "#extension GL_ARB_texture_rectangle : enable\n";
        // Generic attribute n is input n: the index the program text
        // names is the location, so the shader states it.
        const uint64_t genericMask =
            vertex_ ? (p_.attributesRead >> (kGenericAttributeBase + 1)) : 0;
        if (genericMask != 0)
            text += "#extension GL_ARB_explicit_attrib_location : enable\n";
        if (!vertex_ && (p_.fragCoordOriginUpperLeft || p_.fragCoordPixelCenterInteger)) {
            // The two options are the two layout qualifiers of the
            // shading language's window position.
            text += "#extension GL_ARB_fragment_coord_conventions : enable\n";
            text += "layout(";
            if (p_.fragCoordOriginUpperLeft)
                text += p_.fragCoordPixelCenterInteger ? "origin_upper_left, " : "origin_upper_left";
            if (p_.fragCoordPixelCenterInteger)
                text += "pixel_center_integer";
            text += ") in vec4 gl_FragCoord;\n";
        }
        if (p_.uniformSlotCount > 0) {
            out.parameterUniform = uniformName();
            out.parameterUniformSize = p_.uniformSlotCount;
            text += "uniform vec4 " + uniformName() + "[" + number(p_.uniformSlotCount) + "];\n";
        }
        if (!vertex_) {
            // The colour clamp the draw sets; the epilogue applies it.
            out.colorClampUniform = kColorClampUniform;
            text += std::string("uniform int ") + kColorClampUniform + ";\n";
        }
        for (const TextureUse& use : p_.textures) {
            const TextureTarget target = loweredTarget(use.unit, use.target);
            const char* type = samplerType(target);
            if (!type) {
                out.error = "a texture unit without a target";
                return out;
            }
            LoweredSampler sampler;
            sampler.unit = use.unit;
            sampler.target = target;
            sampler.uniformName = samplerName(use.unit);
            text += std::string("uniform ") + type + " " + sampler.uniformName + ";\n";
            out.samplers.push_back(sampler);
        }
        if (vertex_) {
            // vertex.attrib[0] is the position; the others are inputs
            // of their own.
            for (int n = 1; n < kMaxSlots - kGenericAttributeBase; ++n) {
                if (!(p_.attributesRead & (uint64_t(1) << (kGenericAttributeBase + n))))
                    continue;
                out.genericAttributes.push_back(n);
                out.genericAttributeNames.push_back(genericName(n));
                text += "layout(location = " + number(n) + ") in vec4 " + genericName(n) + ";\n";
            }
        }
        text += helpers();
        text += "void main()\n{\n";
        text += body;
        text += "}\n";
        if (vertex_) {
            out.writesPointSize = (results_ & (uint64_t(1) << kResultPointSize)) != 0;
            out.clipResultsWritten = static_cast<unsigned>(results_ >> kResultClipBase);
        } else {
            out.writesDepth = (results_ & (uint64_t(1) << kResultDepth)) != 0;
        }
        out.glsl = std::move(text);
        out.ok = true;
        return out;
    }

private:
    const Program& p_;
    const LowerOptions& options_;
    const bool vertex_;
    std::string error_;
    bool usesCondition_ = false;
    bool usesAddressStack_ = false;
    bool hasBranches_ = false;
    bool needLit_ = false;
    bool needPow_ = false;
    bool needLog_ = false;
    bool needRcc_ = false;
    bool needHalfDecode_ = false;
    bool needHalfEncode_ = false;
    uint64_t results_ = 0;

    // The target the lookups of a unit are written with: a shadow target
    // of a unit in LowerOptions::plainShadowUnits takes its plain target.
    TextureTarget loweredTarget(int unit, TextureTarget target) const {
        if (isShadow(target) && unit >= 0 && unit < 64 &&
            (options_.plainShadowUnits & (std::uint64_t(1) << unit)) != 0)
            return plainTarget(target);
        return target;
    }

    std::string uniformName() const { return vertex_ ? "appgl_asm_vp" : "appgl_asm_fp"; }
    std::string samplerName(int unit) const {
        return std::string(vertex_ ? "appgl_asm_vtex" : "appgl_asm_tex") + number(unit);
    }
    static std::string genericName(int n) { return "appgl_asm_attr" + number(n); }

    bool fail(const Instruction& in, const char* what) {
        error_ = std::string(opcodeName(in.op)) + ": " + what;
        return false;
    }

    void scan() {
        results_ = p_.resultsWritten;
        for (const Instruction& in : p_.instructions) {
            if (in.updatesCondition || in.conditionRule != ConditionRule::None ||
                in.dst.conditionRule != ConditionRule::None)
                usesCondition_ = true;
            if (in.dst.file == RegisterFile::Result)
                results_ |= uint64_t(1) << in.dst.index;
            switch (in.op) {
            case Opcode::BRA: case Opcode::CAL: case Opcode::RET: hasBranches_ = true; break;
            case Opcode::PUSHA: case Opcode::POPA: usesAddressStack_ = true; break;
            case Opcode::LIT: needLit_ = true; break;
            case Opcode::POW: needPow_ = true; break;
            case Opcode::LOG: needLog_ = true; break;
            case Opcode::RCC: needRcc_ = true; break;
            case Opcode::UP2H: needHalfDecode_ = true; break;
            case Opcode::PK2H: needHalfEncode_ = true; break;
            default: break;
            }
        }
    }

    std::string helpers() const {
        std::string h;
        if (needLit_) {
            h += "vec4 appgl_asm_lit(vec4 a)\n{\n"
                 "    float y = max(a.y, 0.0);\n"
                 "    float w = clamp(a.w, -127.999, 127.999);\n"
                 "    float s = 0.0;\n"
                 "    if (a.x > 0.0)\n"
                 "        s = (y == 0.0 && w >= 0.0) ? ((w == 0.0) ? 1.0 : 0.0) : pow(y, w);\n"
                 "    return vec4(1.0, max(a.x, 0.0), s, 1.0);\n}\n";
        }
        if (needPow_) {
            h += "float appgl_asm_pow(float x, float y)\n{\n"
                 "    if (y == 0.0)\n        return 1.0;\n"
                 "    if (x == 0.0 && y > 0.0)\n        return 0.0;\n"
                 "    return pow(x, y);\n}\n";
        }
        if (needLog_) {
            h += "vec4 appgl_asm_log(float x)\n{\n"
                 "    float m = abs(x);\n"
                 "    float e = floor(log2(m));\n"
                 "    return vec4(e, m * exp2(-e), log2(m), 1.0);\n}\n";
        }
        if (needRcc_) {
            h += "float appgl_asm_rcc(float x)\n{\n"
                 "    float r = 1.0 / x;\n"
                 "    float m = clamp(abs(r), 5.42101e-20, 1.884467e+19);\n"
                 "    return r < 0.0 ? -m : m;\n}\n";
        }
        if (needHalfDecode_) {
            h += "float appgl_asm_half(uint h)\n{\n"
                 "    uint e = (h >> 10u) & 31u;\n"
                 "    uint m = h & 1023u;\n"
                 "    float s = (h & 32768u) != 0u ? -1.0 : 1.0;\n"
                 "    if (e == 0u)\n        return s * float(m) * exp2(-24.0);\n"
                 "    if (e == 31u)\n"
                 "        return uintBitsToFloat(((h & 32768u) << 16u) | 0x7f800000u | (m << 13u));\n"
                 "    return s * (1.0 + float(m) / 1024.0) * exp2(float(e) - 15.0);\n}\n";
        }
        if (needHalfEncode_) {
            h += "uint appgl_asm_to_half(float f)\n{\n"
                 "    uint b = floatBitsToUint(f);\n"
                 "    uint s = (b >> 16u) & 32768u;\n"
                 "    int e = int((b >> 23u) & 255u) - 112;\n"
                 "    uint m = b & 0x7fffffu;\n"
                 "    if (e >= 31)\n"
                 "        return s | 0x7c00u | ((e == 143 && m != 0u) ? 512u : 0u);\n"
                 "    if (e <= 0) {\n"
                 "        if (e < -10)\n            return s;\n"
                 "        m |= 0x800000u;\n"
                 "        uint shift = uint(14 - e);\n"
                 "        return s | ((m >> shift) + ((m >> (shift - 1u)) & 1u));\n"
                 "    }\n"
                 "    return (s | (uint(e) << 10u) | (m >> 13u)) + ((m >> 12u) & 1u);\n}\n";
        }
        return h;
    }

    // ------------------------------------------------------------ operands

    std::string attribute(int slot) const {
        if (vertex_) {
            if (slot >= kGenericAttributeBase)
                return slot == kGenericAttributeBase ? "gl_Vertex" : genericName(slot - kGenericAttributeBase);
            if (slot >= kVertexTexCoordBase)
                return "gl_MultiTexCoord" + number(slot - kVertexTexCoordBase);
            switch (slot) {
            case kVertexPosition: return "gl_Vertex";
            case kVertexWeight: return "vec4(1.0, 0.0, 0.0, 0.0)";
            case kVertexNormal: return "vec4(gl_Normal, 1.0)";
            case kVertexColor: return "gl_Color";
            case kVertexSecondaryColor: return "gl_SecondaryColor";
            case kVertexFogCoord: return "vec4(gl_FogCoord, 0.0, 0.0, 1.0)";
            default: return "vec4(0.0, 0.0, 0.0, 1.0)";
            }
        }
        if (slot >= kFragmentTexCoordBase)
            return "gl_TexCoord[" + number(slot - kFragmentTexCoordBase) + "]";
        switch (slot) {
        case kFragmentPosition: return "gl_FragCoord";
        case kFragmentColor: return "gl_Color";
        case kFragmentSecondaryColor: return "gl_SecondaryColor";
        case kFragmentFogCoord: return "vec4(gl_FogFragCoord, 0.0, 0.0, 1.0)";
        default: return "vec4(0.0, 0.0, 0.0, 1.0)";
        }
    }

    std::string parameter(const SourceOperand& s) const {
        const Parameter& first = p_.parameters[static_cast<size_t>(s.index)];
        if (s.relative) {
            const int last = s.arraySize > 0 ? s.arraySize - 1 : 0;
            return uniformName() + "[" + number(first.uniformSlot) + " + clamp(a" + number(s.addressRegister) + "." +
                   kComponent[s.addressComponent & 3] + " + (" + number(s.addressOffset) + "), 0, " + number(last) +
                   ")]";
        }
        if (first.uniformSlot >= 0)
            return uniformName() + "[" + number(first.uniformSlot) + "]";
        return "vec4(" + literal(first.value[0]) + ", " + literal(first.value[1]) + ", " + literal(first.value[2]) +
               ", " + literal(first.value[3]) + ")";
    }

    // The vec4 an operand reads, after its swizzle, |x| and sign.
    std::string operand(const SourceOperand& s) const {
        std::string e;
        switch (s.file) {
        case RegisterFile::Temporary: e = "t" + number(s.index); break;
        case RegisterFile::Attribute: e = attribute(s.index); break;
        case RegisterFile::Parameter: e = parameter(s); break;
        case RegisterFile::Address: e = "vec4(a" + number(s.index) + ")"; break;
        default: e = "vec4(0.0)"; break;
        }
        bool identity = s.swzNegate == 0;
        bool plain = s.swzNegate == 0;
        for (int i = 0; i < 4; ++i) {
            identity = identity && s.swizzle[static_cast<size_t>(i)] == i;
            plain = plain && s.swizzle[static_cast<size_t>(i)] < 4;
        }
        if (!identity && plain) {
            e += ".";
            for (int i = 0; i < 4; ++i)
                e += kComponent[s.swizzle[static_cast<size_t>(i)]];
        } else if (!identity) {
            // SWZ: a component, 0 or 1, each with its own sign.
            std::string built = "vec4(";
            for (int i = 0; i < 4; ++i) {
                const uint8_t sel = s.swizzle[static_cast<size_t>(i)];
                std::string c;
                if (sel == kSelectZero)
                    c = "0.0";
                else if (sel == kSelectOne)
                    c = "1.0";
                else
                    c = e + "." + kComponent[sel & 3];
                if (s.swzNegate & (1u << i))
                    c = "-" + c;
                built += c;
                built += i < 3 ? ", " : ")";
            }
            e = built;
        }
        if (s.absolute)
            e = "abs(" + e + ")";
        if (s.negate)
            e = "(-" + e + ")";
        return e;
    }

    static std::string test(ConditionRule rule, char component) {
        const std::string c = std::string("cc.") + component;
        switch (rule) {
        case ConditionRule::EQ: return "(" + c + " == 0.0)";
        case ConditionRule::GE: return "(" + c + " >= 0.0)";
        case ConditionRule::GT: return "(" + c + " > 0.0)";
        case ConditionRule::LE: return "(" + c + " <= 0.0)";
        case ConditionRule::LT: return "(" + c + " < 0.0)";
        case ConditionRule::NE: return "(" + c + " != 0.0)";
        case ConditionRule::FL: return "false";
        case ConditionRule::TR: case ConditionRule::None: break;
        }
        return "true";
    }

    static std::string tests(ConditionRule rule, const std::array<uint8_t, 4>& swizzle) {
        std::string s = "bvec4(";
        for (int i = 0; i < 4; ++i) {
            s += test(rule, kComponent[swizzle[static_cast<size_t>(i)] & 3]);
            s += i < 3 ? ", " : ")";
        }
        return s;
    }

    // ------------------------------------------------------------ textures

    bool texture(const Instruction& in, std::string& e) {
        const TextureTarget target = loweredTarget(in.textureUnit, in.textureTarget);
        const std::string s = samplerName(in.textureUnit);
        std::string coord, grad;
        switch (target) {
        case TextureTarget::Tex1D: coord = "a.x"; grad = "x"; break;
        case TextureTarget::Tex2D: case TextureTarget::Rect: coord = "a.xy"; grad = "xy"; break;
        case TextureTarget::Tex3D: case TextureTarget::Cube: coord = "a.xyz"; grad = "xyz"; break;
        case TextureTarget::Shadow1D: coord = "vec3(a.x, 0.0, a.z)"; grad = "x"; break;
        case TextureTarget::Shadow2D: case TextureTarget::ShadowRect: coord = "a.xyz"; grad = "xy"; break;
        case TextureTarget::None: return fail(in, "no texture target");
        }
        const bool rect = isRect(target);
        const bool cube = target == TextureTarget::Cube;
        const std::string projected = target == TextureTarget::Tex1D ? "a.xw" : "a";
        switch (in.op) {
        case Opcode::TEX:
            e = (vertex_ && !rect) ? "textureLod(" + s + ", " + coord + ", 0.0)" : "texture(" + s + ", " + coord + ")";
            break;
        case Opcode::TXP:
            if (cube)
                e = vertex_ ? "textureLod(" + s + ", " + coord + ", 0.0)" : "texture(" + s + ", " + coord + ")";
            else if (vertex_ && !rect)
                e = "textureProjLod(" + s + ", " + projected + ", 0.0)";
            else
                e = "textureProj(" + s + ", " + projected + ")";
            break;
        case Opcode::TXB:
            if (rect)
                e = "texture(" + s + ", " + coord + ")";
            else if (vertex_)
                e = "textureLod(" + s + ", " + coord + ", a.w)";
            else
                e = "texture(" + s + ", " + coord + ", a.w)";
            break;
        case Opcode::TXL:
            e = rect ? "texture(" + s + ", " + coord + ")" : "textureLod(" + s + ", " + coord + ", a.w)";
            break;
        case Opcode::TXD:
            e = "textureGrad(" + s + ", " + coord + ", b." + grad + ", c." + grad + ")";
            break;
        default:
            return fail(in, "not a texture instruction");
        }
        if (isShadow(target))
            e = "vec4(vec3(" + e + "), 1.0)";
        return true;
    }

    // -------------------------------------------------------- instructions

    // The masked store of v, and of the condition register behind it.
    void store(const Instruction& in, bool integer, const std::string& pad, std::string& out) const {
        const DestOperand& d = in.dst;
        std::string target;
        switch (d.file) {
        case RegisterFile::Temporary: target = "t" + number(d.index); break;
        case RegisterFile::Result: target = "r" + number(d.index); break;
        case RegisterFile::Address: target = "a" + number(d.index); break;
        default: break;
        }
        const bool conditional = d.conditionRule != ConditionRule::None;
        const std::string value = integer ? "vec4(v)" : "v";
        if (conditional) {
            out += pad + "bvec4 k = " + tests(d.conditionRule, d.conditionSwizzle) + ";\n";
            for (int i = 0; i < 4; ++i) {
                if (!(d.writeMask & (1u << i)))
                    continue;
                const char c = kComponent[i];
                out += pad + "if (k." + c + ") {";
                if (!target.empty())
                    out += std::string(" ") + target + "." + c + " = v." + c + ";";
                if (in.updatesCondition)
                    out += std::string(" cc.") + c + " = " + value + "." + c + ";";
                out += " }\n";
            }
            return;
        }
        const std::string mask = maskLetters(d.writeMask);
        if (mask.empty())
            return;
        const std::string sel = d.writeMask == 0xf ? std::string() : "." + mask;
        if (!target.empty())
            out += pad + target + sel + " = v" + sel + ";\n";
        if (in.updatesCondition)
            out += pad + "cc" + sel + " = " + value + sel + ";\n";
    }

    bool emitInstruction(const Instruction& in, const std::string& pad, std::string& out) {
        const std::string inner = pad + "    ";
        out += pad + "{\n";
        bool integer = false;
        std::string e;
        const bool addressSource = in.op == Opcode::ARA || in.op == Opcode::PUSHA;
        if (!addressSource) {
            static const char* const names[3] = {"a", "b", "c"};
            for (int i = 0; i < in.srcCount; ++i)
                out += inner + "vec4 " + names[i] + " = " + operand(in.src[static_cast<size_t>(i)]) + ";\n";
        }
        switch (in.op) {
        case Opcode::ABS: e = "abs(a)"; break;
        case Opcode::ADD: e = "a + b"; break;
        case Opcode::SUB: e = "a - b"; break;
        case Opcode::MUL: e = "a * b"; break;
        case Opcode::MAD: e = "a * b + c"; break;
        case Opcode::MIN: e = "min(a, b)"; break;
        case Opcode::MAX: e = "max(a, b)"; break;
        case Opcode::MOV: case Opcode::SWZ: e = "a"; break;
        case Opcode::FLR: e = "floor(a)"; break;
        case Opcode::FRC: e = "fract(a)"; break;
        case Opcode::CMP: e = "mix(c, b, lessThan(a, vec4(0.0)))"; break;
        case Opcode::LRP: e = "a * b + (vec4(1.0) - a) * c"; break;
        case Opcode::DP3: e = "vec4(dot(a.xyz, b.xyz))"; break;
        case Opcode::DP4: e = "vec4(dot(a, b))"; break;
        case Opcode::DPH: e = "vec4(dot(a.xyz, b.xyz) + b.w)"; break;
        case Opcode::DST: e = "vec4(1.0, a.y * b.y, a.z, b.w)"; break;
        case Opcode::EX2: e = "vec4(exp2(a.x))"; break;
        case Opcode::LG2: e = "vec4(log2(a.x))"; break;
        case Opcode::EXP: e = "vec4(exp2(floor(a.x)), fract(a.x), exp2(a.x), 1.0)"; break;
        case Opcode::LOG: e = "appgl_asm_log(a.x)"; break;
        case Opcode::LIT: e = "appgl_asm_lit(a)"; break;
        case Opcode::POW: e = "vec4(appgl_asm_pow(a.x, b.x))"; break;
        case Opcode::RCP: e = "vec4(1.0 / a.x)"; break;
        case Opcode::RCC: e = "vec4(appgl_asm_rcc(a.x))"; break;
        case Opcode::RSQ: e = "vec4(inversesqrt(abs(a.x)))"; break;
        case Opcode::SIN: e = "vec4(sin(a.x))"; break;
        case Opcode::COS: e = "vec4(cos(a.x))"; break;
        case Opcode::SCS: e = "vec4(cos(a.x), sin(a.x), 0.0, 0.0)"; break;
        case Opcode::SEQ: e = "vec4(equal(a, b))"; break;
        case Opcode::SNE: e = "vec4(notEqual(a, b))"; break;
        case Opcode::SGE: e = "vec4(greaterThanEqual(a, b))"; break;
        case Opcode::SGT: e = "vec4(greaterThan(a, b))"; break;
        case Opcode::SLE: e = "vec4(lessThanEqual(a, b))"; break;
        case Opcode::SLT: e = "vec4(lessThan(a, b))"; break;
        case Opcode::SFL: e = "vec4(0.0)"; break;
        case Opcode::STR: e = "vec4(1.0)"; break;
        case Opcode::SSG: e = "sign(a)"; break;
        case Opcode::XPD: e = "vec4(cross(a.xyz, b.xyz), 1.0)"; break;
        case Opcode::RFL: e = "vec4(2.0 * dot(a.xyz, b.xyz) / dot(a.xyz, a.xyz) * a.xyz - b.xyz, 1.0)"; break;
        case Opcode::X2D:
            e = "(a.xyxy + vec4(b.x * c.x + b.y * c.y, b.x * c.z + b.y * c.w, "
                "b.x * c.x + b.y * c.y, b.x * c.z + b.y * c.w))";
            break;
        case Opcode::DDX: e = "dFdx(a)"; break;
        case Opcode::DDY: e = "dFdy(a)"; break;
        case Opcode::PK2H:
            e = "vec4(uintBitsToFloat(appgl_asm_to_half(a.x) | (appgl_asm_to_half(a.y) << 16u)))";
            break;
        case Opcode::PK2US:
            out += inner + "uvec2 q = uvec2(floor(clamp(a.xy, 0.0, 1.0) * 65535.0 + 0.5));\n";
            e = "vec4(uintBitsToFloat(q.x | (q.y << 16u)))";
            break;
        case Opcode::PK4UB:
            out += inner + "uvec4 q = uvec4(floor(clamp(a, 0.0, 1.0) * 255.0 + 0.5));\n";
            e = "vec4(uintBitsToFloat(q.x | (q.y << 8u) | (q.z << 16u) | (q.w << 24u)))";
            break;
        case Opcode::PK4B:
            out += inner + "uvec4 q = uvec4(floor(clamp(a, -128.0 / 127.0, 1.0) * 127.0 + 128.5));\n";
            e = "vec4(uintBitsToFloat(q.x | (q.y << 8u) | (q.z << 16u) | (q.w << 24u)))";
            break;
        case Opcode::UP2H:
            out += inner + "uint q = floatBitsToUint(a.x);\n";
            e = "vec2(appgl_asm_half(q & 65535u), appgl_asm_half(q >> 16u)).xyxy";
            break;
        case Opcode::UP2US:
            out += inner + "uint q = floatBitsToUint(a.x);\n";
            e = "(vec2(float(q & 65535u), float(q >> 16u)) / 65535.0).xyxy";
            break;
        case Opcode::UP4UB:
            out += inner + "uint q = floatBitsToUint(a.x);\n";
            e = "vec4(float(q & 255u), float((q >> 8u) & 255u), float((q >> 16u) & 255u), float(q >> 24u)) / 255.0";
            break;
        case Opcode::UP4B:
            out += inner + "uint q = floatBitsToUint(a.x);\n";
            e = "(vec4(float(q & 255u), float((q >> 8u) & 255u), float((q >> 16u) & 255u), float(q >> 24u)) - "
                "vec4(128.0)) / 127.0";
            break;
        case Opcode::TEX: case Opcode::TXB: case Opcode::TXD: case Opcode::TXL: case Opcode::TXP:
            if (!texture(in, e))
                return false;
            break;
        case Opcode::KIL:
            if (in.srcCount == 1)
                out += inner + "if (any(lessThan(a, vec4(0.0)))) discard;\n";
            else
                out += inner + "if (any(" + tests(in.conditionRule, in.conditionSwizzle) + ")) discard;\n";
            out += pad + "}\n";
            return true;
        case Opcode::ARL: integer = true; e = "ivec4(floor(a))"; break;
        case Opcode::ARR: integer = true; e = "ivec4(floor(a + vec4(0.5)))"; break;
        case Opcode::ARA: {
            integer = true;
            const std::string r = "a" + number(in.src[0].index);
            e = "ivec4(" + r + ".x + " + r + ".z, " + r + ".y + " + r + ".w, " + r + ".x + " + r + ".z, " + r +
                ".y + " + r + ".w)";
            break;
        }
        case Opcode::PUSHA:
            out += inner + "if (asp < " + number(kAddressStackDepth) + ") astack[asp++] = a" +
                   number(in.src[0].index) + ";\n";
            out += pad + "}\n";
            return true;
        case Opcode::POPA:
            integer = true;
            out += inner + "if (asp > 0) --asp;\n";
            e = "astack[asp]";
            break;
        case Opcode::BRA: case Opcode::CAL: case Opcode::RET:
            return fail(in, "a branch outside the block walk");
        case Opcode::Count:
            return fail(in, "not an instruction");
        }
        out += inner + (integer ? "ivec4" : "vec4") + " v = " + e + ";\n";
        if (in.saturate && !integer)
            out += inner + "v = clamp(v, 0.0, 1.0);\n";
        store(in, integer, inner, out);
        out += pad + "}\n";
        return true;
    }

    // ---------------------------------------------------------------- body

    void declarations(std::string& out) const {
        const std::string undefined = "vec4(" + literal(options_.undefinedValue) + ")";
        for (int i = 0; i < p_.temporaryCount; ++i)
            out += "    vec4 t" + number(i) + " = " + undefined + ";\n";
        for (int i = 0; i < p_.addressRegisterCount; ++i)
            out += "    ivec4 a" + number(i) + " = ivec4(" + number(static_cast<int>(options_.undefinedValue)) + ");\n";
        if (usesCondition_)
            out += "    vec4 cc = " + undefined + ";\n";
        if (usesAddressStack_)
            out += "    ivec4 astack[" + number(kAddressStackDepth) + "];\n    int asp = 0;\n";
        for (int i = 0; i < kMaxSlots; ++i) {
            if (results_ & (uint64_t(1) << i))
                out += "    vec4 r" + number(i) + " = vec4(0.0, 0.0, 0.0, 1.0);\n";
        }
    }

    // The label a branch names, as the index of the block it starts,
    // or -1 for the end of the program.
    int blockOf(int instruction, const std::vector<int>& starts) const {
        for (size_t i = 0; i < starts.size(); ++i) {
            if (starts[i] == instruction)
                return static_cast<int>(i);
        }
        return -1;
    }

    bool emitBlocks(std::string& out) {
        const int count = static_cast<int>(p_.instructions.size());
        std::vector<bool> leader(static_cast<size_t>(count) + 1, false);
        leader[0] = true;
        for (const Label& label : p_.labels) {
            if (label.instruction >= 0 && label.instruction <= count)
                leader[static_cast<size_t>(label.instruction)] = true;
        }
        for (int i = 0; i < count; ++i) {
            if (isBranch(p_.instructions[static_cast<size_t>(i)].op))
                leader[static_cast<size_t>(i) + 1] = true;
        }
        std::vector<int> starts;
        for (int i = 0; i < count; ++i) {
            if (leader[static_cast<size_t>(i)])
                starts.push_back(i);
        }
        out += "    int pc = 0;\n    int sp = 0;\n    int ret[" + number(kCallDepth) + "];\n";
        out += "    int budget = " + number(options_.maxExecutedBlocks) + ";\n";
        out += "    while (pc >= 0 && budget-- > 0) {\n        switch (pc) {\n";
        for (size_t b = 0; b < starts.size(); ++b) {
            const int end = b + 1 < starts.size() ? starts[b + 1] : count;
            const int next = b + 1 < starts.size() ? static_cast<int>(b) + 1 : -1;
            out += "        case " + number(static_cast<int>(b)) + ": {\n";
            bool closed = false;
            for (int i = starts[b]; i < end; ++i) {
                const Instruction& in = p_.instructions[static_cast<size_t>(i)];
                if (!isBranch(in.op)) {
                    if (!emitInstruction(in, "            ", out))
                        return false;
                    continue;
                }
                std::string taken = "true";
                if (in.conditionRule != ConditionRule::None)
                    taken = "any(" + tests(in.conditionRule, in.conditionSwizzle) + ")";
                int target = -1;
                if (in.op != Opcode::RET) {
                    if (in.branchLabel < 0 || in.branchLabel >= static_cast<int>(p_.labels.size()))
                        return fail(in, "no label");
                    target = blockOf(p_.labels[static_cast<size_t>(in.branchLabel)].instruction, starts);
                }
                const std::string pad = "            ";
                out += pad + "if (" + taken + ") {\n";
                if (in.op == Opcode::BRA) {
                    out += pad + "    pc = " + number(target) + ";\n";
                } else if (in.op == Opcode::CAL) {
                    out += pad + "    if (sp < " + number(kCallDepth) + ") { ret[sp++] = " + number(next) +
                           "; pc = " + number(target) + "; } else { pc = -1; }\n";
                } else {
                    out += pad + "    if (sp > 0) { pc = ret[--sp]; } else { pc = -1; }\n";
                }
                out += pad + "} else {\n" + pad + "    pc = " + number(next) + ";\n" + pad + "}\n";
                closed = true;
            }
            if (!closed)
                out += "            pc = " + number(next) + ";\n";
            out += "            break;\n        }\n";
        }
        out += "        default:\n            pc = -1;\n            break;\n        }\n    }\n";
        return true;
    }

    void epilogue(std::string& out) const {
        auto written = [&](int slot) { return (results_ & (uint64_t(1) << slot)) != 0; };
        if (vertex_) {
            if (p_.positionInvariant)
                out += "    gl_Position = " + options_.invariantPosition + ";\n";
            else if (written(kResultPosition))
                out += "    gl_Position = r" + number(kResultPosition) + ";\n";
            if (written(kResultFrontColor))
                out += "    gl_FrontColor = r" + number(kResultFrontColor) + ";\n";
            if (written(kResultFrontSecondaryColor))
                out += "    gl_FrontSecondaryColor = r" + number(kResultFrontSecondaryColor) + ";\n";
            if (written(kResultBackColor))
                out += "    gl_BackColor = r" + number(kResultBackColor) + ";\n";
            if (written(kResultBackSecondaryColor))
                out += "    gl_BackSecondaryColor = r" + number(kResultBackSecondaryColor) + ";\n";
            if (written(kResultFogCoord))
                out += "    gl_FogFragCoord = r" + number(kResultFogCoord) + ".x;\n";
            if (written(kResultPointSize))
                out += "    gl_PointSize = r" + number(kResultPointSize) + ".x;\n";
            for (int n = 0; n < kResultClipBase - kResultTexCoordBase; ++n) {
                if (written(kResultTexCoordBase + n))
                    out += "    gl_TexCoord[" + number(n) + "] = r" + number(kResultTexCoordBase + n) + ";\n";
            }
            for (int n = 0; kResultClipBase + n < kMaxSlots; ++n) {
                if (written(kResultClipBase + n))
                    out += "    gl_ClipDistance[" + number(n) + "] = r" + number(kResultClipBase + n) + ".x;\n";
            }
            return;
        }
        const std::string color = "r" + number(kResultColorBase);
        if (written(kResultColorBase) && p_.fog != FogOption::None) {
            out += "    {\n        float f;\n";
            switch (p_.fog) {
            case FogOption::Linear:
                out += "        f = (gl_Fog.end - gl_FogFragCoord) * gl_Fog.scale;\n";
                break;
            case FogOption::Exp:
                out += "        f = exp(-gl_Fog.density * gl_FogFragCoord);\n";
                break;
            default:
                out += "        f = exp(-(gl_Fog.density * gl_FogFragCoord) * (gl_Fog.density * gl_FogFragCoord));\n";
                break;
            }
            out += "        " + color + ".xyz = mix(gl_Fog.color.xyz, " + color + ".xyz, clamp(f, 0.0, 1.0));\n    }\n";
        }
        // Fragment colour clamping (CLAMP_FRAGMENT_COLOR, GL 4.6 compatibility
        // sections 15.2.3 and 18.1.1; ARB_color_buffer_float): while the
        // draw's clamp is in effect every colour result is clamped to [0, 1],
        // after fog.
        bool colorWritten = false;
        for (int n = 0; kResultColorBase + n < kMaxSlots; ++n)
            colorWritten = colorWritten || written(kResultColorBase + n);
        if (colorWritten) {
            out += std::string("    if (") + kColorClampUniform + " != 0) {\n";
            for (int n = 0; kResultColorBase + n < kMaxSlots; ++n) {
                if (written(kResultColorBase + n))
                    out += "        r" + number(kResultColorBase + n) + " = clamp(r" +
                           number(kResultColorBase + n) + ", 0.0, 1.0);\n";
            }
            out += "    }\n";
        }
        for (int n = 0; kResultColorBase + n < kMaxSlots; ++n) {
            if (!written(kResultColorBase + n))
                continue;
            if (p_.drawBuffersOption)
                out += "    gl_FragData[" + number(n) + "] = r" + number(kResultColorBase + n) + ";\n";
            else if (n == 0)
                out += "    gl_FragColor = " + color + ";\n";
        }
        if (written(kResultDepth))
            out += "    gl_FragDepth = r" + number(kResultDepth) + ".z;\n";
    }

    bool emitBody(std::string& out) {
        declarations(out);
        if (hasBranches_) {
            if (!emitBlocks(out))
                return false;
        } else {
            for (const Instruction& in : p_.instructions) {
                if (!emitInstruction(in, "    ", out))
                    return false;
            }
        }
        epilogue(out);
        return true;
    }
};

}  // namespace

LoweredProgram lowerToGlsl(const Program& program, const LowerOptions& options) {
    Lowering lowering(program, options);
    return lowering.run();
}

}  // namespace appgl::assembly
