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

}  // namespace appgl::atifs
