#pragma once

// The program objects of ARB_vertex_program and ARB_fragment_program: their
// names, targets and strings, the program environment and local parameters,
// the program error position and string (section 2.14.1 of either extension
// text and its query section), and the record of the GLSL program a draw
// runs for the bound programs. One instance belongs to each context. The
// assembler (shader/AssemblyProgram.h) parses and lowers a program string;
// what the extension texts make GL state lives here.

#include "../../include/AppGL/glcorearb.h"
#include "../extensions/ExtensionAdvertising.h"
#include "../shader/AssemblyProgram.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace appgl {

// Tokens of the two extensions that the core header does not carry.
namespace assembly_tokens {
inline constexpr GLenum kVertexProgram = 0x8620;            // VERTEX_PROGRAM_ARB
inline constexpr GLenum kFragmentProgram = 0x8804;          // FRAGMENT_PROGRAM_ARB
inline constexpr GLenum kProgramFormatAscii = 0x8875;       // PROGRAM_FORMAT_ASCII_ARB
inline constexpr GLenum kProgramLength = 0x8627;
inline constexpr GLenum kProgramFormat = 0x8876;
inline constexpr GLenum kProgramBinding = 0x8677;
inline constexpr GLenum kProgramInstructions = 0x88A0;
inline constexpr GLenum kMaxProgramInstructions = 0x88A1;
inline constexpr GLenum kProgramNativeInstructions = 0x88A2;
inline constexpr GLenum kMaxProgramNativeInstructions = 0x88A3;
inline constexpr GLenum kProgramTemporaries = 0x88A4;
inline constexpr GLenum kMaxProgramTemporaries = 0x88A5;
inline constexpr GLenum kProgramNativeTemporaries = 0x88A6;
inline constexpr GLenum kMaxProgramNativeTemporaries = 0x88A7;
inline constexpr GLenum kProgramParameters = 0x88A8;
inline constexpr GLenum kMaxProgramParameters = 0x88A9;
inline constexpr GLenum kProgramNativeParameters = 0x88AA;
inline constexpr GLenum kMaxProgramNativeParameters = 0x88AB;
inline constexpr GLenum kProgramAttribs = 0x88AC;
inline constexpr GLenum kMaxProgramAttribs = 0x88AD;
inline constexpr GLenum kProgramNativeAttribs = 0x88AE;
inline constexpr GLenum kMaxProgramNativeAttribs = 0x88AF;
inline constexpr GLenum kProgramAddressRegisters = 0x88B0;
inline constexpr GLenum kMaxProgramAddressRegisters = 0x88B1;
inline constexpr GLenum kProgramNativeAddressRegisters = 0x88B2;
inline constexpr GLenum kMaxProgramNativeAddressRegisters = 0x88B3;
inline constexpr GLenum kMaxProgramLocalParameters = 0x88B4;
inline constexpr GLenum kMaxProgramEnvParameters = 0x88B5;
inline constexpr GLenum kProgramUnderNativeLimits = 0x88B6;
inline constexpr GLenum kProgramAluInstructions = 0x8805;
inline constexpr GLenum kProgramTexInstructions = 0x8806;
inline constexpr GLenum kProgramTexIndirections = 0x8807;
inline constexpr GLenum kProgramNativeAluInstructions = 0x8808;
inline constexpr GLenum kProgramNativeTexInstructions = 0x8809;
inline constexpr GLenum kProgramNativeTexIndirections = 0x880A;
inline constexpr GLenum kMaxProgramAluInstructions = 0x880B;
inline constexpr GLenum kMaxProgramTexInstructions = 0x880C;
inline constexpr GLenum kMaxProgramTexIndirections = 0x880D;
inline constexpr GLenum kMaxProgramNativeAluInstructions = 0x880E;
inline constexpr GLenum kMaxProgramNativeTexInstructions = 0x880F;
inline constexpr GLenum kMaxProgramNativeTexIndirections = 0x8810;
inline constexpr GLenum kProgramString = 0x8628;
inline constexpr GLenum kProgramErrorPosition = 0x864B;
inline constexpr GLenum kProgramErrorString = 0x8874;
inline constexpr GLenum kCurrentMatrix = 0x8641;
inline constexpr GLenum kTransposeCurrentMatrix = 0x88B7;
inline constexpr GLenum kCurrentMatrixStackDepth = 0x8640;
inline constexpr GLenum kMaxProgramMatrices = 0x862F;
inline constexpr GLenum kMaxProgramMatrixStackDepth = 0x862E;
inline constexpr GLenum kMatrix0 = 0x88C0;                  // MATRIX0_ARB
}  // namespace assembly_tokens

// The program matrices MATRIXi_ARB the context keeps (MAX_PROGRAM_MATRICES_ARB,
// at least eight) and the depth of each of their stacks
// (MAX_PROGRAM_MATRIX_STACK_DEPTH_ARB, at least one).
inline constexpr unsigned int kAssemblyProgramMatrices = 8;
inline constexpr unsigned int kAssemblyProgramMatrixStackDepth = 4;

// The implementation's own range of shader and program names, where the draw
// route keeps the GLSL programs it runs for the bound programs. The shared
// name pool of glCreateShader and glCreateProgram counts up from one.
inline constexpr GLuint kAssemblyInternalNameBase = 0xFFF00000u;

// The limits the context reports for a program target and hands to the
// assembler, so that a program a query calls legal loads.
struct AssemblyContextLimits {
    GLint textureImageUnits = 16;   // MAX_TEXTURE_IMAGE_UNITS
    GLint textureCoords = 8;        // MAX_TEXTURE_COORDS
    GLint textureUnits = 2;         // MAX_TEXTURE_UNITS
    GLint vertexAttribs = 16;       // MAX_VERTEX_ATTRIBS
    GLint lights = 8;               // MAX_LIGHTS
    GLint clipPlanes = 8;           // MAX_CLIP_PLANES
    GLint drawBuffers = 8;          // MAX_DRAW_BUFFERS
};
assembly::Limits assemblyProgramLimits(assembly::ProgramKind kind,
                                       const AssemblyContextLimits& context);

struct AssemblyProgramObject {
    GLenum target = 0;              // VERTEX_PROGRAM_ARB or FRAGMENT_PROGRAM_ARB
    std::string text;               // the bytes last loaded, as given
    bool valid = false;             // a program string loaded successfully
    std::uint64_t generation = 0;   // counts successful loads
    assembly::Program program;
    assembly::LoweredProgram lowered;
    // MAX_PROGRAM_LOCAL_PARAMETERS_ARB vectors, initially (0, 0, 0, 0);
    // empty until the first write.
    std::vector<std::array<float, 4>> locals;
};

// One program target: its default program object (name zero, never a
// program name for IsProgramARB), the bound name and the environment
// parameters every program object of the target shares.
struct AssemblyProgramTarget {
    GLuint bound = 0;
    AssemblyProgramObject defaultObject;
    std::vector<std::array<float, 4>> env;
    assembly::Limits limits;
    bool limitsKnown = false;
};

// The GLSL program a draw runs for one combination of the bound programs
// and the fixed-function state of the stage without a program: its shaders
// and program at names of the implementation's own range in the context's
// tables, and the locations its parameters are loaded at before each draw
// (the draw route, GLContextAssemblyDraw.inc.mm).
struct AssemblyDrawPair {
    GLuint program = 0;
    GLuint vertexShader = 0;
    GLuint fragmentShader = 0;
    bool built = false;             // linked; false: draws with it draw nothing
    bool refusalReported = false;
    std::string failure;
    GLint vertexParameterLocation = -1;
    GLint vertexParameterCount = 0;
    GLint fragmentParameterLocation = -1;
    GLint fragmentParameterCount = 0;
    // The fragment stage's colour clamp uniform (assembly::kColorClampUniform).
    GLint colorClampLocation = -1;
    std::uint64_t lastUse = 0;
    // The units each stage's lowering reads through the plain target in place
    // of a shadow target (assembly::LowerOptions::plainShadowUnits).
    std::uint64_t vertexPlainShadowUnits = 0;
    std::uint64_t fragmentPlainShadowUnits = 0;
};

struct AssemblyProgramContextState {
    // Named program objects: created by the first BindProgramARB of an
    // unused name; their name space is shared by both targets.
    std::unordered_map<GLuint, AssemblyProgramObject> objects;
    // Names GenProgramsARB returned that are not yet bound.
    std::unordered_set<GLuint> reservedNames;
    GLuint nextGeneratedName = 1;
    AssemblyProgramTarget vertex;
    AssemblyProgramTarget fragment;
    // The draw route: the programs built for draws, the next name of the
    // implementation's range, the nesting of drawing commands and a use
    // counter for the least recently used pair.
    std::unordered_map<std::string, AssemblyDrawPair> drawPairs;
    GLuint nextInternalName = 0;
    unsigned int drawScopeDepth = 0;
    std::uint64_t drawUseCounter = 0;
    // PROGRAM_ERROR_POSITION_ARB and PROGRAM_ERROR_STRING_ARB.
    GLint errorPosition = -1;
    std::string errorString;
};

}  // namespace appgl
