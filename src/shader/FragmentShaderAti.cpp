// GL_ATI_fragment_shader: the shader objects, the recording of a definition
// and its errors. See FragmentShaderAti.h.
//
// The order in which a command tests its errors, where the text gives none:
// a command outside a definition first; then the values that are not one of
// the enumerants the command accepts (INVALID_ENUM); then the rules of the
// shader's resources and passes (INVALID_OPERATION). A command that generates
// an error records nothing: its pass does not begin and its arguments do not
// count toward a rule of EndFragmentShaderATI.
//
// Choices where the text leaves the outcome open:
//   - EndFragmentShaderATI generates INVALID_OPERATION for a pass without an
//     arithmetic instruction ("if the shader cannot be compiled due to some
//     other implementation-dependent limitation"): a pass's result is its
//     instructions', and a pass of routing alone has none;
//   - a constant keeps any value it is given, inside [0, 1] or not.

#include "FragmentShaderAti.h"

#include "AssemblyProgram.h"

#include <algorithm>
#include <limits>

namespace appgl::atifs {

namespace {

constexpr GLbitfield kColorMaskBits = GL_RED_BIT_ATI | GL_GREEN_BIT_ATI | GL_BLUE_BIT_ATI;
constexpr GLbitfield kArgumentModifierBits = GL_2X_BIT_ATI | GL_COMP_BIT_ATI | GL_NEGATE_BIT_ATI | GL_BIAS_BIT_ATI;

bool isRegister(GLuint value) {
    return value >= GL_REG_0_ATI && value < GL_REG_0_ATI + kRegisters;
}

bool isConstant(GLuint value) {
    return value >= GL_CON_0_ATI && value < GL_CON_0_ATI + kConstants;
}

bool isInterpolator(GLuint value) {
    return value == kPrimaryColor || value == GL_SECONDARY_INTERPOLATOR_ATI;
}

// The swizzles that read the coordinate's q (its fourth component).
bool readsQ(GLenum swizzle) {
    return swizzle == GL_SWIZZLE_STQ_ATI || swizzle == GL_SWIZZLE_STQ_DQ_ATI;
}

// The <op> values each command accepts (the New Tokens section).
bool opAccepted(int count, GLenum op) {
    switch (count) {
        case 1:
            return op == GL_MOV_ATI;
        case 2:
            return op == GL_ADD_ATI || op == GL_MUL_ATI || op == GL_SUB_ATI || op == GL_DOT3_ATI ||
                   op == GL_DOT4_ATI;
        case 3:
            return op == GL_MAD_ATI || op == GL_LERP_ATI || op == GL_CND_ATI || op == GL_CND0_ATI ||
                   op == GL_DOT2_ADD_ATI;
        default:
            return false;
    }
}

bool isDotProduct(GLenum op) {
    return op == GL_DOT2_ADD_ATI || op == GL_DOT3_ATI || op == GL_DOT4_ATI;
}

// A destination modifier: at most one of the six scale bits, with or without
// SATURATE_BIT_ATI.
bool dstModAccepted(GLuint dstMod) {
    switch (dstMod & ~static_cast<GLuint>(GL_SATURATE_BIT_ATI)) {
        case 0:
        case GL_2X_BIT_ATI:
        case GL_4X_BIT_ATI:
        case GL_8X_BIT_ATI:
        case GL_HALF_BIT_ATI:
        case GL_QUARTER_BIT_ATI:
        case GL_EIGHTH_BIT_ATI:
            return true;
        default:
            return false;
    }
}

bool replicationAccepted(GLenum rep) {
    return rep == GL_NONE || rep == GL_RED || rep == GL_GREEN || rep == GL_BLUE || rep == GL_ALPHA;
}

bool sourceAccepted(GLuint source) {
    return isRegister(source) || isConstant(source) || source == GL_ZERO || source == GL_ONE ||
           isInterpolator(source);
}

}  // namespace

ContextState::ContextState() = default;

GLenum ContextState::fail(GLenum error, const char* why) {
    reason_ = why;
    return error;
}

const Shader& ContextState::boundShader() const {
    if (bound_ != 0) {
        auto found = shaders_.find(bound_);
        if (found != shaders_.end()) {
            return found->second;
        }
    }
    return defaultShader_;
}

Shader& ContextState::boundShaderForWrite() {
    if (bound_ != 0) {
        auto found = shaders_.find(bound_);
        if (found != shaders_.end()) {
            return found->second;
        }
    }
    return defaultShader_;
}

std::array<GLfloat, 4> ContextState::constant(const Shader& shader, int index) const {
    if (index < 0 || index >= kConstants) {
        return {0.0f, 0.0f, 0.0f, 0.0f};
    }
    if ((shader.localConstants & (1u << index)) != 0) {
        return shader.constants[static_cast<std::size_t>(index)];
    }
    return globalConstants_[static_cast<std::size_t>(index)];
}

GLuint ContextState::generate(GLuint range, GLenum& error) {
    reason_ = "";
    error = GL_NO_ERROR;
    if (range == 0) {
        error = fail(GL_INVALID_VALUE, "range is zero");
        return 0;
    }
    if (specifying_) {
        error = fail(GL_INVALID_OPERATION, "inside a fragment shader definition");
        return 0;
    }
    // The first block of `range` names, counting up from one, none of which
    // names a shader or a reserved name: the names in use, as blocks in
    // order, and the first gap of `range` names between them.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> used;
    used.reserve(shaders_.size() + reserved_.size());
    for (const auto& entry : shaders_) {
        used.emplace_back(entry.first, entry.first);
    }
    for (const auto& block : reserved_) {
        used.emplace_back(block.first, block.second);
    }
    std::sort(used.begin(), used.end());
    std::uint64_t first = 1;
    for (const auto& block : used) {
        if (block.second < first) {
            continue;
        }
        if (block.first > first && block.first - first >= range) {
            break;
        }
        first = std::max(first, block.second + 1);
    }
    if (first + range - 1 > std::numeric_limits<GLuint>::max()) {
        // No group of `range` contiguous names is available: no shader is
        // generated and 0 is returned, with no error.
        return 0;
    }
    reserved_.emplace(static_cast<GLuint>(first), static_cast<GLuint>(first + range - 1));
    return static_cast<GLuint>(first);
}

void ContextState::unreserve(GLuint id) {
    auto block = reserved_.upper_bound(id);
    if (block == reserved_.begin()) {
        return;
    }
    --block;
    const GLuint first = block->first;
    const GLuint last = block->second;
    if (id > last) {
        return;
    }
    reserved_.erase(block);
    if (first < id) {
        reserved_.emplace(first, id - 1);
    }
    if (id < last) {
        reserved_.emplace(id + 1, last);
    }
}

GLenum ContextState::bind(GLuint id) {
    reason_ = "";
    if (specifying_) {
        return fail(GL_INVALID_OPERATION, "inside a fragment shader definition");
    }
    // Binding an unused name, or a name GenFragmentShadersATI returned,
    // creates the shader.
    if (id != 0 && shaders_.find(id) == shaders_.end()) {
        shaders_.emplace(id, Shader{});
        unreserve(id);
    }
    bound_ = id;
    return GL_NO_ERROR;
}

GLenum ContextState::erase(GLuint id) {
    reason_ = "";
    if (specifying_) {
        return fail(GL_INVALID_OPERATION, "inside a fragment shader definition");
    }
    // Deleting the default shader or a name that is not a shader is ignored
    // (revision 1.6 of the text); deleting the bound shader binds the
    // default one.
    if (id == 0) {
        return GL_NO_ERROR;
    }
    unreserve(id);
    if (shaders_.erase(id) != 0 && bound_ == id) {
        bound_ = 0;
    }
    return GL_NO_ERROR;
}

GLenum ContextState::begin() {
    reason_ = "";
    if (specifying_) {
        return fail(GL_INVALID_OPERATION, "inside a fragment shader definition");
    }
    // A new definition replaces the bound shader's, its constants with it.
    boundShaderForWrite() = Shader{};
    specifying_ = true;
    return GL_NO_ERROR;
}

GLenum ContextState::end() {
    reason_ = "";
    if (!specifying_) {
        return fail(GL_INVALID_OPERATION, "outside a fragment shader definition");
    }
    // The definition closes whatever End reports.
    specifying_ = false;
    Shader& shader = boundShaderForWrite();
    GLenum error = GL_NO_ERROR;
    if (shader.interpolatorInFirstPass && shader.stage >= 2) {
        error = fail(GL_INVALID_OPERATION,
                     "PRIMARY_COLOR_ARB or SECONDARY_INTERPOLATOR_ATI is read in the first pass of a "
                     "two-pass shader");
    } else if (shader.stage == 0 || shader.stage == 2) {
        error = fail(GL_INVALID_OPERATION, "a pass of the shader has no arithmetic instruction");
    }
    shader.passCount = shader.stage >= 2 ? 2 : 1;
    shader.valid = error == GL_NO_ERROR;
    if (shader.valid) {
        shader.generation = ++generations_;
    }
    return error;
}

GLenum ContextState::setup(Setup::Kind kind, GLuint dst, GLuint source, GLenum swizzle,
                           const Limits& limits) {
    reason_ = "";
    if (!specifying_) {
        return fail(GL_INVALID_OPERATION, "outside a fragment shader definition");
    }
    // <dst>: a register whose texture unit the implementation has.
    if (!isRegister(dst) || static_cast<int>(dst - GL_REG_0_ATI) >= limits.registers) {
        return fail(GL_INVALID_ENUM, "dst is not a register of an available texture unit");
    }
    // <coord> / <interp>: a register, or a coordinate set the implementation
    // has.
    const bool sourceIsRegister = isRegister(source);
    const bool sourceIsCoordinates =
        source >= GL_TEXTURE0 &&
        static_cast<int>(source - GL_TEXTURE0) < std::min(limits.coordinateSets, kCoordinateSets);
    if (!sourceIsRegister && !sourceIsCoordinates) {
        return fail(GL_INVALID_ENUM, "the source is not a register or an available texture coordinate set");
    }
    if (swizzle < GL_SWIZZLE_STR_ATI || swizzle > GL_SWIZZLE_STQ_DQ_ATI) {
        return fail(GL_INVALID_ENUM, "swizzle is not a coordinate swizzle");
    }
    Shader& shader = boundShaderForWrite();
    // The first routing instruction after an arithmetic one begins the
    // second pass; no routing follows the second pass's arithmetic.
    const int stage = shader.stage == 1 ? 2 : shader.stage;
    if (stage > 2) {
        return fail(GL_INVALID_OPERATION, "two passes have already been specified");
    }
    const int pass = stage >> 1;
    const unsigned reg = dst - GL_REG_0_ATI;
    if ((shader.assigned[static_cast<std::size_t>(pass)] & (1u << reg)) != 0) {
        return fail(GL_INVALID_OPERATION, "dst is already routed in this pass");
    }
    if (sourceIsRegister && (pass == 0 || readsQ(swizzle))) {
        // A register is a source in the second pass only, through
        // SWIZZLE_STR_ATI or SWIZZLE_STR_DR_ATI.
        return fail(GL_INVALID_OPERATION,
                    pass == 0 ? "a register is a source in the first pass"
                              : "a register is read with SWIZZLE_STQ_ATI or SWIZZLE_STQ_DQ_ATI");
    }
    // A coordinate set gives either s, t and r or s, t and q to the whole
    // shader; the projection may change.
    unsigned components = 0;
    unsigned set = 0;
    if (sourceIsCoordinates) {
        set = source - GL_TEXTURE0;
        components = readsQ(swizzle) ? 2u : 1u;
        const unsigned recorded = (shader.coordinateComponents >> (2u * set)) & 3u;
        if (recorded != 0 && recorded != components) {
            return fail(GL_INVALID_OPERATION,
                        "the texture coordinate set is read as both s, t, r and s, t, q");
        }
    }
    if (sourceIsCoordinates) {
        shader.coordinateComponents =
            static_cast<std::uint16_t>(shader.coordinateComponents | (components << (2u * set)));
    }
    shader.stage = stage;
    shader.assigned[static_cast<std::size_t>(pass)] =
        static_cast<std::uint8_t>(shader.assigned[static_cast<std::size_t>(pass)] | (1u << reg));
    Setup& entry = shader.passes[static_cast<std::size_t>(pass)].setup[reg];
    entry.kind = kind;
    entry.source = source;
    entry.swizzle = swizzle;
    return GL_NO_ERROR;
}

GLenum ContextState::passTexCoord(GLuint dst, GLuint coord, GLenum swizzle, const Limits& limits) {
    return setup(Setup::Kind::PassTexCoord, dst, coord, swizzle, limits);
}

GLenum ContextState::sampleMap(GLuint dst, GLuint interp, GLenum swizzle, const Limits& limits) {
    return setup(Setup::Kind::SampleMap, dst, interp, swizzle, limits);
}

GLenum ContextState::operation(bool alpha, int count, GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod,
                               const Argument* arguments) {
    reason_ = "";
    if (!specifying_) {
        return fail(GL_INVALID_OPERATION, "outside a fragment shader definition");
    }
    if (!opAccepted(count, op)) {
        return fail(GL_INVALID_ENUM, "op is not an instruction of this command");
    }
    Shader& shader = boundShaderForWrite();
    const int stage = shader.stage == 0 ? 1 : (shader.stage == 2 ? 3 : shader.stage);
    const int pass = stage >> 1;
    Pass& p = shader.passes[static_cast<std::size_t>(pass)];
    // A colour instruction begins a pair; an alpha instruction completes the
    // pair of the colour instruction right before it in the pass, and begins
    // one of its own otherwise.
    const bool newPair = !alpha || p.pairs.empty() || shader.lastWasAlpha || shader.stage != stage;
    if (newPair && static_cast<int>(p.pairs.size()) >= kPairsPerPass) {
        return fail(GL_INVALID_OPERATION, "more than eight instructions in the pass");
    }
    if (!isRegister(dst)) {
        return fail(GL_INVALID_ENUM, "dst is not a register");
    }
    if (!alpha && (dstMask & ~kColorMaskBits) != 0) {
        return fail(GL_INVALID_ENUM, "dstMask holds a bit other than RED_BIT, GREEN_BIT, BLUE_BIT");
    }
    if (!dstModAccepted(dstMod)) {
        return fail(GL_INVALID_ENUM, "dstMod holds two scale bits or an unknown bit");
    }
    for (int i = 0; i < count; ++i) {
        if (!sourceAccepted(arguments[i].source) || !replicationAccepted(arguments[i].replicate) ||
            (arguments[i].modifiers & ~kArgumentModifierBits) != 0) {
            return fail(GL_INVALID_ENUM, "an argument is not a register, constant or interpolator, or its "
                                         "replication or modifier is unknown");
        }
    }
    // The secondary interpolator has no alpha: a colour instruction may not
    // replicate it, an alpha instruction must replicate one of its colour
    // components, and a colour DOT4_ATI must replicate one too (it reads all
    // four components).
    for (int i = 0; i < count; ++i) {
        if (arguments[i].source != GL_SECONDARY_INTERPOLATOR_ATI) {
            continue;
        }
        const GLenum rep = arguments[i].replicate;
        if (rep == GL_ALPHA || ((alpha || op == GL_DOT4_ATI) && rep == GL_NONE)) {
            return fail(GL_INVALID_OPERATION, "the alpha of SECONDARY_INTERPOLATOR_ATI is read");
        }
    }
    if (count == 3 && isConstant(arguments[0].source) && isConstant(arguments[1].source) &&
        isConstant(arguments[2].source) && arguments[0].source != arguments[1].source &&
        arguments[0].source != arguments[2].source && arguments[1].source != arguments[2].source) {
        return fail(GL_INVALID_OPERATION, "three different constants in one instruction");
    }
    if (alpha) {
        const GLenum colorOp = newPair ? 0 : p.pairs.back().color.op;
        if ((isDotProduct(op) && colorOp != op) || (op != GL_DOT4_ATI && colorOp == GL_DOT4_ATI)) {
            return fail(GL_INVALID_OPERATION,
                        "a dot product alpha instruction does not follow the same colour instruction, or a "
                        "colour DOT4_ATI is followed by another alpha instruction");
        }
    }
    shader.stage = stage;
    if (newPair) {
        p.pairs.emplace_back();
    }
    Operation& recorded = alpha ? p.pairs.back().alpha : p.pairs.back().color;
    recorded = Operation{};
    recorded.op = op;
    recorded.dst = dst;
    recorded.dstMask = alpha ? 0 : dstMask;
    recorded.dstMod = dstMod;
    recorded.argumentCount = count;
    for (int i = 0; i < count; ++i) {
        recorded.arguments[static_cast<std::size_t>(i)] = arguments[i];
        if (pass == 0 && isInterpolator(arguments[i].source)) {
            shader.interpolatorInFirstPass = true;
        }
    }
    shader.lastWasAlpha = alpha;
    return GL_NO_ERROR;
}

GLenum ContextState::colorOperation(int count, GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod,
                                    const Argument* arguments) {
    return operation(false, count, op, dst, dstMask, dstMod, arguments);
}

GLenum ContextState::alphaOperation(int count, GLenum op, GLuint dst, GLuint dstMod, const Argument* arguments) {
    return operation(true, count, op, dst, 0, dstMod, arguments);
}

GLenum ContextState::setConstant(GLuint dst, const GLfloat* value) {
    reason_ = "";
    if (!isConstant(dst)) {
        return fail(GL_INVALID_ENUM, "dst is not a constant");
    }
    if (value == nullptr) {
        return GL_NO_ERROR;
    }
    const std::size_t index = dst - GL_CON_0_ATI;
    // Inside a definition the constant belongs to the shader and is bound
    // with it; outside, it is the context's (section 3.8.11).
    if (specifying_) {
        Shader& shader = boundShaderForWrite();
        std::copy(value, value + 4, shader.constants[index].begin());
        shader.localConstants = static_cast<std::uint8_t>(shader.localConstants | (1u << index));
    } else {
        std::copy(value, value + 4, globalConstants_[index].begin());
    }
    return GL_NO_ERROR;
}

// The text a draw runs (fragmentShaderText). Choices where the extension
// leaves the outcome open:
//   - every register reads zero before its first write, and the second
//     pass's registers start at zero but for those its routing writes (a
//     register keeps its first-pass value only through a PassTexCoordATI of
//     itself, section 3.8.11);
//   - the fourth component of a register a PassTexCoordATI writes is the
//     coordinate's q (SWIZZLE_STR_ATI), r (SWIZZLE_STQ_ATI) or 1 (the two
//     projecting swizzles); the text leaves it undefined;
//   - a SampleMapATI of a unit with no texture target enabled reads
//     (0, 0, 0, 1), the texel of an incomplete texture;
//   - an alpha DOT2_ADD_ATI, DOT3_ATI or DOT4_ATI takes the result of the
//     colour instruction it pairs with, before that instruction's
//     destination modifier, and applies its own ("the parameters are
//     ignored ... The result of the color instruction will simply be placed
//     in the alpha <dst>", Table 3.21's note);
//   - the secondary colour is not added to the result (the shader reads it
//     as an interpolator), and fog follows the shader as it follows the
//     texture environment it replaces.

std::uint8_t sampledRegisters(const Shader& shader) {
    std::uint8_t mask = 0;
    for (int pass = 0; pass < shader.passCount && pass < kPasses; ++pass) {
        for (int reg = 0; reg < kRegisters; ++reg) {
            if (shader.passes[static_cast<std::size_t>(pass)].setup[static_cast<std::size_t>(reg)].kind ==
                Setup::Kind::SampleMap) {
                mask = static_cast<std::uint8_t>(mask | (1u << reg));
            }
        }
    }
    return mask;
}

std::uint8_t coordinateSetsRead(const Shader& shader) {
    std::uint8_t mask = 0;
    for (int pass = 0; pass < shader.passCount && pass < kPasses; ++pass) {
        for (const Setup& setup : shader.passes[static_cast<std::size_t>(pass)].setup) {
            if (setup.kind != Setup::Kind::None && setup.source >= GL_TEXTURE0 &&
                setup.source < GL_TEXTURE0 + kCoordinateSets) {
                mask = static_cast<std::uint8_t>(mask | (1u << (setup.source - GL_TEXTURE0)));
            }
        }
    }
    return mask;
}

std::string samplerUniform(int reg) {
    return "appgl_atifs_tex" + std::to_string(reg);
}

std::string drawKey(const FragmentDraw& draw) {
    std::string key = "ati" + std::to_string(draw.shader != nullptr ? draw.shader->generation : 0);
    const std::uint8_t sampled = draw.shader != nullptr ? sampledRegisters(*draw.shader) : 0;
    for (int reg = 0; reg < kRegisters; ++reg) {
        if ((sampled & (1u << reg)) != 0) {
            key += ":t" + std::to_string(reg) + "." +
                   std::to_string(draw.inputs.targets[static_cast<std::size_t>(reg)]);
        }
    }
    if (draw.inputs.fogMode != 0) {
        key += ":fog" + std::to_string(draw.inputs.fogMode);
    }
    return key;
}

namespace {

const char* samplerType(GLenum target) {
    switch (target) {
        case GL_TEXTURE_1D: return "sampler1D";
        case GL_TEXTURE_2D: return "sampler2D";
        case GL_TEXTURE_3D: return "sampler3D";
        case GL_TEXTURE_CUBE_MAP: return "samplerCube";
        case GL_TEXTURE_RECTANGLE: return "sampler2DRect";
        default: return nullptr;
    }
}

// The coordinate components a lookup of the target reads.
const char* lookupComponents(GLenum target) {
    switch (target) {
        case GL_TEXTURE_1D: return ".x";
        case GL_TEXTURE_3D:
        case GL_TEXTURE_CUBE_MAP: return ".xyz";
        default: return ".xy";
    }
}

std::string reg(int n) {
    return "r" + std::to_string(n);
}

// The value a routing instruction reads, through its swizzle (Table 3.20).
std::string routedValue(const Setup& setup) {
    std::string source;
    if (setup.source >= GL_TEXTURE0 && setup.source < GL_TEXTURE0 + kCoordinateSets) {
        source = "gl_TexCoord[" + std::to_string(setup.source - GL_TEXTURE0) + "]";
    } else {
        source = "p" + std::to_string(setup.source - GL_REG_0_ATI);
    }
    switch (setup.swizzle) {
        case GL_SWIZZLE_STQ_ATI:
            return source + ".xywz";
        case GL_SWIZZLE_STR_DR_ATI:
            return "vec4(" + source + ".xy / " + source + ".z, 1.0 / " + source + ".z, 1.0)";
        case GL_SWIZZLE_STQ_DQ_ATI:
            return "vec4(" + source + ".xy / " + source + ".w, 1.0 / " + source + ".w, 1.0)";
        default:
            return source;
    }
}

// One argument: its source, replicated (Table 3.23), then modified in the
// order COMP, BIAS, SCALE, NEGATE (Table 3.24).
std::string argumentValue(const Argument& a) {
    std::string v;
    if (isRegister(a.source)) {
        v = reg(static_cast<int>(a.source - GL_REG_0_ATI));
    } else if (isConstant(a.source)) {
        v = std::string(kConstantUniform) + "[" + std::to_string(a.source - GL_CON_0_ATI) + "]";
    } else if (a.source == GL_ONE) {
        v = "vec4(1.0)";
    } else if (a.source == kPrimaryColor) {
        v = "gl_Color";
    } else if (a.source == GL_SECONDARY_INTERPOLATOR_ATI) {
        v = "gl_SecondaryColor";
    } else {
        v = "vec4(0.0)";
    }
    switch (a.replicate) {
        case GL_RED: v += ".xxxx"; break;
        case GL_GREEN: v += ".yyyy"; break;
        case GL_BLUE: v += ".zzzz"; break;
        case GL_ALPHA: v += ".wwww"; break;
        default: break;
    }
    if ((a.modifiers & GL_COMP_BIT_ATI) != 0) v = "(vec4(1.0) - " + v + ")";
    if ((a.modifiers & GL_BIAS_BIT_ATI) != 0) v = "(" + v + " - vec4(0.5))";
    if ((a.modifiers & GL_2X_BIT_ATI) != 0) v = "(2.0 * " + v + ")";
    if ((a.modifiers & GL_NEGATE_BIT_ATI) != 0) v = "(-" + v + ")";
    return v;
}

// The four components of an instruction's result (Table 3.21) from its
// arguments s0 to s2; a colour instruction keeps x, y and z of it, an alpha
// instruction w.
std::string operationValue(GLenum op, const std::string& s) {
    const std::string s0 = s + "0";
    const std::string s1 = s + "1";
    const std::string s2 = s + "2";
    switch (op) {
        case GL_ADD_ATI: return s0 + " + " + s1;
        case GL_SUB_ATI: return s0 + " - " + s1;
        case GL_MUL_ATI: return s0 + " * " + s1;
        case GL_MAD_ATI: return s0 + " * " + s1 + " + " + s2;
        case GL_LERP_ATI: return s0 + " * " + s1 + " + (vec4(1.0) - " + s0 + ") * " + s2;
        case GL_CND_ATI: return "appgl_atifs_cnd(" + s0 + ", " + s1 + ", " + s2 + ")";
        case GL_CND0_ATI: return "appgl_atifs_cnd0(" + s0 + ", " + s1 + ", " + s2 + ")";
        case GL_DOT2_ADD_ATI: return "vec4(" + s0 + ".x * " + s1 + ".x + " + s0 + ".y * " + s1 + ".y + " + s2 + ".z)";
        case GL_DOT3_ATI: return "vec4(dot(" + s0 + ".xyz, " + s1 + ".xyz))";
        case GL_DOT4_ATI: return "vec4(dot(" + s0 + ", " + s1 + "))";
        default: return s0;  // MOV_ATI
    }
}

// The destination modifier (Table 3.22): the scale, then the clamp.
std::string destinationModifier(GLuint dstMod, const std::string& v) {
    std::string out;
    switch (dstMod & ~static_cast<GLuint>(GL_SATURATE_BIT_ATI)) {
        case GL_2X_BIT_ATI: out += "        " + v + " *= 2.0;\n"; break;
        case GL_4X_BIT_ATI: out += "        " + v + " *= 4.0;\n"; break;
        case GL_8X_BIT_ATI: out += "        " + v + " *= 8.0;\n"; break;
        case GL_HALF_BIT_ATI: out += "        " + v + " *= 0.5;\n"; break;
        case GL_QUARTER_BIT_ATI: out += "        " + v + " *= 0.25;\n"; break;
        case GL_EIGHTH_BIT_ATI: out += "        " + v + " *= 0.125;\n"; break;
        default: break;
    }
    if ((dstMod & GL_SATURATE_BIT_ATI) != 0) {
        out += "        " + v + " = clamp(" + v + ", 0.0, 1.0);\n";
    }
    return out;
}

std::string operationArguments(const Operation& o, const std::string& s) {
    std::string out;
    for (int i = 0; i < o.argumentCount; ++i) {
        out += "        vec4 " + s + std::to_string(i) + " = " +
               argumentValue(o.arguments[static_cast<std::size_t>(i)]) + ";\n";
    }
    return out;
}

}  // namespace

std::string fragmentShaderText(const FragmentDraw& draw) {
    const Shader& shader = *draw.shader;
    const DrawInputs& inputs = draw.inputs;
    const std::uint8_t sampled = sampledRegisters(shader);
    std::string t = "#version 130\n";
    bool rectangle = false;
    for (int r = 0; r < kRegisters; ++r) {
        rectangle = rectangle || ((sampled & (1u << r)) != 0 &&
                                  inputs.targets[static_cast<std::size_t>(r)] == GL_TEXTURE_RECTANGLE);
    }
    if (rectangle) {
        t += "#extension GL_ARB_texture_rectangle : enable\n";
    }
    t += "uniform vec4 " + std::string(kConstantUniform) + "[" + std::to_string(kConstants) + "];\n";
    t += std::string("uniform int ") + assembly::kColorClampUniform + ";\n";
    for (int r = 0; r < kRegisters; ++r) {
        const char* type = samplerType(inputs.targets[static_cast<std::size_t>(r)]);
        if ((sampled & (1u << r)) != 0 && type != nullptr) {
            t += std::string("uniform ") + type + " " + samplerUniform(r) + ";\n";
        }
    }
    // CND_ATI and CND0_ATI choose per component (Table 3.21).
    t += "vec4 appgl_atifs_cnd(vec4 a, vec4 b, vec4 c)\n{\n"
         "    return vec4(c.x > 0.5 ? a.x : b.x, c.y > 0.5 ? a.y : b.y, c.z > 0.5 ? a.z : b.z, "
         "c.w > 0.5 ? a.w : b.w);\n}\n";
    t += "vec4 appgl_atifs_cnd0(vec4 a, vec4 b, vec4 c)\n{\n"
         "    return vec4(c.x >= 0.0 ? a.x : b.x, c.y >= 0.0 ? a.y : b.y, c.z >= 0.0 ? a.z : b.z, "
         "c.w >= 0.0 ? a.w : b.w);\n}\n";
    t += "void main()\n{\n";
    for (int r = 0; r < kRegisters; ++r) {
        t += "    vec4 " + reg(r) + " = vec4(0.0);\n";
    }
    for (int pass = 0; pass < shader.passCount && pass < kPasses; ++pass) {
        const Pass& p = shader.passes[static_cast<std::size_t>(pass)];
        if (pass == 1) {
            // The second pass reads the first pass's registers through its
            // routing only.
            for (int r = 0; r < kRegisters; ++r) {
                t += "    vec4 p" + std::to_string(r) + " = " + reg(r) + ";\n";
            }
            for (int r = 0; r < kRegisters; ++r) {
                t += "    " + reg(r) + " = vec4(0.0);\n";
            }
        }
        for (int r = 0; r < kRegisters; ++r) {
            const Setup& setup = p.setup[static_cast<std::size_t>(r)];
            if (setup.kind == Setup::Kind::PassTexCoord) {
                t += "    " + reg(r) + " = " + routedValue(setup) + ";\n";
            } else if (setup.kind == Setup::Kind::SampleMap) {
                const GLenum target = inputs.targets[static_cast<std::size_t>(r)];
                if (samplerType(target) == nullptr) {
                    // A unit with no texture enabled: no texel.
                    t += "    " + reg(r) + " = vec4(0.0, 0.0, 0.0, 1.0);\n";
                } else {
                    t += "    " + reg(r) + " = texture(" + samplerUniform(r) + ", (" + routedValue(setup) + ")" +
                         lookupComponents(target) + ");\n";
                }
            }
        }
        for (const Pair& pair : p.pairs) {
            t += "    {\n";
            const Operation& c = pair.color;
            const Operation& a = pair.alpha;
            if (c.op != 0) {
                t += operationArguments(c, "c");
                t += "        vec4 color = " + operationValue(c.op, "c") + ";\n";
            }
            if (a.op != 0) {
                if (isDotProduct(a.op) && c.op == a.op) {
                    t += "        vec4 alpha = color;\n";
                } else {
                    t += operationArguments(a, "a");
                    t += "        vec4 alpha = " + operationValue(a.op, "a") + ";\n";
                }
            }
            if (c.op != 0) {
                t += destinationModifier(c.dstMod, "color");
                std::string mask;
                if (c.dstMask == 0 || (c.dstMask & GL_RED_BIT_ATI) != 0) mask += "x";
                if (c.dstMask == 0 || (c.dstMask & GL_GREEN_BIT_ATI) != 0) mask += "y";
                if (c.dstMask == 0 || (c.dstMask & GL_BLUE_BIT_ATI) != 0) mask += "z";
                const std::string d = reg(static_cast<int>(c.dst - GL_REG_0_ATI));
                t += "        " + d + "." + mask + " = color." + mask + ";\n";
            }
            if (a.op != 0) {
                t += destinationModifier(a.dstMod, "alpha");
                t += "        " + reg(static_cast<int>(a.dst - GL_REG_0_ATI)) + ".w = alpha.w;\n";
            }
            t += "    }\n";
        }
    }
    // REG_0_ATI is the fragment's colour; fog and the colour clamp follow as
    // in the fixed-function fragment stage (OpenGL 4.6 compatibility sections
    // 16.4 and 18.1.1).
    const std::string clampOn = std::string("(") + assembly::kColorClampUniform + " != 0)";
    t += "    vec4 result = r0;\n";
    t += "    if " + clampOn + " {\n        result = clamp(result, 0.0, 1.0);\n    }\n";
    if (inputs.fogMode != 0) {
        t += "    {\n        float z = gl_FogFragCoord;\n";
        if (inputs.fogMode == kFogExp) {
            t += "        float f = exp(-gl_Fog.density * z);\n";
        } else if (inputs.fogMode == kFogExp2) {
            t += "        float f = exp(-(gl_Fog.density * z) * (gl_Fog.density * z));\n";
        } else {
            t += "        float f = (gl_Fog.end - z) * gl_Fog.scale;\n";
        }
        t += "        vec3 fogColor = " + clampOn + " ? clamp(gl_Fog.color.rgb, 0.0, 1.0) : gl_Fog.color.rgb;\n";
        t += "        result.rgb = mix(fogColor, result.rgb, clamp(f, 0.0, 1.0));\n    }\n";
        t += "    if " + clampOn + " {\n        result = clamp(result, 0.0, 1.0);\n    }\n";
    }
    t += "    gl_FragColor = result;\n}\n";
    return t;
}

}  // namespace appgl::atifs
