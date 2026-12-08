#pragma once

// GL_ATI_fragment_shader: the fragment shader objects of one context and the
// recording of a shader between BeginFragmentShaderATI and
// EndFragmentShaderATI, with every error of the extension's Errors section
// (its section 3.8.11, "Fragment Shaders", added to the OpenGL 1.2.1
// specification). The functions return the error a command generates, or
// NO_ERROR; a command that generates an error changes nothing (OpenGL 4.6
// section 2.3.1), but EndFragmentShaderATI, which closes the definition
// whatever it reports. The context raises the errors and draws with the
// shaders (src/context/GLContextFragmentShaderAti.inc.mm).
//
// The text fixes the resources: six registers REG_0_ATI to REG_5_ATI, eight
// constants CON_0_ATI to CON_7_ATI, one or two passes of up to eight pairs of
// a colour and an alpha instruction each, the coordinate sets TEXTURE0_ARB to
// TEXTURE7_ARB (its Deprecated Functionality section).

#include "../../include/AppGL/glcorearb.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace appgl::atifs {

inline constexpr int kRegisters = 6;
inline constexpr int kConstants = 8;
inline constexpr int kPasses = 2;
inline constexpr int kPairsPerPass = 8;
inline constexpr int kCoordinateSets = 8;

// Tokens of the compatibility profile the core header does not carry.
inline constexpr GLenum kPrimaryColor = 0x8577;  // PRIMARY_COLOR_ARB
inline constexpr GLenum kFogExp = 0x0800;        // EXP
inline constexpr GLenum kFogExp2 = 0x0801;       // EXP2

// PassTexCoordATI or SampleMapATI of one register in one pass.
struct Setup {
    enum class Kind : std::uint8_t { None, PassTexCoord, SampleMap };
    Kind kind = Kind::None;
    GLenum source = 0;   // TEXTUREn_ARB, or REG_n_ATI in the second pass
    GLenum swizzle = 0;  // SWIZZLE_STR_ATI .. SWIZZLE_STQ_DQ_ATI
};

// One argument of a colour or alpha instruction: its source, replication
// (NONE, RED, GREEN, BLUE or ALPHA) and modifiers (2X_BIT, COMP_BIT,
// NEGATE_BIT, BIAS_BIT).
struct Argument {
    GLenum source = 0;
    GLenum replicate = GL_NONE;
    GLbitfield modifiers = 0;
};

// One colour or alpha instruction; op 0 is the no-op the GL inserts to
// complete a pair.
struct Operation {
    GLenum op = 0;
    GLenum dst = 0;
    GLbitfield dstMask = 0;  // colour: RED_BIT, GREEN_BIT, BLUE_BIT; 0 writes all three
    GLbitfield dstMod = 0;
    int argumentCount = 0;
    std::array<Argument, 3> arguments{};
};

struct Pair {
    Operation color;
    Operation alpha;
};

struct Pass {
    std::array<Setup, kRegisters> setup{};
    std::vector<Pair> pairs;
};

struct Shader {
    std::array<Pass, kPasses> passes{};
    int passCount = 0;
    // The constants set inside the definition (bit n: CON_n_ATI), which
    // override the context's while the shader is bound.
    std::array<std::array<GLfloat, 4>, kConstants> constants{};
    std::uint8_t localConstants = 0;
    // The last definition ended without an error. A shader that is invalid
    // (never defined, being defined, or whose definition ended with an
    // error) draws nothing of its own: the results of drawing commands are
    // then undefined (section 3.8.11), and the context draws them with the
    // texture environment.
    bool valid = false;
    // A number of the context's, new for every definition that ends valid.
    std::uint64_t generation = 0;

    // The recording, between Begin and End: 0 the setup of the first pass,
    // 1 its arithmetic, 2 the setup of the second pass, 3 its arithmetic.
    int stage = 0;
    std::array<std::uint8_t, kPasses> assigned{};  // bit n: REG_n_ATI routed in the pass
    // Per coordinate set n, bits 2n and 2n + 1: 1 once read with SWIZZLE_STR_ATI
    // or SWIZZLE_STR_DR_ATI, 2 with SWIZZLE_STQ_ATI or SWIZZLE_STQ_DQ_ATI.
    std::uint16_t coordinateComponents = 0;
    bool lastWasAlpha = false;
    bool interpolatorInFirstPass = false;
};

// The registers a SampleMapATI may write and the coordinate sets a
// PassTexCoordATI or SampleMapATI may read: "the number of texture units
// available on the implementation" (the Errors section), the texture image
// units and the texture coordinate sets of the implementation, each at most
// what the text names.
struct Limits {
    int registers = kRegisters;
    int coordinateSets = kCoordinateSets;
};

class ContextState {
public:
    ContextState();

    // GenFragmentShadersATI: the first of `range` contiguous new names, or 0
    // with `error` set (or with no error when no such block of names is
    // free: the command then generates none).
    GLuint generate(GLuint range, GLenum& error);
    GLenum bind(GLuint id);
    GLenum erase(GLuint id);
    GLenum begin();
    GLenum end();
    GLenum passTexCoord(GLuint dst, GLuint coord, GLenum swizzle, const Limits& limits);
    GLenum sampleMap(GLuint dst, GLuint interp, GLenum swizzle, const Limits& limits);
    // ColorFragmentOp[1..3]ATI and AlphaFragmentOp[1..3]ATI: `count`
    // arguments in `arguments`.
    GLenum colorOperation(int count, GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod,
                          const Argument* arguments);
    GLenum alphaOperation(int count, GLenum op, GLuint dst, GLuint dstMod, const Argument* arguments);
    GLenum setConstant(GLuint dst, const GLfloat* value);

    // The rule the last command that returned an error broke, for the
    // context's message; empty after a command without one.
    const char* reason() const { return reason_; }
    // Between BeginFragmentShaderATI and EndFragmentShaderATI.
    bool specifying() const { return specifying_; }
    GLuint bound() const { return bound_; }
    const Shader& boundShader() const;
    // The value of constant n as the bound shader reads it: its own when set
    // inside its definition, else the context's.
    std::array<GLfloat, 4> constant(const Shader& shader, int index) const;

private:
    Shader& boundShaderForWrite();
    GLenum fail(GLenum error, const char* why);
    // Removes `id` from the reserved names (a no-op for a name that is not
    // reserved), splitting its block.
    void unreserve(GLuint id);
    GLenum setup(Setup::Kind kind, GLuint dst, GLuint source, GLenum swizzle, const Limits& limits);
    GLenum operation(bool alpha, int count, GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod,
                     const Argument* arguments);

    Shader defaultShader_;
    std::unordered_map<GLuint, Shader> shaders_;
    // Names GenFragmentShadersATI returned that no BindFragmentShaderATI has
    // made a shader yet, as disjoint blocks: the first name of each block to
    // its last. A block costs the same whatever its size, so a large range
    // reserves its names at once.
    std::map<GLuint, GLuint> reserved_;
    GLuint bound_ = 0;
    bool specifying_ = false;
    std::array<std::array<GLfloat, 4>, kConstants> globalConstants_{};
    std::uint64_t generations_ = 0;
    const char* reason_ = "";
};

// What a draw reads besides the shader. For each register a SampleMapATI
// writes, the target of the texture its unit applies: the unit's enabled
// target of the highest priority (TEXTURE_CUBE_MAP, TEXTURE_3D,
// TEXTURE_RECTANGLE, TEXTURE_2D, TEXTURE_1D: OpenGL 4.6 compatibility
// section 16.2, the texture environment this shader replaces), or 0 while the
// unit has none enabled; and the fog mode while FOG is enabled, else 0.
struct DrawInputs {
    std::array<GLenum, kRegisters> targets{};
    GLenum fogMode = 0;
};

// The shader a draw runs, with the inputs its text depends on.
struct FragmentDraw {
    const Shader* shader = nullptr;
    DrawInputs inputs;
};

// Bit n: the shader's SampleMapATI writes REG_n_ATI (texture unit n).
std::uint8_t sampledRegisters(const Shader& shader);
// Bit n: the shader reads coordinate set n (TEXTUREn_ARB).
std::uint8_t coordinateSetsRead(const Shader& shader);

// The names the shading-language text declares: the constants (vec4[8]) and
// the sampler of register n.
inline constexpr char kConstantUniform[] = "appgl_atifs_con";
std::string samplerUniform(int reg);

// A key that is equal for two draws exactly when fragmentShaderText returns
// the same text for them.
std::string drawKey(const FragmentDraw& draw);

// The fragment shader a draw runs for the shader, in the OpenGL Shading
// Language 1.30 of the compatibility profile: the registers as vec4 values,
// zero before their first write; the first pass's routing, its instruction
// pairs (the colour and alpha instructions of a pair read the registers as
// they were before the pair and write after it); the second pass's routing
// from the first pass's registers, which are otherwise not kept, and its
// pairs; REG_0_ATI as the colour, then fog, then the fragment colour clamp
// the draw sets in the assembly route's clamp uniform. The registers are
// single-precision values: the text's range [-8, 8] is held, and a value
// beyond it is not clamped.
std::string fragmentShaderText(const FragmentDraw& draw);

}  // namespace appgl::atifs
