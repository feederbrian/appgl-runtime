#pragma once

// Assembler for the text of ARB_vertex_program and ARB_fragment_program
// ("!!ARBvp1.0" / "!!ARBfp1.0"), with the option profiles
// NV_vertex_program2, NV_vertex_program3 and NV_fragment_program and the
// shadow targets of ARB_fragment_program_shadow.
//
// The unit is plain C++ and knows nothing of a GL context: the caller
// hands it the program text, the limits it reports and the option
// profiles it accepts, and gets back either the byte offset and the text
// of the first error, or the parsed program: its instructions, the table
// of parameter bindings, the attributes and results it uses and the
// counts the program queries report. lowerToGlsl turns a parsed program
// into the text of one GLSL shader for the existing compile path.
//
// Nothing here is reachable from an entry point yet: the program objects
// that call it are a separate step.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace appgl::assembly {

enum class ProgramKind : uint8_t { Vertex, Fragment };

// Implementation limits the parser enforces. The program objects report
// the same numbers, so that a program a query calls legal loads. Four
// of them have a ceiling set by the slot numbering below, and a larger
// value is taken as the ceiling: 48 generic attributes, 8 texture
// coordinate sets, 32 clip distances, 63 colour results.
struct Limits {
    int maxEnvParameters = 256;
    int maxLocalParameters = 1024;
    int maxParameters = 1024;       // bindings of one program
    int maxTemporaries = 256;
    int maxAttributes = 16;
    // Two address registers in every vertex profile: a plain program
    // may declare two once the NV vertex option is offered, and the
    // limit is read without a program.
    int maxAddressRegisters = 2;
    int maxInstructions = 16384;
    int maxAluInstructions = 16384;  // fragment programs
    int maxTexInstructions = 16384;  // fragment programs
    int maxTexIndirections = 16384;  // fragment programs
    int maxLights = 8;
    int maxClipPlanes = 8;
    int maxTextureUnits = 8;        // legacy units: state.texenv
    int maxTextureCoords = 8;
    int maxTextureImageUnits = 16;
    int maxVertexUnits = 1;         // state.matrix.modelview[n]
    int maxPaletteMatrices = 0;
    int maxProgramMatrices = 8;
    int maxGenericAttributes = 16;
    int maxDrawBuffers = 8;
    // The offset of a relative address. The vertex program text asks
    // for -64..63 at least; the range of the NV vertex profile is
    // taken in every profile.
    int maxRelativeOffset = 255;
    int minRelativeOffset = -256;
};

Limits defaultLimits(ProgramKind kind);

// Which OPTION lines the caller accepts. An option that is switched off
// here is an unknown option to the parser, which is an error.
struct ParseOptions {
    bool acceptNvVertexProgram2 = false;
    bool acceptNvVertexProgram3 = false;
    bool acceptNvFragmentProgram = false;
    bool acceptFragmentProgramShadow = false;
    bool acceptDrawBuffers = false;      // OPTION ARB_draw_buffers
    bool acceptAtiDrawBuffers = false;   // OPTION ATI_draw_buffers
    // OPTION ARB_fragment_coord_origin_upper_left and
    // OPTION ARB_fragment_coord_pixel_center_integer
    bool acceptFragmentCoordConventions = false;
    Limits limits;
};

enum class Opcode : uint8_t {
    ABS, ADD, ARA, ARL, ARR, BRA, CAL, CMP, COS, DDX, DDY, DP3, DP4, DPH,
    DST, EX2, EXP, FLR, FRC, KIL, LG2, LIT, LOG, LRP, MAD, MAX, MIN, MOV,
    MUL, PK2H, PK2US, PK4B, PK4UB, POPA, POW, PUSHA, RCC, RCP, RET, RFL,
    RSQ, SCS, SEQ, SFL, SGE, SGT, SIN, SLE, SLT, SNE, SSG, STR, SUB, SWZ,
    TEX, TXB, TXD, TXL, TXP, UP2H, UP2US, UP4B, UP4UB, X2D, XPD,
    Count
};
const char* opcodeName(Opcode op);

enum class RegisterFile : uint8_t {
    None, Temporary, Attribute, Parameter, Result, Address
};

// Attribute slots of a vertex program: the conventional attributes sit
// at the generic index they alias (section 2.14.3.1 of the vertex
// program text), the generic ones at kGenericAttributeBase + index.
constexpr int kVertexPosition = 0;
constexpr int kVertexWeight = 1;
constexpr int kVertexNormal = 2;
constexpr int kVertexColor = 3;
constexpr int kVertexSecondaryColor = 4;
constexpr int kVertexFogCoord = 5;
constexpr int kVertexTexCoordBase = 8;
constexpr int kGenericAttributeBase = 16;
// Attribute slots of a fragment program.
constexpr int kFragmentPosition = 0;
constexpr int kFragmentColor = 1;
constexpr int kFragmentSecondaryColor = 2;
constexpr int kFragmentFogCoord = 3;
constexpr int kFragmentTexCoordBase = 4;
// Result slots of a vertex program.
constexpr int kResultPosition = 0;
constexpr int kResultFrontColor = 1;
constexpr int kResultFrontSecondaryColor = 2;
constexpr int kResultBackColor = 3;
constexpr int kResultBackSecondaryColor = 4;
constexpr int kResultFogCoord = 5;
constexpr int kResultPointSize = 6;
constexpr int kResultTexCoordBase = 7;   // 8 slots
constexpr int kResultClipBase = 15;      // NV vertex profile
// Result slots of a fragment program.
constexpr int kResultDepth = 0;
constexpr int kResultColorBase = 1;      // result.color[n]
constexpr int kMaxSlots = 64;

enum class TextureTarget : uint8_t {
    None, Tex1D, Tex2D, Tex3D, Cube, Rect, Shadow1D, Shadow2D, ShadowRect
};

enum class ConditionRule : uint8_t { None, EQ, GE, GT, LE, LT, NE, TR, FL };

// The components x y z w are 0..3 in swizzles; SWZ also selects the
// constants zero and one.
constexpr uint8_t kSelectZero = 4;
constexpr uint8_t kSelectOne = 5;

struct SourceOperand {
    RegisterFile file = RegisterFile::None;
    int index = 0;             // slot, temporary or parameter number
    std::array<uint8_t, 4> swizzle{{0, 1, 2, 3}};
    bool scalar = false;       // one component was selected
    bool negate = false;
    bool absolute = false;     // |x| of the NV profiles
    uint8_t swzNegate = 0;     // SWZ: per-component sign bits
    // Relative addressing of a parameter array: index is the first
    // element of the array, the element read is
    // index + addressOffset + address register component.
    bool relative = false;
    int addressRegister = 0;
    uint8_t addressComponent = 0;
    int addressOffset = 0;
    int arraySize = 0;
};

struct DestOperand {
    RegisterFile file = RegisterFile::None;
    int index = 0;
    uint8_t writeMask = 0xf;   // bit 0 = x
    ConditionRule conditionRule = ConditionRule::None;
    std::array<uint8_t, 4> conditionSwizzle{{0, 1, 2, 3}};
};

struct Instruction {
    Opcode op = Opcode::MOV;
    bool saturate = false;         // the _SAT forms
    bool updatesCondition = false; // the C forms of the NV profiles
    char precision = 0;            // 'R', 'H', 'X' of the NV fragment profile
    DestOperand dst;
    std::array<SourceOperand, 3> src;
    int srcCount = 0;
    int textureUnit = 0;
    TextureTarget textureTarget = TextureTarget::None;
    int branchLabel = -1;          // BRA, CAL: index into Program::labels
    // KIL, BRA, CAL, RET of the NV profiles: the condition tested.
    ConditionRule conditionRule = ConditionRule::None;
    std::array<uint8_t, 4> conditionSwizzle{{0, 1, 2, 3}};
    int textOffset = 0;            // byte offset of the mnemonic
};

enum class ParameterKind : uint8_t { Constant, Environment, Local, State };

enum class StateItem : uint8_t {
    MaterialAmbient, MaterialDiffuse, MaterialSpecular, MaterialEmission,
    MaterialShininess,
    LightAmbient, LightDiffuse, LightSpecular, LightPosition,
    LightAttenuation, LightSpotDirection, LightHalf,
    LightModelAmbient, LightModelSceneColor,
    LightProductAmbient, LightProductDiffuse, LightProductSpecular,
    TexGenEye, TexGenObject,
    FogColor, FogParams,
    ClipPlane,
    PointSize, PointAttenuation,
    TexEnvColor,
    DepthRange,
    MatrixRow
};

enum class MatrixName : uint8_t {
    ModelView, Projection, ModelViewProjection, Texture, Palette, Program
};
enum class MatrixModifier : uint8_t {
    None, Inverse, Transpose, InverseTranspose
};

// One GL state vector a program reads. The meaning of the four
// components is the binding table of the extension texts (for example
// LightAttenuation is constant, linear, quadratic, spot exponent).
struct StateBinding {
    StateItem item = StateItem::FogColor;
    uint8_t face = 0;      // 0 front, 1 back: material, scene colour, light products
    uint8_t coord = 0;     // texgen s t r q; matrix row
    MatrixName matrix = MatrixName::ModelView;
    MatrixModifier modifier = MatrixModifier::None;
    int index = 0;         // light, texture unit, clip plane or matrix number
    bool operator==(const StateBinding& o) const {
        return item == o.item && face == o.face && coord == o.coord &&
               matrix == o.matrix && modifier == o.modifier && index == o.index;
    }
};

// One parameter binding of the program. uniformSlot is its element in
// the stage's uniform array of the lowered text, or -1 for a constant
// the lowered text spells as a literal.
struct Parameter {
    ParameterKind kind = ParameterKind::Constant;
    int index = 0;                       // Environment, Local
    StateBinding state;                  // State
    std::array<float, 4> value{{0, 0, 0, 0}};  // Constant
    bool arrayElement = false;
    int uniformSlot = -1;
};

enum class FogOption : uint8_t { None, Exp, Exp2, Linear };
enum class PrecisionHint : uint8_t { None, Fastest, Nicest };

struct Label {
    std::string name;
    int instruction = -1;   // the instruction the label precedes
};

struct TextureUse {
    int unit = 0;
    TextureTarget target = TextureTarget::None;
};

struct Program {
    ProgramKind kind = ProgramKind::Vertex;
    bool positionInvariant = false;
    FogOption fog = FogOption::None;
    PrecisionHint precisionHint = PrecisionHint::None;
    bool shadowOption = false;
    bool nvVertexProgram2 = false;
    bool nvVertexProgram3 = false;
    bool nvFragmentProgram = false;
    // Set: result.color[n] goes to draw buffer n. Clear: result.color
    // goes to every draw buffer.
    bool drawBuffersOption = false;
    // The window position a fragment program reads: its origin and
    // where in a pixel its centre lies.
    bool fragCoordOriginUpperLeft = false;
    bool fragCoordPixelCenterInteger = false;

    std::vector<Instruction> instructions;
    std::vector<Parameter> parameters;
    std::vector<Label> labels;
    std::vector<TextureUse> textures;   // one entry per unit used
    uint64_t attributesRead = 0;        // bit per attribute slot
    uint64_t resultsWritten = 0;        // bit per result slot

    // The counts the program queries report.
    int instructionCount = 0;
    int aluInstructionCount = 0;
    int texInstructionCount = 0;
    int texIndirectionCount = 0;
    int temporaryCount = 0;
    int parameterCount = 0;
    int attributeCount = 0;
    int addressRegisterCount = 0;
    int uniformSlotCount = 0;   // elements of the lowered uniform array
};

struct ParseResult {
    bool ok = false;
    int errorPosition = -1;     // byte offset of the first error, -1 when ok
    std::string errorString;    // empty when ok
    Program program;
};

// Parses the bytes of one program string. The text need not be
// terminated; a zero byte ends it early.
ParseResult parseProgram(ProgramKind kind, std::string_view text,
                         const ParseOptions& options);

struct LowerOptions {
    // The #version line of the lowered text, without the newline.
    std::string versionLine = "#version 130";
    // What every component of a temporary, an address register or the
    // condition register holds before its first write. The extension
    // texts leave it undefined. A result starts at (0, 0, 0, 1).
    float undefinedValue = 0.0f;
    // The number of blocks a program with branches may run before it is
    // stopped (the NV vertex profile leaves a loop that never ends
    // undefined).
    int maxExecutedBlocks = 65536;
    // The expression a position-invariant vertex program assigns to
    // gl_Position: the fixed-function transform of the position.
    std::string invariantPosition = "ftransform()";
    // Bit n set: the lookups of texture image unit n through a SHADOW1D,
    // SHADOW2D or SHADOWRECT target are written as lookups of the plain
    // target (1D, 2D, RECT), which return the filtered texel without a
    // comparison. The fragment program shadow text leaves a shadow lookup
    // of a texture without a depth format undefined; a draw sets the bit
    // of every such unit so that it returns what the plain target returns.
    std::uint64_t plainShadowUnits = 0;
};

struct LoweredSampler {
    int unit = 0;
    TextureTarget target = TextureTarget::None;
    std::string uniformName;
};

// The int uniform of every lowered fragment stage, and of the fixed-function
// fragment stage the draw route writes beside a vertex program: while it is
// nonzero the stage clamps its colour results to [0, 1] (fragment colour
// clamping, CLAMP_FRAGMENT_COLOR: GL 4.6 compatibility sections 15.2.3 and
// 18.1.1). The draw sets it from the clamp in effect.
inline constexpr const char kColorClampUniform[] = "appgl_asm_clamp_color";

struct LoweredProgram {
    bool ok = false;
    std::string error;          // an instruction the lowering does not cover
    std::string glsl;           // one whole shader
    std::string parameterUniform;   // name of the vec4 array, "" when unused
    int parameterUniformSize = 0;
    std::vector<LoweredSampler> samplers;
    std::vector<int> genericAttributes;      // vertex.attrib[n] read
    std::vector<std::string> genericAttributeNames;
    // What the vertex text assigns besides the position and the
    // colours: a draw needs these to pick the point size source and
    // the clip distances it enables.
    bool writesPointSize = false;
    unsigned clipResultsWritten = 0;        // bit n: result.clip[n]
    bool writesDepth = false;               // fragment: result.depth
    // fragment: the colour clamp uniform the text declares
    // (kColorClampUniform); "" for a vertex program
    std::string colorClampUniform;
};

LoweredProgram lowerToGlsl(const Program& program,
                           const LowerOptions& options = LowerOptions());

}  // namespace appgl::assembly
