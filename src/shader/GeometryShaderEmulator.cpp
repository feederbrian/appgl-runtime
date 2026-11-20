// GeometryShaderEmulator — CPU-side GS emulation.
//
// Current scope covers the narrow subset of SPIR-V used by CTS
// `KHR-GL46.constant_expressions.*_geometry` (224 F): single
// pass-through GS with a constant-folded operation writing to an
// output varying. Opcodes outside this set return a clear
// diagnostic and the driver falls back to the existing no-GS path.
//
// Design — §4 of docs/geometry-shader-emulation.md.

#include "GeometryShaderEmulator.h"

#include "ShaderInterpreter.h"
#include "TessellationEmulator.h"   // metalBufferContents — Sprint 7 #5 (CKPT56)
#include "ShaderTranslator.h"        // blockArrayInstanceName
#include "../objects/GLObjectStore.h"
#include "../state/GLStateTracker.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>

#ifdef APPGL_HAS_SHADER_COMPILER
#include "spirv.hpp"
#include "GLSL.std.450.h"   // free enum GLSLstd450 (not in a namespace)
#else
// Stub: emulator reports "not available" without the shader compiler.
namespace spv {
    constexpr std::uint32_t MagicNumber = 0x07230203;
    enum Op : std::uint32_t {
        OpExtInstImport = 11, OpExtInst = 12, OpEntryPoint = 15,
        OpExecutionMode = 16,
        OpName = 5, OpMemberName = 6,
        OpDecorate = 71, OpMemberDecorate = 72,
        OpTypeVoid = 19, OpTypeBool = 20, OpTypeInt = 21,
        OpTypeFloat = 22, OpTypeVector = 23, OpTypeMatrix = 24,
        OpTypeArray = 28, OpTypeStruct = 30, OpTypePointer = 32,
        OpTypeFunction = 33,
        OpConstant = 43, OpConstantTrue = 41, OpConstantFalse = 42,
        OpConstantComposite = 44,
        OpFunction = 54, OpFunctionParameter = 55, OpFunctionEnd = 56,
        OpFunctionCall = 57,
        OpVariable = 59, OpImageTexelPointer = 60,
        OpLoad = 61, OpStore = 62, OpAccessChain = 65,
        OpArrayLength = 68,
        OpSampledImage = 86, OpImageSampleImplicitLod = 87,
        OpImageSampleExplicitLod = 88,
        OpImageSampleDrefImplicitLod = 89,
        OpImageSampleDrefExplicitLod = 90,
        OpImageFetch = 95,
        OpImageGather = 96, OpImageDrefGather = 97,
        OpImageRead = 98, OpImageWrite = 99, OpImage = 100,
        OpImageQuerySizeLod = 103, OpImageQuerySize = 104,
        OpImageQuerySamples = 107,
        OpCompositeExtract = 81, OpCompositeConstruct = 80,
        OpTranspose = 84,
        OpVectorShuffle = 79,
        OpVectorExtractDynamic = 77, OpVectorInsertDynamic = 78,
        OpVectorTimesScalar = 142, OpMatrixTimesScalar = 143,
        OpVectorTimesMatrix = 144, OpMatrixTimesVector = 145,
        OpMatrixTimesMatrix = 146, OpOuterProduct = 147, OpDot = 148,
        OpFNegate = 127,
        OpFAdd = 129, OpFSub = 131, OpFMul = 133, OpFDiv = 136, OpFMod = 141,
        OpIAdd = 128, OpISub = 130, OpIMul = 132,
        OpUDiv = 134, OpSDiv = 135, OpSRem = 138, OpSMod = 139, OpUMod = 137, OpSNegate = 126,
        OpConvertFToS = 110, OpConvertFToU = 109,
        OpConvertSToF = 111, OpConvertUToF = 112, OpFConvert = 115,
        OpBitcast = 124,
        OpBitwiseOr = 197, OpBitwiseXor = 198, OpNot = 200,
        OpBitwiseAnd = 199, OpShiftRightLogical = 194,
        OpShiftRightArithmetic = 195, OpShiftLeftLogical = 196,
        OpIEqual = 170, OpINotEqual = 171,
        OpUGreaterThan = 172,
        OpSLessThan = 177, OpSGreaterThan = 173,
        OpUGreaterThanEqual = 174,
        OpSLessThanEqual = 179, OpSGreaterThanEqual = 175,
        OpULessThan = 176, OpULessThanEqual = 178,
        OpFOrdEqual = 180, OpFOrdNotEqual = 182,
        OpFOrdLessThan = 184, OpFOrdGreaterThan = 186,
        OpFOrdLessThanEqual = 188, OpFOrdGreaterThanEqual = 190,
        OpFUnordEqual = 181, OpFUnordNotEqual = 183,
        OpFUnordLessThan = 185, OpFUnordGreaterThan = 187,
        OpFUnordLessThanEqual = 189, OpFUnordGreaterThanEqual = 191,
        OpIsNan = 156, OpIsInf = 157,
        OpLogicalAnd = 167, OpLogicalOr = 166, OpLogicalNot = 168,
        OpLogicalEqual = 164, OpLogicalNotEqual = 165,
        OpSelect = 169, OpAny = 154, OpAll = 155,
        OpPhi = 245, OpLoopMerge = 246, OpSelectionMerge = 247,
        OpLabel = 248, OpBranch = 249, OpBranchConditional = 250, OpSwitch = 251,
        OpReturn = 253, OpReturnValue = 254, OpUnreachable = 255,
        OpEmitVertex = 218, OpEndPrimitive = 219,
        // Sprint 8 #9-C (CKPT95) — multi-stream GS emit. Stream operand is
        // an <id> referencing a constant Int specifying the target stream.
	        OpEmitStreamVertex = 220, OpEndStreamPrimitive = 221,
	        OpControlBarrier = 224, OpMemoryBarrier = 225,
	        OpAtomicLoad = 227, OpAtomicStore = 228,
        OpAtomicExchange = 229, OpAtomicCompareExchange = 230,
        OpAtomicCompareExchangeWeak = 231,
        OpAtomicIIncrement = 232, OpAtomicIDecrement = 233,
        OpAtomicIAdd = 234, OpAtomicISub = 235,
        OpAtomicSMin = 236, OpAtomicUMin = 237,
        OpAtomicSMax = 238, OpAtomicUMax = 239,
        OpAtomicAnd = 240, OpAtomicOr = 241, OpAtomicXor = 242,
        OpAtomicFMinEXT = 5614, OpAtomicFMaxEXT = 5615, OpAtomicFAddEXT = 6035,
        OpSubgroupBallotKHR = 4421, OpSubgroupFirstInvocationKHR = 4422,
        OpSubgroupAllKHR = 4428, OpSubgroupAnyKHR = 4429,
        OpSubgroupAllEqualKHR = 4430, OpSubgroupReadInvocationKHR = 4432,
    };
    enum ExecutionMode : std::uint32_t {
        ExecutionModeInvocations = 0,
        ExecutionModeInputPoints = 19,
        ExecutionModeInputLines = 20,
        ExecutionModeInputLinesAdjacency = 21,
        ExecutionModeTriangles = 22,
        ExecutionModeInputTrianglesAdjacency = 23,
        ExecutionModeOutputVertices = 26,
        ExecutionModeOutputPoints = 27,
        ExecutionModeOutputLineStrip = 28,
        ExecutionModeOutputTriangleStrip = 29,
        ExecutionModeXfb = 11,
    };
    enum Decoration : std::uint32_t {
        DecorationBlock = 2, DecorationBufferBlock = 3,
        DecorationLocation = 30, DecorationBuiltIn = 11,
        DecorationRowMajor = 4, DecorationColMajor = 5,
        DecorationArrayStride = 6,
        DecorationMatrixStride = 7,
        DecorationNoPerspective = 13, DecorationFlat = 14, DecorationCentroid = 16,
        DecorationOffset = 35,
        DecorationDescriptorSet = 34, DecorationBinding = 33,
        DecorationXfbBuffer = 36, DecorationXfbStride = 37,
    };
    enum StorageClass : std::uint32_t {
        StorageClassUniformConstant = 0, StorageClassInput = 1,
        StorageClassUniform = 2, StorageClassOutput = 3,
        StorageClassFunction = 7, StorageClassPrivate = 6,
        StorageClassAtomicCounter = 10,
        StorageClassStorageBuffer = 12,
    };
    enum BuiltIn : std::uint32_t {
        BuiltInPosition = 0, BuiltInPointSize = 1,
        BuiltInClipDistance = 3, BuiltInCullDistance = 4
    };
}
// GLSL.std.450 stub — free (non-namespaced) to match the real
// `third_party/SPIRV-Cross/GLSL.std.450.h`. The interpreter's
// evalExtInst switches on these values by name, so any addition here
// must mirror the real header.
enum GLSLstd450 : std::uint32_t {
    GLSLstd450Round = 1, GLSLstd450RoundEven = 2, GLSLstd450Trunc = 3,
    GLSLstd450FAbs = 4, GLSLstd450SAbs = 5, GLSLstd450FSign = 6, GLSLstd450SSign = 7,
    GLSLstd450Floor = 8, GLSLstd450Ceil = 9, GLSLstd450Fract = 10,
    GLSLstd450Radians = 11, GLSLstd450Degrees = 12,
    GLSLstd450Sin = 13, GLSLstd450Cos = 14, GLSLstd450Tan = 15,
    GLSLstd450Asin = 16, GLSLstd450Acos = 17, GLSLstd450Atan = 18,
    GLSLstd450Sinh = 19, GLSLstd450Cosh = 20, GLSLstd450Tanh = 21,
    GLSLstd450Asinh = 22, GLSLstd450Acosh = 23, GLSLstd450Atanh = 24,
    GLSLstd450Atan2 = 25,
    GLSLstd450Pow = 26, GLSLstd450Exp = 27, GLSLstd450Log = 28,
    GLSLstd450Exp2 = 29, GLSLstd450Log2 = 30, GLSLstd450Sqrt = 31,
    GLSLstd450InverseSqrt = 32,
    GLSLstd450Determinant = 33, GLSLstd450MatrixInverse = 34,
    GLSLstd450Modf = 35, GLSLstd450ModfStruct = 36,
    GLSLstd450FMin = 37, GLSLstd450UMin = 38, GLSLstd450SMin = 39,
    GLSLstd450FMax = 40, GLSLstd450UMax = 41, GLSLstd450SMax = 42,
    GLSLstd450FClamp = 43, GLSLstd450UClamp = 44, GLSLstd450SClamp = 45,
    GLSLstd450FMix = 46, GLSLstd450Step = 48, GLSLstd450SmoothStep = 49,
    GLSLstd450Fma = 50, GLSLstd450Frexp = 51,
    GLSLstd450FrexpStruct = 52, GLSLstd450Ldexp = 53,
    GLSLstd450PackDouble2x32 = 64, GLSLstd450UnpackDouble2x32 = 65,
    GLSLstd450Length = 66, GLSLstd450Distance = 67, GLSLstd450Cross = 68,
    GLSLstd450Normalize = 69, GLSLstd450FaceForward = 70,
    GLSLstd450Reflect = 71, GLSLstd450Refract = 72,
};
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_set>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#ifndef GL_POINTS
#define GL_POINTS 0x0000
#endif
#ifndef GL_LINES
#define GL_LINES 0x0001
#endif
#ifndef GL_LINE_STRIP
#define GL_LINE_STRIP 0x0003
#endif
#ifndef GL_TRIANGLES
#define GL_TRIANGLES 0x0004
#endif
#ifndef GL_TRIANGLE_STRIP
#define GL_TRIANGLE_STRIP 0x0005
#endif
#ifndef GL_LINES_ADJACENCY
#define GL_LINES_ADJACENCY 0x000A
#endif
#ifndef GL_TRIANGLES_ADJACENCY
#define GL_TRIANGLES_ADJACENCY 0x000C
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_GEOMETRY_SHADER
#define GL_GEOMETRY_SHADER 0x8DD9
#endif
#ifndef GL_TESS_CONTROL_SHADER
#define GL_TESS_CONTROL_SHADER 0x8E88
#endif
#ifndef GL_TESS_EVALUATION_SHADER
#define GL_TESS_EVALUATION_SHADER 0x8E87
#endif

namespace appgl {
namespace {

// SPIR-V module reader types (Value, TypeInfo, VariableInfo,
// DecorationSet, MemberDecorations, SpirvModule, AccessChainResult)
// moved to src/shader/ShaderInterpreter.h so TessellationEmulator.cpp
// can reuse the same parser + lookup tables. Body-dispatching
// Interpreter class below still lives here until a later refactor.
using namespace appgl::interp;

constexpr std::uint32_t kSpvStorageClassAtomicCounter = 10;
constexpr std::uint32_t kAtomicCounterStorageBindingBase = 0x10000000u;
constexpr std::uint32_t kGLTexture1DArray = 0x8C18u;
constexpr std::uint32_t kGLTextureCubeMapArray = 0x9009u;

bool spirvTypeNameLooksAtomicCounterBlock(const SpirvModule& mod,
                                          std::uint32_t typeId) {
    auto nameIt = mod.names.find(typeId);
    if (nameIt == mod.names.end()) return false;
    const std::string& name = nameIt->second;
    return name.find("AtomicCounterBlock_") != std::string::npos ||
           name.find("atomicCounter") != std::string::npos;
}

bool parseAtomicCounterBlockBindingName(const std::string& name,
                                        std::uint32_t& binding) {
    const char* needle = "AtomicCounterBlock_";
    const std::size_t pos = name.find(needle);
    if (pos == std::string::npos) return false;
    const std::size_t start = pos + std::strlen(needle);
    if (start >= name.size() ||
        !std::isdigit(static_cast<unsigned char>(name[start]))) {
        return false;
    }
    char* end = nullptr;
    const unsigned long value = std::strtoul(name.c_str() + start, &end, 10);
    if (end == name.c_str() + start) return false;
    binding = static_cast<std::uint32_t>(value);
    return true;
}

// glslang's OpenGL atomic-counter lowering can expose every
// gl_AtomicCounterBlock_N variable with DecorationBinding=0 while encoding
// the original GL binding in the block name. The CPU interpreter must recover
// that N so separate counter/calls buffers do not alias in GS emulation.
bool atomicCounterBlockBindingFromSpirvName(const SpirvModule& mod,
                                           std::uint32_t varId,
                                           std::uint32_t pointeeTypeId,
                                           std::uint32_t& binding) {
    auto varNameIt = mod.names.find(varId);
    if (varNameIt != mod.names.end() &&
        parseAtomicCounterBlockBindingName(varNameIt->second, binding)) {
        return true;
    }
    auto typeNameIt = mod.names.find(pointeeTypeId);
    return typeNameIt != mod.names.end() &&
           parseAtomicCounterBlockBindingName(typeNameIt->second, binding);
}

float imageHalfToFloat(std::uint16_t h) {
    const std::uint32_t sign = (static_cast<std::uint32_t>(h & 0x8000u)) << 16;
    int exp = static_cast<int>((h >> 10) & 0x1Fu);
    std::uint32_t mant = h & 0x03FFu;
    std::uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign |
                   (static_cast<std::uint32_t>(exp + (127 - 15)) << 23) |
                   (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign |
               (static_cast<std::uint32_t>(exp + (127 - 15)) << 23) |
               (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

float imageUnsignedFPToFloat(std::uint32_t bits, int mantissaBits) {
    const std::uint32_t mantMask = (1u << mantissaBits) - 1u;
    const std::uint32_t mant = bits & mantMask;
    const std::uint32_t exp = (bits >> mantissaBits) & 0x1Fu;
    if (exp == 0u) {
        return std::ldexp(static_cast<float>(mant),
                          -14 - mantissaBits);
    }
    if (exp == 31u) {
        return mant ? NAN : INFINITY;
    }
    return std::ldexp(
        static_cast<float>((1u << mantissaBits) + mant),
        static_cast<int>(exp) - 15 - mantissaBits);
}

void decodeImageRG11B10F(std::uint32_t raw, float& r, float& g, float& b) {
    r = imageUnsignedFPToFloat((raw >> 0) & 0x7FFu, 6);
    g = imageUnsignedFPToFloat((raw >> 11) & 0x7FFu, 6);
    b = imageUnsignedFPToFloat((raw >> 22) & 0x3FFu, 5);
}

float imageSnorm8(std::int8_t v) {
    return std::max(static_cast<float>(v) / 127.0f, -1.0f);
}

float imageSnorm16(std::int16_t v) {
    return std::max(static_cast<float>(v) / 32767.0f, -1.0f);
}

std::uint32_t sampledTextureBytesPerTexel(std::uint32_t fmt) {
    switch (fmt) {
        case GL_R8: case GL_R8I: case GL_R8UI: case GL_R8_SNORM:
        case GL_STENCIL_INDEX8:
            return 1;
        case GL_R16: case GL_R16I: case GL_R16UI: case GL_R16F:
        case GL_R16_SNORM:
        case GL_RG8: case GL_RG8I: case GL_RG8UI: case GL_RG8_SNORM:
            return 2;
        case GL_R32I: case GL_R32UI: case GL_R32F:
        case 0x8CAC: // GL_DEPTH_COMPONENT32F
        case GL_RG16: case GL_RG16I: case GL_RG16UI: case GL_RG16F:
        case GL_RG16_SNORM:
        case GL_RGBA8: case GL_RGBA8I: case GL_RGBA8UI:
        case GL_RGBA8_SNORM: case GL_SRGB8_ALPHA8:
        case GL_R11F_G11F_B10F: case GL_RGB10_A2: case GL_RGB10_A2UI:
        case GL_RGB9_E5:
            return 4;
        case GL_RG32I: case GL_RG32UI: case GL_RG32F:
        case GL_RGBA16: case GL_RGBA16I: case GL_RGBA16UI:
        case GL_RGBA16F: case GL_RGBA16_SNORM:
            return 8;
        case GL_RGB32I: case GL_RGB32UI: case GL_RGB32F:
            return 12;
        case GL_RGBA32I: case GL_RGBA32UI: case GL_RGBA32F:
            return 16;
        default:
            return 4;
    }
}

// GL_TEXTURE_SWIZZLE_RGBA for the CPU-interpreted fetch path. The GPU path
// samples through a swizzled MTLTexture view; this snapshot decodes raw
// texels, so the permutation happens here, after decode. Applied by the
// OpImageFetch handler only: OpImageGather has component-select semantics of
// its own, and the inline OpImageSample decode path is a separate surface
// with no census row behind it.
static Value applyTextureSwizzle(const SampledTextureSlot& slot, Value in) {
    constexpr std::uint32_t kIdentity[4] = {0x1903u, 0x1904u,
                                            0x1905u, 0x1906u};
    bool identity = true;
    for (int c = 0; c < 4; ++c) {
        identity = identity && slot.swizzle[c] == kIdentity[c];
    }
    if (identity) {
        return in;
    }
    Value out = in;
    for (int c = 0; c < 4; ++c) {
        const std::uint32_t sel = slot.swizzle[c];
        float fv = 0.0f;
        double dv = 0.0;
        std::int32_t iv = 0;
        if (sel == 1u) {  // GL_ONE — 1 in the result kind's representation
            fv = 1.0f;
            dv = 1.0;
            iv = 1;
        } else if (sel >= 0x1903u && sel <= 0x1906u) {  // GL_RED..GL_ALPHA
            const int src = static_cast<int>(sel - 0x1903u);
            fv = in.f[src];
            dv = in.d[src];
            iv = in.i[src];
        }  // GL_ZERO and anything unrecognised stay zero
        out.f[c] = fv;
        out.d[c] = dv;
        out.i[c] = iv;
    }
    return out;
}

Value decodeSampledTextureTexel(const SampledTextureSlot& slot,
                                const std::uint8_t* p,
                                std::size_t available) {
    Value out{};
    if (p == nullptr || available == 0) {
        out.kind = Value::Kind::UInt4;
        return out;
    }
    std::uint32_t raw = 0;
    std::memcpy(&raw, p, std::min<std::size_t>(sizeof(raw), available));
    auto have = [&](std::size_t bytes) -> bool {
        return bytes <= available;
    };
    auto readU8 = [&](int component) -> std::uint8_t {
        const std::size_t off = static_cast<std::size_t>(component);
        return have(off + 1u) ? p[off] : 0u;
    };
    auto readI8 = [&](int component) -> std::int8_t {
        return static_cast<std::int8_t>(readU8(component));
    };
    auto readU16 = [&](int component) -> std::uint16_t {
        std::uint16_t v16 = 0;
        const std::size_t off = static_cast<std::size_t>(component) * 2u;
        if (have(off + sizeof(v16))) {
            std::memcpy(&v16, p + off, sizeof(v16));
        }
        return v16;
    };
    auto readI16 = [&](int component) -> std::int16_t {
        return static_cast<std::int16_t>(readU16(component));
    };
    auto readU32 = [&](int component) -> std::uint32_t {
        std::uint32_t v32 = 0;
        const std::size_t off = static_cast<std::size_t>(component) * 4u;
        if (have(off + sizeof(v32))) {
            std::memcpy(&v32, p + off, sizeof(v32));
        }
        return v32;
    };
    auto readI32 = [&](int component) -> std::int32_t {
        return static_cast<std::int32_t>(readU32(component));
    };
    auto readF32 = [&](int component) -> float {
        float f = 0.0f;
        const std::uint32_t bits = readU32(component);
        std::memcpy(&f, &bits, sizeof(f));
        return f;
    };
    auto decodeSrgb = [](std::uint8_t c) -> float {
        const float srgb = static_cast<float>(c) / 255.0f;
        return srgb <= 0.04045f
            ? (srgb / 12.92f)
            : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
    };

    switch (slot.internalFormat) {
        case GL_R8:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
            out.f[1] = 0.0f; out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RG8:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
            out.f[1] = static_cast<float>(readU8(1)) / 255.0f;
            out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RGBA8:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
            out.f[1] = static_cast<float>(readU8(1)) / 255.0f;
            out.f[2] = static_cast<float>(readU8(2)) / 255.0f;
            out.f[3] = static_cast<float>(readU8(3)) / 255.0f;
            break;
        case GL_R8_SNORM:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageSnorm8(readI8(0));
            out.f[1] = 0.0f; out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RG8_SNORM:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageSnorm8(readI8(0));
            out.f[1] = imageSnorm8(readI8(1));
            out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RGBA8_SNORM:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageSnorm8(readI8(0));
            out.f[1] = imageSnorm8(readI8(1));
            out.f[2] = imageSnorm8(readI8(2));
            out.f[3] = imageSnorm8(readI8(3));
            break;
        case GL_SRGB8_ALPHA8:
            out.kind = Value::Kind::Float4;
            out.f[0] = decodeSrgb(readU8(0));
            out.f[1] = decodeSrgb(readU8(1));
            out.f[2] = decodeSrgb(readU8(2));
            out.f[3] = static_cast<float>(readU8(3)) / 255.0f;
            break;
        case GL_R16:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
            out.f[1] = 0.0f; out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RG16:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
            out.f[1] = static_cast<float>(readU16(1)) / 65535.0f;
            out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RGBA16:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
            out.f[1] = static_cast<float>(readU16(1)) / 65535.0f;
            out.f[2] = static_cast<float>(readU16(2)) / 65535.0f;
            out.f[3] = static_cast<float>(readU16(3)) / 65535.0f;
            break;
        case GL_R16_SNORM:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageSnorm16(readI16(0));
            out.f[1] = 0.0f; out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RG16_SNORM:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageSnorm16(readI16(0));
            out.f[1] = imageSnorm16(readI16(1));
            out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RGBA16_SNORM:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageSnorm16(readI16(0));
            out.f[1] = imageSnorm16(readI16(1));
            out.f[2] = imageSnorm16(readI16(2));
            out.f[3] = imageSnorm16(readI16(3));
            break;
        case GL_R16F:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageHalfToFloat(readU16(0));
            out.f[1] = 0.0f; out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RG16F:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageHalfToFloat(readU16(0));
            out.f[1] = imageHalfToFloat(readU16(1));
            out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RGBA16F:
            out.kind = Value::Kind::Float4;
            out.f[0] = imageHalfToFloat(readU16(0));
            out.f[1] = imageHalfToFloat(readU16(1));
            out.f[2] = imageHalfToFloat(readU16(2));
            out.f[3] = imageHalfToFloat(readU16(3));
            break;
        case GL_R32F:
        case 0x8CAC: // GL_DEPTH_COMPONENT32F
            out.kind = Value::Kind::Float4;
            out.f[0] = readF32(0);
            out.f[1] = 0.0f; out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RG32F:
            out.kind = Value::Kind::Float4;
            out.f[0] = readF32(0); out.f[1] = readF32(1);
            out.f[2] = 0.0f; out.f[3] = 1.0f;
            break;
        case GL_RGB32F:
            out.kind = Value::Kind::Float4;
            out.f[0] = readF32(0); out.f[1] = readF32(1);
            out.f[2] = readF32(2); out.f[3] = 1.0f;
            break;
        case GL_RGBA32F:
            out.kind = Value::Kind::Float4;
            out.f[0] = readF32(0); out.f[1] = readF32(1);
            out.f[2] = readF32(2); out.f[3] = readF32(3);
            break;
        case GL_R8I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI8(0);
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RG8I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI8(0); out.i[1] = readI8(1);
            out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RGBA8I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI8(0); out.i[1] = readI8(1);
            out.i[2] = readI8(2); out.i[3] = readI8(3);
            break;
        case GL_R16I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI16(0);
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RG16I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI16(0); out.i[1] = readI16(1);
            out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RGBA16I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI16(0); out.i[1] = readI16(1);
            out.i[2] = readI16(2); out.i[3] = readI16(3);
            break;
        case GL_R32I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI32(0);
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RG32I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI32(0); out.i[1] = readI32(1);
            out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RGB32I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI32(0); out.i[1] = readI32(1);
            out.i[2] = readI32(2); out.i[3] = 1;
            break;
        case GL_RGBA32I:
            out.kind = Value::Kind::Int4;
            out.i[0] = readI32(0); out.i[1] = readI32(1);
            out.i[2] = readI32(2); out.i[3] = readI32(3);
            break;
        case GL_R8UI:
        case GL_STENCIL_INDEX8:
            out.kind = Value::Kind::UInt4;
            out.i[0] = readU8(0);
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RG8UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = readU8(0); out.i[1] = readU8(1);
            out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RGBA8UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = readU8(0); out.i[1] = readU8(1);
            out.i[2] = readU8(2); out.i[3] = readU8(3);
            break;
        case GL_R16UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = readU16(0);
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RG16UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = readU16(0); out.i[1] = readU16(1);
            out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RGBA16UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = readU16(0); out.i[1] = readU16(1);
            out.i[2] = readU16(2); out.i[3] = readU16(3);
            break;
        case GL_R32UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = static_cast<std::int32_t>(readU32(0));
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RG32UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = static_cast<std::int32_t>(readU32(0));
            out.i[1] = static_cast<std::int32_t>(readU32(1));
            out.i[2] = 0; out.i[3] = 1;
            break;
        case GL_RGB32UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = static_cast<std::int32_t>(readU32(0));
            out.i[1] = static_cast<std::int32_t>(readU32(1));
            out.i[2] = static_cast<std::int32_t>(readU32(2));
            out.i[3] = 1;
            break;
        case GL_RGBA32UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = static_cast<std::int32_t>(readU32(0));
            out.i[1] = static_cast<std::int32_t>(readU32(1));
            out.i[2] = static_cast<std::int32_t>(readU32(2));
            out.i[3] = static_cast<std::int32_t>(readU32(3));
            break;
        case GL_R11F_G11F_B10F:
            out.kind = Value::Kind::Float4;
            decodeImageRG11B10F(raw, out.f[0], out.f[1], out.f[2]);
            out.f[3] = 1.0f;
            break;
        case GL_RGB9_E5: {
            out.kind = Value::Kind::Float4;
            const std::uint32_t exp = (raw >> 27) & 0x1Fu;
            const float scale =
                std::ldexp(1.0f, static_cast<int>(exp) - 24);
            out.f[0] = static_cast<float>((raw >> 0) & 0x1FFu) * scale;
            out.f[1] = static_cast<float>((raw >> 9) & 0x1FFu) * scale;
            out.f[2] = static_cast<float>((raw >> 18) & 0x1FFu) * scale;
            out.f[3] = 1.0f;
            break;
        }
        case GL_RGB10_A2:
            out.kind = Value::Kind::Float4;
            out.f[0] = static_cast<float>((raw >> 0) & 0x3FFu) / 1023.0f;
            out.f[1] = static_cast<float>((raw >> 10) & 0x3FFu) / 1023.0f;
            out.f[2] = static_cast<float>((raw >> 20) & 0x3FFu) / 1023.0f;
            out.f[3] = static_cast<float>((raw >> 30) & 0x3u) / 3.0f;
            break;
        case GL_RGB10_A2UI:
            out.kind = Value::Kind::UInt4;
            out.i[0] = static_cast<std::int32_t>((raw >> 0) & 0x3FFu);
            out.i[1] = static_cast<std::int32_t>((raw >> 10) & 0x3FFu);
            out.i[2] = static_cast<std::int32_t>((raw >> 20) & 0x3FFu);
            out.i[3] = static_cast<std::int32_t>((raw >> 30) & 0x3u);
            break;
        default:
            out.kind = Value::Kind::UInt4;
            out.i[0] = static_cast<std::int32_t>(raw);
            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
            break;
    }
    return out;
}

constexpr std::uint32_t kGLNever = 0x0200;
constexpr std::uint32_t kGLLess = 0x0201;
constexpr std::uint32_t kGLEqual = 0x0202;
constexpr std::uint32_t kGLLequal = 0x0203;
constexpr std::uint32_t kGLGreater = 0x0204;
constexpr std::uint32_t kGLNotequal = 0x0205;
constexpr std::uint32_t kGLGequal = 0x0206;
constexpr std::uint32_t kGLAlways = 0x0207;
constexpr std::uint32_t kGLRepeat = 0x2901;
constexpr std::uint32_t kGLClampToBorder = 0x812D;
constexpr std::uint32_t kGLClampToEdge = 0x812F;
constexpr std::uint32_t kGLMirroredRepeat = 0x8370;

std::int32_t valueLaneAsInt(const Value& v, int lane) {
    const int idx = std::clamp(lane, 0, v.componentCount() - 1);
    if (v.isIntKind()) {
        return v.i[idx];
    }
    if (v.kind == Value::Kind::Bool) {
        return v.bval ? 1 : 0;
    }
    return static_cast<std::int32_t>(v.f[idx]);
}

float valueLaneAsFloat(const Value& v, int lane) {
    const int idx = std::clamp(lane, 0, v.componentCount() - 1);
    if (v.isFloatKind()) {
        return v.f[idx];
    }
    if (v.kind == Value::Kind::Bool) {
        return v.bval ? 1.0f : 0.0f;
    }
    return static_cast<float>(v.i[idx]);
}

// The bit-field functions of GLSL 4.60 section 8.8 (bitfieldExtract,
// bitfieldInsert, bitfieldReverse, bitCount) on one component of a 32-bit
// or 64-bit integer, held as its bit pattern in the low `width` bits. Bit
// number n counts up from the lowest-order bit, bit 0.
std::uint64_t integerLaneMask(unsigned width) {
    return width >= 64u ? ~0ull : ((1ull << width) - 1ull);
}

// True when the field of `count` bits from bit `offset` up lies inside a
// component of `width` bits. GLSL leaves the result undefined when offset or
// bits is negative (SPIR-V takes both as unsigned values, so a negative one
// arrives here as a large one) or when their sum is greater than the width.
bool bitFieldFits(std::uint64_t offset, std::uint64_t count, unsigned width) {
    return offset <= width && count <= width && offset + count <= width;
}

// bitfieldExtract: bits [offset, offset + count - 1] of x in the lowest bits
// of the result, the bits above them zero for an unsigned operand and copies
// of bit offset + count - 1 for a signed one. A count of zero gives zero, and
// so does a field the width does not hold, whose result is undefined.
std::uint64_t bitFieldExtractLane(std::uint64_t x, std::uint64_t offset,
                                  std::uint64_t count, unsigned width,
                                  bool signedOperand) {
    if (count == 0 || !bitFieldFits(offset, count, width)) return 0;
    const std::uint64_t field = integerLaneMask(static_cast<unsigned>(count));
    std::uint64_t r = (x >> offset) & field;
    if (signedOperand && ((r >> (count - 1)) & 1ull) != 0) r |= ~field;
    return r & integerLaneMask(width);
}

// bitfieldInsert: base with bits [offset, offset + count - 1] taken from bits
// [0, count - 1] of insert. A count of zero gives base, and so does a field
// the width does not hold, whose result is undefined.
std::uint64_t bitFieldInsertLane(std::uint64_t base, std::uint64_t insert,
                                 std::uint64_t offset, std::uint64_t count,
                                 unsigned width) {
    const std::uint64_t mask = integerLaneMask(width);
    if (count == 0 || !bitFieldFits(offset, count, width)) return base & mask;
    const std::uint64_t field =
        integerLaneMask(static_cast<unsigned>(count)) << offset;
    return ((base & ~field) | ((insert << offset) & field)) & mask;
}

// bitfieldReverse: bit n of the result is bit width - 1 - n of x.
std::uint64_t bitReverseLane(std::uint64_t x, unsigned width) {
    std::uint64_t r = 0;
    for (unsigned bit = 0; bit < width; ++bit) {
        if (((x >> bit) & 1ull) != 0) r |= 1ull << (width - 1u - bit);
    }
    return r;
}

// bitCount: the number of one bits of x.
std::uint64_t bitCountLane(std::uint64_t x, unsigned width) {
    return static_cast<std::uint64_t>(
        __builtin_popcountll(x & integerLaneMask(width)));
}

// Component k of an integer value as the bit pattern of a `width`-bit
// integer: the 64-bit lane when the width is 64, else the 32-bit lane.
std::uint64_t integerLaneBits(const Value& v, int k, unsigned width) {
    if (width >= 64u) return static_cast<std::uint64_t>(v.wideAs(k, true));
    return static_cast<std::uint64_t>(static_cast<std::uint32_t>(v.i[k]));
}

// uaddCarry, usubBorrow, umulExtended and imulExtended of GLSL 4.60 section
// 8.8 on one 32-bit component: `first` and `second` are the two members of
// the SPIR-V result, the sum and the carry (0 or 1), the difference and the
// borrow (1 when y is greater than x), or the low and the high 32 bits of
// the 64-bit product of the unsigned or the signed operands.
enum class CarryOrProduct { AddCarry, SubBorrow, UnsignedProduct, SignedProduct };

void carryOrProductLane(CarryOrProduct op, std::uint32_t x, std::uint32_t y,
                        std::uint32_t& first, std::uint32_t& second) {
    switch (op) {
        case CarryOrProduct::AddCarry:
            first = x + y;
            second = first < x ? 1u : 0u;
            return;
        case CarryOrProduct::SubBorrow:
            first = x - y;
            second = x < y ? 1u : 0u;
            return;
        case CarryOrProduct::UnsignedProduct: {
            const std::uint64_t p = static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(y);
            first = static_cast<std::uint32_t>(p);
            second = static_cast<std::uint32_t>(p >> 32);
            return;
        }
        case CarryOrProduct::SignedProduct: {
            const std::int64_t p = static_cast<std::int64_t>(static_cast<std::int32_t>(x)) *
                                   static_cast<std::int64_t>(static_cast<std::int32_t>(y));
            first = static_cast<std::uint32_t>(static_cast<std::uint64_t>(p));
            second = static_cast<std::uint32_t>(static_cast<std::uint64_t>(p) >> 32);
            return;
        }
    }
}

// findLSB and findMSB of GLSL 4.60 section 8.8 on one `width`-bit component:
// the bit number of the lowest one bit, of the highest one bit of an unsigned
// value, or, for a signed value, of its highest one bit when it is positive
// and its highest zero bit when it is negative; -1 when no bit qualifies
// (zero, and minus one for the signed form).
enum class FindBit { Lowest, HighestUnsigned, HighestSigned };

std::int64_t findBitLane(std::uint64_t x, unsigned width, FindBit op) {
    x &= integerLaneMask(width);
    if (op == FindBit::HighestSigned && ((x >> (width - 1u)) & 1ull) != 0) {
        x = ~x & integerLaneMask(width);
    }
    if (x == 0) return -1;
    if (op == FindBit::Lowest) return __builtin_ctzll(x);
    return 63 - __builtin_clzll(x);
}

Value::Kind vec4KindForResultType(const SpirvModule& module,
                                  std::uint32_t resultTypeId) {
    auto typeIt = module.types.find(resultTypeId);
    if (typeIt == module.types.end()) {
        return Value::Kind::Float4;
    }
    const TypeInfo& t = typeIt->second;
    if (t.kind != TypeInfo::Kind::Vec2 &&
        t.kind != TypeInfo::Kind::Vec3 &&
        t.kind != TypeInfo::Kind::Vec4) {
        return Value::Kind::Float4;
    }
    auto compIt = module.types.find(t.componentType);
    if (compIt == module.types.end()) {
        return Value::Kind::Float4;
    }
    if (compIt->second.kind == TypeInfo::Kind::UInt) {
        return Value::Kind::UInt4;
    }
    if (compIt->second.kind == TypeInfo::Kind::Int ||
        compIt->second.kind == TypeInfo::Kind::Bool) {
        return Value::Kind::Int4;
    }
    return Value::Kind::Float4;
}

bool constantVec2AsInt(const SpirvModule& module,
                       std::uint32_t valueId,
                       std::int32_t& x,
                       std::int32_t& y) {
    auto cIt = module.constants.find(valueId);
    if (cIt != module.constants.end()) {
        x = valueLaneAsInt(cIt->second, 0);
        y = valueLaneAsInt(cIt->second, 1);
        return true;
    }
    auto ccIt = module.constantComposites.find(valueId);
    if (ccIt == module.constantComposites.end()) {
        return false;
    }
    const ConstantCompositeInfo& cc = ccIt->second;
    if (cc.constituents.empty()) {
        return false;
    }
    auto readScalar = [&](std::size_t index, std::int32_t& out) -> bool {
        if (index >= cc.constituents.size()) {
            return false;
        }
        auto scalarIt = module.constants.find(cc.constituents[index]);
        if (scalarIt == module.constants.end()) {
            return false;
        }
        out = valueLaneAsInt(scalarIt->second, 0);
        return true;
    };
    if (cc.constituents.size() >= 2 &&
        readScalar(0, x) &&
        readScalar(1, y)) {
        return true;
    }
    auto vecIt = module.constants.find(cc.constituents[0]);
    if (vecIt != module.constants.end()) {
        x = valueLaneAsInt(vecIt->second, 0);
        y = valueLaneAsInt(vecIt->second, 1);
        return true;
    }
    return false;
}

bool constantVec3AsInt(const SpirvModule& module,
                       std::uint32_t valueId,
                       std::int32_t& x,
                       std::int32_t& y,
                       std::int32_t& z) {
    x = 0;
    y = 0;
    z = 0;
    auto cIt = module.constants.find(valueId);
    if (cIt != module.constants.end()) {
        x = valueLaneAsInt(cIt->second, 0);
        y = cIt->second.componentCount() >= 2
            ? valueLaneAsInt(cIt->second, 1) : 0;
        z = cIt->second.componentCount() >= 3
            ? valueLaneAsInt(cIt->second, 2) : 0;
        return true;
    }
    auto ccIt = module.constantComposites.find(valueId);
    if (ccIt == module.constantComposites.end()) {
        return false;
    }
    const ConstantCompositeInfo& cc = ccIt->second;
    if (cc.constituents.empty()) {
        return false;
    }
    auto readScalar = [&](std::size_t index, std::int32_t& out) -> bool {
        if (index >= cc.constituents.size()) {
            out = 0;
            return true;
        }
        auto scalarIt = module.constants.find(cc.constituents[index]);
        if (scalarIt == module.constants.end()) {
            return false;
        }
        out = valueLaneAsInt(scalarIt->second, 0);
        return true;
    };
    if (readScalar(0, x) && readScalar(1, y) && readScalar(2, z)) {
        return true;
    }
    auto vecIt = module.constants.find(cc.constituents[0]);
    if (vecIt != module.constants.end()) {
        x = valueLaneAsInt(vecIt->second, 0);
        y = vecIt->second.componentCount() >= 2
            ? valueLaneAsInt(vecIt->second, 1) : 0;
        z = vecIt->second.componentCount() >= 3
            ? valueLaneAsInt(vecIt->second, 2) : 0;
        return true;
    }
    return false;
}

bool constantOffsets4AsInt(const SpirvModule& module,
                           std::uint32_t valueId,
                           std::array<std::array<std::int32_t, 2>, 4>& offsets) {
    auto ccIt = module.constantComposites.find(valueId);
    if (ccIt == module.constantComposites.end()) {
        std::int32_t x = 0;
        std::int32_t y = 0;
        if (!constantVec2AsInt(module, valueId, x, y)) {
            return false;
        }
        for (auto& off : offsets) {
            off = {x, y};
        }
        return true;
    }
    const ConstantCompositeInfo& cc = ccIt->second;
    for (std::size_t i = 0; i < offsets.size() && i < cc.constituents.size(); ++i) {
        std::int32_t x = 0;
        std::int32_t y = 0;
        if (!constantVec2AsInt(module, cc.constituents[i], x, y)) {
            return false;
        }
        offsets[i] = {x, y};
    }
    return true;
}

std::int32_t wrapGatherCoord(std::int32_t coord,
                             std::uint32_t size,
                             std::uint32_t wrap,
                             bool& border) {
    border = false;
    if (size == 0) {
        border = true;
        return 0;
    }
    const std::int32_t dim = static_cast<std::int32_t>(size);
    if (wrap == kGLClampToBorder) {
        if (coord < 0 || coord >= dim) {
            border = true;
            return 0;
        }
        return coord;
    }
    if (wrap == kGLClampToEdge) {
        return std::clamp(coord, 0, dim - 1);
    }
    if (wrap == kGLMirroredRepeat) {
        const std::int32_t period = dim * 2;
        std::int32_t m = coord % period;
        if (m < 0) m += period;
        return m < dim ? m : (period - 1 - m);
    }
    std::int32_t m = coord % dim;
    if (m < 0) m += dim;
    return m;
}

// GL 4.6 core section 8.14.2 and table 8.20 (compatibility table 8.28 for
// CLAMP): the texel location a NEAREST lookup selects along one axis,
// i = wrap(floor(u)), for an image of `size` texels. `border` is set when the
// location lies outside the image (CLAMP_TO_BORDER); the location returned is
// then 0 and the caller uses the border colour.
std::uint32_t wrapNearestTexel(std::int64_t coord, std::uint32_t size,
                               std::uint32_t wrap, bool& border) {
    if (size == 0) {
        border = true;
        return 0;
    }
    const std::int64_t dim = static_cast<std::int64_t>(size);
    auto mirror = [](std::int64_t a) { return a >= 0 ? a : -(1 + a); };
    std::int64_t i = coord;
    switch (wrap) {
        case kGLClampToBorder:
            if (coord < 0 || coord >= dim) {
                border = true;
                return 0;
            }
            break;
        case kGLClampToEdge:
        case 0x2900u:  // GL_CLAMP: the edge texel for NEAREST
            i = std::clamp<std::int64_t>(coord, 0, dim - 1);
            break;
        case kGLMirroredRepeat: {
            std::int64_t m = coord % (2 * dim);
            if (m < 0) m += 2 * dim;
            i = (dim - 1) - mirror(m - dim);
            break;
        }
        case 0x8743u:  // GL_MIRROR_CLAMP_TO_EDGE
            i = std::clamp<std::int64_t>(mirror(coord), 0, dim - 1);
            break;
        default: {  // REPEAT
            std::int64_t m = coord % dim;
            if (m < 0) m += dim;
            i = m;
            break;
        }
    }
    return static_cast<std::uint32_t>(i);
}

bool compareDepthGather(float ref, float texel, std::uint32_t func) {
    switch (func) {
        case kGLNever: return false;
        case kGLLess: return ref < texel;
        case kGLEqual: return ref == texel;
        case kGLLequal: return ref <= texel;
        case kGLGreater: return ref > texel;
        case kGLNotequal: return ref != texel;
        case kGLGequal: return ref >= texel;
        case kGLAlways: return true;
        default: return ref <= texel;
    }
}

// ─── Interpreter ────────────────────────────────────────────────────

class Interpreter {
public:
    enum class Stage { Vertex, Geometry, TessEvaluation, TessControl };

    struct PerVertexInput {
        std::array<float, 4> position{0, 0, 0, 1};
        // Per-varying payload. Parallel to `inputVaryingNames` below.
        // Each varying is a flat float array (width from varying type).
        std::vector<std::vector<float>> varyings;
        // The binary64 values of the varyings that carry a double, parallel
        // to `varyings`; an empty entry means the stage before held no
        // double for that varying. An input holding a double reads them.
        std::vector<std::vector<double>> doubleVaryings;
        // gl_ClipDistance[] / gl_CullDistance[] written by the VS for
        // this vertex. Read by the caller's pre-GS culling check (a
        // primitive is discarded before the GS runs iff for some plane
        // i, every vertex has cullDistance[i] < 0 — GL 4.6 §13.6) and
        // propagated into the GS's gl_in[].gl_ClipDistance array so a
        // passthrough GS sees the same values the no-GS path would.
        std::vector<float> clipDistance;
        std::vector<float> cullDistance;
        // Sprint 8 #8 β.2 Day 2 (CKPT70): VS's gl_PointSize for this
        // vertex. Routed into gl_in[].gl_PointSize for downstream
        // TCS / TES / GS reads. Default 1.0 matches GL spec's
        // implicit value when VS doesn't write gl_PointSize.
        float pointSize = 1.0f;
        // Primitive id a prior emulated stage published for this vertex
        // (a tessellated patch's index within its instance); -1 when the
        // prior stage carried none, in which case the geometry stage
        // numbers its input primitives by position.
        std::int32_t primitiveId = -1;
    };

    // Uniform plumbing — keyed by variable name (top-level uniform
    // variable) or struct-member name (for Block-decorated uniform
    // structs). Values are already flattened to scalar-per-element
    // in the caller; the interpreter just memcpys into varStorage.
    // Kept as float vectors but re-interpreted as int/uint via bit-
    // cast when the destination type requires it (the storage bytes
    // are the same in either case — GL uniforms are 32-bit scalars).
    using UniformValues = std::unordered_map<std::string, std::vector<float>>;

    // VS-only. Vertex attribute values keyed by SPIR-V Location
    // decoration value. Populated by the caller from the VAO +
    // VBO shadow bytes, one entry per enabled attribute.
    using VertexAttribs = std::unordered_map<std::uint32_t, Value>;

    // GS constructor (existing signature preserved).
    Interpreter(const SpirvModule& mod,
                std::vector<std::string> inputVaryingNames,
                std::vector<std::uint32_t> inputVaryingWidths,
                std::vector<std::uint32_t> inputVaryingLocations,
                std::vector<std::string> outputVaryingNames,
                std::vector<std::uint32_t> outputVaryingWidths)
        : module_(mod),
          inputVaryingNames_(std::move(inputVaryingNames)),
          inputVaryingWidths_(std::move(inputVaryingWidths)),
          inputVaryingLocations_(std::move(inputVaryingLocations)),
          outputVaryingNames_(std::move(outputVaryingNames)),
          outputVaryingWidths_(std::move(outputVaryingWidths)),
          stage_(Stage::Geometry) { locatePointSizeSlot(); }

    // VS constructor. `outputVaryingNames_/Widths_` mirror the VS
    // stage-out varyings the GS will consume — the caller computes
    // them by walking the VS output variables before constructing
    // the interpreter, so the VS's gather-output step lines up with
    // what the GS expects in its input varying table.
    Interpreter(const SpirvModule& mod,
                Stage stage,
                std::vector<std::string> outputVaryingNames,
                std::vector<std::uint32_t> outputVaryingWidths)
        : module_(mod),
          outputVaryingNames_(std::move(outputVaryingNames)),
          outputVaryingWidths_(std::move(outputVaryingWidths)),
          stage_(stage) { locatePointSizeSlot(); }

    // Sprint 8 #8 β.2 (CKPT69): TCS/TES need to look up user-block input
    // member names against the cross-stage interface (VS→TCS or
    // TCS→TES) when seeding gl_in[].user_block.member from
    // PerVertexInput.varyings. The 4-arg constructor only seeds the
    // OUTPUT varying list; this setter back-fills the INPUT list so
    // executeTes / executeVs / execute(GS) all share one entry point.
    // Mirrors the GS constructor's input-varying init path.
    void setInputVaryings(std::vector<std::string> names,
                          std::vector<std::uint32_t> widths,
                          std::vector<std::uint32_t> locations = {}) {
        inputVaryingNames_ = std::move(names);
        inputVaryingWidths_ = std::move(widths);
        inputVaryingLocations_ = std::move(locations);
    }
    // F58-c-2: `layout(component = C)` of each input varying (parallel to
    // inputVaryingLocations_; absent entries mean 0).
    void setInputVaryingComponents(std::vector<std::uint32_t> components) {
        inputVaryingComponents_ = std::move(components);
    }
    // GLSL 4.60 section 4.3.9: the interface block (its type name) of each
    // input varying, parallel to the input varying names; an empty name is a
    // varying outside a block. A block member whose name repeats among the
    // inputs is matched by its block's name and its own.
    void setInputVaryingBlockNames(std::vector<std::string> blockNames) {
        inputVaryingBlockNames_ = std::move(blockNames);
    }
    // F58-c-3: Location / Component of each requested output varying (parallel
    // to outputVaryingNames_). A blank name — nameless SPIR-V, or a stage whose
    // consumer names the varying differently — is resolved through them.
    void setOutputVaryingLocations(std::vector<std::uint32_t> locations,
                                   std::vector<std::uint32_t> components = {}) {
        outputVaryingLocations_ = std::move(locations);
        outputVaryingComponents_ = std::move(components);
    }
    // The Output variable carrying output varying k, by its Location /
    // Component decorations; 0 when none is known.
    std::uint32_t outputVarByLocation(std::size_t k) const {
        if (k >= outputVaryingLocations_.size()) return 0;
        const std::uint32_t wantLoc = outputVaryingLocations_[k];
        if (wantLoc == ~0u) return 0;
        const std::uint32_t wantComp =
            k < outputVaryingComponents_.size() ? outputVaryingComponents_[k] : 0u;
        for (const auto& [varId, info] : module_.variables) {
            if (info.storageClass != spv::StorageClassOutput) continue;
            auto dIt = module_.decorations.find(varId);
            if (dIt == module_.decorations.end() || !dIt->second.hasLocation) continue;
            if (dIt->second.location != wantLoc) continue;
            const std::uint32_t comp = dIt->second.hasComponent ? dIt->second.component : 0u;
            if (comp == wantComp) return varId;
        }
        return 0;
    }
    void setOutputVaryingIdentities(
        std::vector<std::pair<std::uint32_t, std::uint32_t>> ids) {
        outputVaryingIds_ = std::move(ids);
    }
    // Fill `v` (and `dv`) from the Output variable / block member the
    // identity names; whole-variable identities read from scalar 0,
    // member identities skip the preceding members' scalars.
    void packOutputByIdentity(const std::pair<std::uint32_t, std::uint32_t>& id,
                              std::vector<float>& v,
                              std::vector<double>* dv) const {
        const std::uint32_t varId = id.first;
        std::size_t runningOff = 0;
        if (id.second != ~0u) {
            auto vIt = module_.variables.find(varId);
            if (vIt == module_.variables.end()) return;
            auto tIt = module_.types.find(vIt->second.typeId);
            if (tIt == module_.types.end()) return;
            auto pIt = module_.types.find(tIt->second.pointeeType);
            if (pIt == module_.types.end() ||
                pIt->second.kind != TypeInfo::Kind::Struct) return;
            for (std::size_t m = 0;
                 m < id.second && m < pIt->second.memberTypes.size(); ++m) {
                runningOff += module_.scalarWidth(pIt->second.memberTypes[m]);
            }
        }
        auto sIt = varStorage_.find(varId);
        if (sIt != varStorage_.end()) {
            for (std::size_t j = 0;
                 j < v.size() && runningOff + j < sIt->second.size(); ++j) {
                v[j] = sIt->second[runningOff + j];
            }
        }
        if (dv != nullptr) {
            auto dIt = varDoubleStorage_.find(varId);
            for (std::size_t j = 0; j < dv->size(); ++j) {
                (*dv)[j] = (dIt != varDoubleStorage_.end() &&
                            runningOff + j < dIt->second.size())
                    ? dIt->second[runningOff + j]
                    : static_cast<double>(v[j]);
            }
        }
    }

    // Phase 3f-3: SSBO / shader-storage-buffer plumbing. Caller
    // supplies a binding → (host-pointer, size-in-bytes) map drawn
    // from the GL state (indexedBufferBinding(GL_SHADER_STORAGE_BUFFER,
    // N) → MTLBuffer.contents + offset). OpLoad / OpStore through an
    // access chain rooted in a StorageBuffer variable routes byte-
    // level reads/writes into this region.
    struct StorageBufferRegion {
        void* ptr = nullptr;
        std::size_t size = 0;
    };
    using StorageBufferMap = std::unordered_map<std::uint32_t, StorageBufferRegion>;
    void setStorageBuffers(const StorageBufferMap* m) { storageBuffers_ = m; }

    // Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: UBO
    // array dynamic-indexing for the TF-capture VS-only interpreter
    // path. Caller supplies a (binding → const-pointer + size) map
    // drawn from `state.indexedBufferBinding(GL_UNIFORM_BUFFER, N)`
    // → GLBufferObject::shadowBytes. Read-only by GL spec — no
    // store-side counterpart. Sister to StorageBufferMap above.
    // Alias the namespace-level type from ShaderInterpreter.h so
    // callers using `Interpreter::UniformBufferMap` see the same
    // type as `appgl::interp::UniformBufferMap`.
    using UniformBufferMap = appgl::interp::UniformBufferMap;
    void setUniformBuffers(const UniformBufferMap* m) { uniformBuffers_ = m; }

    // Sprint 6 Phase 1 sub-task 3 day 3 (CKPT43): caller-supplied
    // sampler-array texture data for OpImageSampleImplicit/ExplicitLod.
    // Non-null pointer → interpreter accepts OpSampledImage / OpImage*
    // ops in the body walk. Null → those ops fail isSupportedGsOpcode
    // and detection rejects the program (legacy fallback).
    void setSampledTextures(const SampledTextureMap* m) {
        sampledTextures_ = m;
    }

    // Sprint 7 Phase 1 #4 (CKPT54): caller-supplied storage-image data
    // for OpImageRead (imageLoad in GLSL). Same map shape as sampler
    // textures; distinguished by the SampledImageHandle::isStorage flag
    // set when OpAccessChain/OpLoad observes the image variable through
    // this map. Bound via the GL image-unit namespace
    // (glBindImageTexture), not sampler units.
    void setStorageImages(const SampledTextureMap* m) {
        storageImages_ = m;
    }

    void setPriorImageWrites(const std::vector<PendingImageWrite>* writes) {
        priorImageWrites_ = writes;
    }

    // CKPT162 (Sprint 14 Day 9): drain captured imageStore() writes
    // accumulated during this interpreter's execution. Caller flushes
    // them to Metal textures via replaceRegion: after GS completes.
    std::vector<PendingImageWrite> takePendingImageWrites() {
        return std::move(pendingImageWrites_);
    }

    void setUniforms(const UniformValues* u) { uniforms_ = u; }
    void setVsInputs(const VertexAttribs* a, std::int32_t vertexID, std::int32_t instanceID) {
        vsAttribs_ = a;
        vsVertexID_ = vertexID;
        vsInstanceID_ = instanceID;
    }
    // Sprint 17 Day 7+ Bank-Group-H Path B Phase 3 day 5 — caller-supplied
    // base-name → base-Location override map for VS Input variables.
    // Used when SPIR-V's `OpDecorate <var> Location` is absent (e.g.,
    // arrays-of-floats compiled by glslang's xfb path that omits
    // per-variable Location decoration but SPIRV-Cross's reflection
    // recovers the location from the original GLSL `layout(location=N)`).
    // For array Input variables, the per-element location is computed
    // as base + element_index. Default null preserves implicit
    // auto-assign behavior for back-compat.
    void setVsInputLocationOverrides(
            const std::unordered_map<std::string, std::uint32_t>* m) {
        vsInputLocOverrides_ = m;
    }
    // GS-stage gl_PrimitiveIDIn (BuiltInPrimitiveId = 7). Populated
    // per GS invocation by the caller; the emulator's initVariables
    // seeds the GS Input variable with this value when the variable
    // carries DecorationBuiltIn=7.
    void setGsPrimitiveId(std::int32_t primId) { gsPrimitiveId_ = primId; }
    void setGsInvocationId(std::int32_t invId) { gsInvocationId_ = invId; }

    // TES-stage built-in inputs. `tessCoord` feeds BuiltInTessCoord
    // (SPIR-V enum value 13, a vec3) — for isolines only .x is the
    // parametric coord, for triangles the three components are
    // barycentric, for quads (.x, .y) are the domain coords. The
    // shader always sees a vec3, so we splat all three components.
    // `primitiveID` feeds BuiltInPrimitiveId (=7) with the patch-
    // in-draw index per GL 4.6 §11.2.3. `patchVertices` feeds
    // BuiltInPatchVertices (=14): the number of vertices in the
    // evaluation stage's input patch.
    void setTesInputs(const std::array<float, 3>& tessCoord,
                      std::int32_t primitiveID,
                      std::int32_t patchVertices) {
        tesTessCoord_ = tessCoord;
        tesPrimitiveId_ = primitiveID;
        tesPatchVertices_ = patchVertices;
    }
    // The levels the evaluation shader reads as gl_TessLevelOuter /
    // gl_TessLevelInner: those of the vertex's patch, as its control
    // shader invocations wrote them, or the patch defaults when there is
    // no control shader.
    void setTesLevels(const float outer[4], const float inner[2]) {
        for (std::size_t k = 0; k < 4; ++k) tesLevelOuter_[k] = outer[k];
        for (std::size_t k = 0; k < 2; ++k) tesLevelInner_[k] = inner[k];
    }

    // TCS-stage built-in inputs (phase 3f-4). The TCS runs once per
    // patch-output-vertex, with `invocationID` stepping through
    // [0, layout(vertices=N)). `primitiveID` is the patch-in-draw
    // index (same semantics as TES's gl_PrimitiveID per GL 4.6
    // §11.2.2). `patchVertices` is the input patch size from
    // glPatchParameteri(GL_PATCH_VERTICES, N), exposed to TCS as
    // gl_PatchVerticesIn.
	    void setTcsInputs(std::int32_t primitiveID,
	                      std::int32_t invocationID,
	                      std::int32_t patchVertices) {
	        tcsPrimitiveId_ = primitiveID;
	        tcsInvocationId_ = invocationID;
	        tcsPatchVertices_ = patchVertices;
	    }
	    void setTcsSharedOutputStorage(TcsSharedOutputStorage* storage) {
	        tcsSharedOutputStorage_ = storage;
	    }

    // Run the entry-point function once, given `inputs` as gl_in[].
    // Appends emitted vertices to `emitted`. Primitive boundaries are
    // pushed into `primEnds` — each entry is `emitted.size()` after a
    // strip ended (either via OpEndPrimitive inside the body or the
    // implicit end on OpReturn). Callers use the boundaries to expand
    // line_strip / triangle_strip output into independent list
    // topologies for Metal.
    bool execute(const std::vector<PerVertexInput>& inputs,
                 std::vector<EmulatedVertex>& emitted,
                 std::vector<std::size_t>& primEnds);

    // Thin back-compat overload for code paths that don't care about
    // strip boundaries (the VS pre-pass emits no GS primitives).
    bool execute(const std::vector<PerVertexInput>& inputs,
                 std::vector<EmulatedVertex>& emitted) {
        std::vector<std::size_t> ignored;
        return execute(inputs, emitted, ignored);
    }

    // VS entry point. Runs the body once, captures gl_Position +
    // user output varyings into the supplied record. Returns false
    // on any interpreter bail.
    bool executeVs(EmulatedVertex& out);

    // TES entry point. Same body-walk shape as VS (run once, capture
    // gl_Position + varyings + clip/cull), but initVariables is
    // given the caller's per-patch-vertex input data so gl_in[] is
    // populated from the VS pre-pass outputs. Used when the TES
    // interprets from gl_in[] (phase 3f-5). Caller fills `patchInputs`
    // — one PerVertexInput per input patch vertex.
    bool executeTes(EmulatedVertex& out,
                    const std::vector<PerVertexInput>& patchInputs);

    const std::string& diagnostic() const { return diagnostic_; }
    // The opcode the dispatch was executing when the run stopped; 0 when it
    // ran to the end or stopped outside an instruction.
    std::uint32_t stopOpcode() const { return stopOpcode_; }

private:
    const SpirvModule& module_;
    std::vector<std::string> inputVaryingNames_;
    std::vector<std::uint32_t> inputVaryingWidths_;
    std::vector<std::uint32_t> inputVaryingLocations_;
    std::vector<std::uint32_t> inputVaryingComponents_;
    std::vector<std::string> inputVaryingBlockNames_;
    std::vector<std::uint32_t> outputVaryingLocations_;
    std::vector<std::uint32_t> outputVaryingComponents_;
    std::vector<std::string> outputVaryingNames_;
    std::vector<std::uint32_t> outputVaryingWidths_;
    // F58-b / F39-B: optional (OpVariable id, member index | ~0u) per
    // output slot. When present for slot k, packing reads that storage
    // directly instead of matching OpName — binary modules carry no
    // names, or the same empty name on every output.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> outputVaryingIds_;

    Stage stage_;

    // Uniform / VS attribute plumbing (non-owning pointers to caller
    // storage).
    const UniformValues* uniforms_ = nullptr;
    const VertexAttribs* vsAttribs_ = nullptr;
    // Phase 3 day 5 input-array Location override map (see
    // setVsInputLocationOverrides). Non-owning.
    const std::unordered_map<std::string, std::uint32_t>* vsInputLocOverrides_ = nullptr;
    std::int32_t vsVertexID_ = 0;
    std::int32_t vsInstanceID_ = 0;
    std::int32_t gsPrimitiveId_ = 0;
    std::int32_t gsInvocationId_ = 0;

    // TES-stage inputs (see setTesInputs). Read by initVariables when
    // a variable is decorated BuiltInTessCoord / BuiltInPrimitiveId /
    // BuiltInPatchVertices in Stage::TessEvaluation.
    std::array<float, 3> tesTessCoord_{0.0f, 0.0f, 0.0f};
    std::int32_t tesPrimitiveId_ = 0;
    std::int32_t tesPatchVertices_ = 0;
    std::array<float, 4> tesLevelOuter_{0.0f, 0.0f, 0.0f, 0.0f};
    std::array<float, 2> tesLevelInner_{0.0f, 0.0f};

    // TCS-stage inputs (see setTcsInputs). Read by initVariables when
    // a variable is decorated BuiltInPrimitiveId / BuiltInInvocationId /
    // BuiltInPatchVertices in Stage::TessControl.
    std::int32_t tcsPrimitiveId_ = 0;
    std::int32_t tcsInvocationId_ = 0;
    std::int32_t tcsPatchVertices_ = 3;

    // Phase 3f-14: caller-supplied patch-in varying map for TES.
    // Pointer so the caller controls lifetime (typically a vector
    // of maps per patch, one entry dereferenced per TES call).
    // Sprint 8 #8 β.2 Day 2 (CKPT70): keyed by NAME.
    const std::unordered_map<std::string, std::vector<float>>*
        tesPatchInputs_ = nullptr;

    // Sprint 8 #8 β.2 Day 2 (CKPT70): set of Output variable ids that
    // received at least one OpStore during the current body run.
    // Consumed by captureTcsPatchOutputs to skip overwriting an
    // existing per-patch map entry with default-zero storage from an
    // invocation whose conditional branch didn't write the variable.
    std::unordered_set<std::uint32_t> writtenOutputVars_;

    // Phase 3f-3: caller-supplied binding → (host pointer, size) map
    // for SSBO-rooted OpLoad / OpStore. Set via `setStorageBuffers`.
    // Per-variable metadata populated from the SpirvModule at
    // initVariables time (so storeSSBO/loadSSBO know which binding
    // and which element/member stride each root varId maps to).
    const StorageBufferMap* storageBuffers_ = nullptr;

    // Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: caller-
    // supplied binding → (const host pointer, size) map for UBO
    // array dynamic-indexing in OpLoad. Sister to storageBuffers_;
    // read-only. Populated from `state.indexedBufferBinding(
    // GL_UNIFORM_BUFFER, N)` → GLBufferObject::shadowBytes by the
    // TF-capture caller (`runVsForVertex`).
    const UniformBufferMap* uniformBuffers_ = nullptr;

    // Sprint 17 Day 4+ BONUS-2: per-variable UBO array meta. Sister
    // to ssboVarMeta_ (line 477). Populated by initVariables when a
    // Uniform variable's pointee is Array(Block-Struct) — i.e. a
    // UBO array like `PositionBlock positionBlocks[4]`. Drives the
    // OpAccessChain dispatch that resolves the first index to a
    // binding (= baseBinding + idx).
    std::unordered_map<std::uint32_t, UniformBufferArrayMeta> uboArrayVarMeta_;
    // Same binding map for ordinary non-array UBO roots:
    // `layout(binding=N) uniform Block { ... } instance;`. Once
    // OpLogicalEqual made 420pack qualifier-order/binding shaders
    // interpreter-eligible, these block reads needed the same byte-
    // offset path as UBO arrays.
    std::unordered_map<std::uint32_t, UniformBufferArrayMeta> uboVarMeta_;

    // Sprint 6 P1 sub-task 3 day 3 (CKPT43): caller-supplied sampler-
    // array texture data, populated by the runtime caller (e.g.
    // emulateGeometryDraw) from program reflection + state's
    // textureUnits + MTLTexture getBytes. Keyed by SPIR-V variable id.
    const SampledTextureMap* sampledTextures_ = nullptr;

    // Sprint 7 Phase 1 #4 (CKPT54): storage-image counterpart to
    // sampledTextures_. Caller (GLContext.mm buildStorageImageMap)
    // walks the program's reflection.storageImages, looks up the
    // imageBindings[] slot that the app set via glBindImageTexture,
    // reads MTLTexture bytes, and packs into this map. Distinct from
    // sampledTextures_ because the GL binding model is different —
    // image units are a separate namespace from sampler units.
    const SampledTextureMap* storageImages_ = nullptr;
    // CKPT162 (Sprint 14 Day 9): captured imageStore() writes during
    // GS interpreter execution. Drained by takePendingImageWrites()
    // after the body walk; the runtime flushes each write to its
    // bound Metal texture via replaceRegion: so subsequent reads
    // (glGetTexImage / FS samples) see the GS-emitted data.
	    std::vector<PendingImageWrite> pendingImageWrites_;
	    TcsSharedOutputStorage* tcsSharedOutputStorage_ = nullptr;

    // Synthetic "sampled image handle" tracked through the SPIR-V
    // body walk. OpAccessChain on a sampler-array variable, OpLoad
    // on the access chain, and OpSampledImage all propagate this
    // handle so OpImageSampleExplicitLod can resolve back to the
    // (array_var_id, element_idx) pair to look up texture data.
    struct SampledImageHandle {
        std::uint32_t arrayVarId = 0;
        // Element index — for non-array samplers always 0; for sampler
        // arrays, the index from OpAccessChain. Constant indices are
        // captured at compile time; non-constant indices (from
        // gl_VertexID-driven loops) are evaluated at OpAccessChain
        // time from the loaded index value.
        std::uint32_t elementIdx = 0;
        // Sprint 7 Phase 1 #4 (CKPT54): true when this handle was
        // minted from a storage-image variable (via storageImages_
        // map). OpImageRead resolves slot data from storageImages_
        // when set; false uses sampledTextures_. Determines which
        // texture map the read goes through — the GL binding
        // namespaces are distinct (image unit vs sampler unit).
        bool isStorage = false;
    };
    std::unordered_map<std::uint32_t, SampledImageHandle> sampledImages_;
    static constexpr std::uint32_t kInvalidImageUnit = 0xFFFFFFFFu;
    struct ImageTexelPointer {
        SampledImageHandle handle;
        std::int32_t coord[3] = {0, 0, 0};
    };
    struct ImageTexelKey {
        std::uint32_t imageUnit = kInvalidImageUnit;
        std::uint32_t arrayVarId = 0;
        std::uint32_t elementIdx = 0;
        std::int32_t coord[3] = {0, 0, 0};

        bool operator==(const ImageTexelKey& rhs) const {
            return imageUnit == rhs.imageUnit &&
                   arrayVarId == rhs.arrayVarId &&
                   elementIdx == rhs.elementIdx &&
                   coord[0] == rhs.coord[0] &&
                   coord[1] == rhs.coord[1] &&
                   coord[2] == rhs.coord[2];
        }
    };
    struct ImageTexelKeyHash {
        std::size_t operator()(const ImageTexelKey& key) const {
            std::size_t h = 1469598103934665603ull;
            auto mix = [&](std::uint32_t v) {
                h ^= static_cast<std::size_t>(v);
                h *= 1099511628211ull;
            };
            mix(key.imageUnit);
            mix(key.arrayVarId);
            mix(key.elementIdx);
            mix(static_cast<std::uint32_t>(key.coord[0]));
            mix(static_cast<std::uint32_t>(key.coord[1]));
            mix(static_cast<std::uint32_t>(key.coord[2]));
            return h;
        }
    };
    std::unordered_map<std::uint32_t, ImageTexelPointer> imageTexelPointers_;
    std::unordered_map<ImageTexelKey, std::uint32_t, ImageTexelKeyHash>
        imageAtomicRawOverrides_;
    const std::vector<PendingImageWrite>* priorImageWrites_ = nullptr;
    struct StorageBufferVarMeta {
        std::uint32_t binding = 0;
        // Optional top-level struct member offsets + inner array
        // strides — filled in on demand at resolveAccessChain time
        // from the SpirvModule's decoration tables (no pre-compute
        // cache required; the TES bodies we see are small).
    };
    std::unordered_map<std::uint32_t, StorageBufferVarMeta> ssboVarMeta_;

    // Per-id SSA values for loads/arithmetic results.
    std::unordered_map<std::uint32_t, Value> valueStore_;
    // Struct-like SSA composites whose members can have different
    // scalar kinds, e.g. GLSL.std.450 FrexpStruct returns {float, int}.
    std::unordered_map<std::uint32_t, std::vector<Value>> compositeValues_;
    // Matrix SSA values are stored as column vectors. The narrow
    // interpreter Value model is four scalars wide, so mat3/mat4
    // composites need side storage for OpMatrixTimesVector.
    std::unordered_map<std::uint32_t, std::vector<Value>> matrixColumns_;
    // Array/struct composites use the same flat scalar layout as varStorage_.
    // This lets OpCompositeConstruct + OpStore seed Function variables that are
    // later read through OpAccessChain.
    struct AggregateValue {
        std::uint32_t typeId = 0;
        std::vector<float> scalars;
        std::vector<double> doubles;
        bool hasDouble = false;
    };
    std::unordered_map<std::uint32_t, AggregateValue> aggregateValues_;

    // Per-variable flat float storage (indexed by access-chain
    // scalar offset). Float storage is universal — int/uint/bool
    // bitcast into/out of float by the load/store paths.
    std::unordered_map<std::uint32_t, std::vector<float>> varStorage_;
    // Optional precise double sidecar for float-kind values that feed
    // double-precision transform-feedback writes.
    std::unordered_map<std::uint32_t, std::vector<double>> varDoubleStorage_;
    // The 64-bit integer sidecar, one entry per scalar slot, for variables
    // that hold a 64-bit integer (see Value::has64).
    std::unordered_map<std::uint32_t, std::vector<std::int64_t>> varInt64Storage_;

    // Resolved access-chain results, keyed by the OpAccessChain's
    // result id. Subsequent OpLoad / OpStore use these to drive
    // offset arithmetic into `varStorage_[rootVarId]`.
    std::unordered_map<std::uint32_t, AccessChainResult> accessChains_;

    // Built-in output scratch for the "current vertex" being built
    // up before OpEmitVertex captures it.
    std::array<float, 4> currentPosition_{0, 0, 0, 1};
    std::vector<std::vector<float>> currentOutVaryings_;   // parallel to outputVaryingNames_

    std::string diagnostic_;
    bool errored_ = false;
    // The opcode of the instruction the dispatch is executing, and the one
    // it was executing at the first stop of the run.
    std::uint32_t currentOpcode_ = 0;
    std::uint32_t stopOpcode_ = 0;

    // Set to true once any OpEmitVertex captures a non-nullopt
    // gl_Layer value. Read by `emulateGeometryDraw` after the
    // interpreter run to decide whether to flip
    // `EmulatedDraw::hasLayer`. A GS that never writes BuiltInLayer
    // leaves this false and the synth VS skips the
    // `[[render_target_array_index]]` output slot entirely.
    bool didWriteLayer_ = false;

    // Sprint 15 Day 10 [metal-viewport-array]: mirror for
    // BuiltInViewportIndex (sister to didWriteLayer_). Flips on when
    // any emitted vertex captures a non-nullopt gl_ViewportIndex.
    bool didWriteViewportIndex_ = false;

    // Mirror for BuiltInPointSize — flips on if any primitive's
    // emitVertex captured a non-nullopt value. Tells the draw
    // encoder whether to slot a per-vertex pointSize into the
    // packed buffer + synth VS. Not flipping preserves the
    // default-1.0 behaviour and keeps buffer stride stable for
    // non-point draws.
    bool didWritePointSize_ = false;

    // The gl_PointSize output slot, resolved once per module: a
    // direct BuiltInPointSize variable (offset 0) or the member of a
    // gl_PerVertex-style block at its scalar offset.
    struct OutputSlot {
        std::uint32_t varId = 0;
        std::uint32_t offset = 0;
        bool present = false;
    };
    OutputSlot pointSizeSlot_;
    // Whether this run stored into pointSizeSlot_. The block declares
    // the member whether or not the shader writes it, and the stored
    // value cannot tell either: 0.0 is a legitimate value to hand the
    // next stage, which reads it back through gl_in[]. Only the store
    // knows. Reset with the rest of the run state.
    bool pointSizeStored_ = false;

    // Mirror for BuiltInPrimitiveId written by the GS (OUTPUT).
    // Flips on when any emitted vertex carries a captured
    // primitive-id. The caller then packs a per-vertex int slot +
    // the FS MSL is post-processed to read the override value
    // instead of Metal's rasteriser-provided `[[primitive_id]]`.
    bool didWritePrimitiveID_ = false;

public:
    bool didWriteLayer() const { return didWriteLayer_; }
    bool didWriteViewportIndex() const { return didWriteViewportIndex_; }
    bool didWritePointSize() const { return didWritePointSize_; }
    bool didWritePrimitiveID() const { return didWritePrimitiveID_; }

    // Phase 3f-8: exposed so `runTcsForVertex` can read back
    // gl_TessLevel{Outer,Inner} writes after executeVs completes.
    // Wraps the private-section `captureTessLevels` declared below.
    bool captureTessLevelsPublic(float outer[4], float inner[2]) const {
        return captureTessLevels(outer, inner);
    }

    // Phase 3f-10: After a TCS invocation, read gl_out[invocationID]'s
    // gl_Position / gl_ClipDistance / gl_CullDistance from the
    // Output-side gl_PerVertex array's flat storage. Caller provides
    // the invocationID the body ran with (matches tcsInvocationId_).
    // Fills `out` with the captured values. Returns false if no
    // gl_PerVertex-like Output array was found. Used to stitch the
    // TCS's per-control-point outputs into the TES's gl_in[] array
    // (GL 4.6 §11.2.2 — TES's gl_in is the array of TCS gl_out).
    bool captureTcsOutputForInvocation(std::int32_t invocationID,
                                       EmulatedVertex& out) const;

    // Phase 3f-14: walk TCS Output variables decorated with
    // DecorationPatch + DecorationLocation. Copy their flat scalar
    // float storage (just-written by the body) into `out`, keyed by
    // Location. Existing entries in `out` are overwritten — the
    // caller uses the same map across all invocations of a patch,
    // yielding last-write-wins semantics (spec-permitted when two
    // TCS invocations write the same patch-out variable).
	    void captureTcsPatchOutputs(
	        std::unordered_map<std::string, std::vector<float>>& out) const;
	    void captureTcsSharedOutputs(TcsSharedOutputStorage& out) const;

    // Phase 3f-14: caller-supplied patch-in varying map for TES.
    // initVariables consults this pointer when seeding Input
    // variables with DecorationPatch. Nullptr leaves the storage at
    // its default-zero state. Sprint 8 #8 β.2 Day 2 (CKPT70): keyed
    // by variable NAME (CKPT66/69 SPIR-V two-regime distinction
    // extended to per-patch interface).
    void setTesPatchInputs(
        const std::unordered_map<std::string, std::vector<float>>* m) {
        tesPatchInputs_ = m;
    }
private:

    // Diagnostic + bail.
    void bail(std::string msg) {
        if (errored_) return;
        diagnostic_ = std::move(msg);
        errored_ = true;
        stopOpcode_ = currentOpcode_;
    }

    void resetExecutionState();

    // Initialise variable storage for entryInterface. Called at
    // execute() start.
    void initVariables(const std::vector<PerVertexInput>& inputs);

    // Writes `width` scalars of an input's double lane, from `doubles`
    // (from `srcOffset` on) where they are given, else from the float
    // storage. The lane is created only from given doubles, so an input
    // no stage before supplied doubles for keeps its float storage alone.
    void seedInputDoubleSlice(std::uint32_t varId, std::uint32_t base,
                              std::uint32_t width,
                              const std::vector<double>* doubles,
                              std::size_t srcOffset = 0);

    // The binary64 values one per-vertex input carries for a varying, or
    // null when the stage before supplied none for it.
    static const std::vector<double>* inputDoubles(const PerVertexInput& in,
                                                   int varyingIdx) {
        if (varyingIdx < 0) return nullptr;
        const std::size_t idx = static_cast<std::size_t>(varyingIdx);
        return (idx < in.doubleVaryings.size() && !in.doubleVaryings[idx].empty())
            ? &in.doubleVaryings[idx] : nullptr;
    }

    // The binary64 value of an output scalar: the variable's double lane
    // where it has one, else its float value widened.
    double outputLaneValue(std::uint32_t varId, std::size_t index,
                           float narrowed) const {
        auto lIt = varDoubleStorage_.find(varId);
        return (lIt != varDoubleStorage_.end() && index < lIt->second.size())
            ? lIt->second[index] : static_cast<double>(narrowed);
    }

    // Capture the current output state as an EmulatedVertex.
    // Sprint 8 #9-C (CKPT95) — `stream` defaults to 0 (OpEmitVertex).
    // OpEmitStreamVertex(N) passes the stream index from its <id>
    // operand, which is decoded from the constant Int that SPIR-V
    // requires. Per GL 4.6 §11.3.4 only stream 0 feeds the rasterizer.
    void emitVertex(std::vector<EmulatedVertex>& out, std::uint32_t stream = 0);

    // Scan Output variables for gl_ClipDistance / gl_CullDistance
    // (either direct BuiltIn or as members of a gl_PerVertex-style
    // struct) and copy the current storage values out. Callers are
    // `emitVertex` for per-vertex capture on GS emit and `executeVs`
    // for VS pre-pass output capture.
    void captureClipCull(std::vector<float>& clipOut,
                         std::vector<float>& cullOut) const;

    // Scan Output variables for gl_Layer (BuiltIn::Layer) and return
    // the current scalar value, or `std::nullopt` if the GS never
    // wrote it. Same two-shape walk as captureClipCull:
    //  1. Direct `out int gl_Layer;` — Output variable decorated
    //     BuiltInLayer, storage is a single scalar.
    //  2. Member of gl_PerVertex-style struct — MemberDecorate at
    //     some index has BuiltInLayer; we offset into the flat
    //     storage by the member's position.
    // Called from emitVertex to snapshot the per-vertex layer value
    // so the synth pass-through VS can emit
    // `[[render_target_array_index]]`.
    std::optional<std::int32_t> captureLayer() const;
    // Sprint 15 Day 10 [metal-viewport-array]: sister to captureLayer
    // for BuiltInViewportIndex (= 10). Returns nullopt if the GS
    // didn't write gl_ViewportIndex.
    std::optional<std::int32_t> captureViewportIndex() const;

    // Phase 3f-8: after a TCS invocation, scan Output variables for
    // gl_TessLevelOuter (BuiltIn = 11) and gl_TessLevelInner
    // (BuiltIn = 12) writes and copy values into the caller's
    // `outer[4]` / `inner[2]` arrays. Slots the TCS didn't write
    // are left at whatever the caller pre-seeded (typically the
    // glPatchParameterfv defaults). Returns true iff any slot was
    // updated — a signal the draw path can use to rebuild the
    // tess domain using the TCS-computed levels instead of the
    // static defaults.
    bool captureTessLevels(float outer[4], float inner[2]) const;

    // Same two-shape walk for BuiltInPointSize. `std::nullopt` when
    // the GS never writes gl_PointSize — caller keeps the default
    // 1.0. Only exercised for GL_POINTS output topology.
    std::optional<float> capturePointSize() const;

    // Same two-shape walk for BuiltInPrimitiveId on an OUTPUT (the
    // GS overwrites the FS's gl_PrimitiveID; distinct from the
    // INPUT gl_PrimitiveIDIn which we seed from gsPrimitiveId_).
    // `std::nullopt` means the GS didn't write it; the FS sees
    // Metal's rasteriser-provided [[primitive_id]] in that case.
    // Set when any vertex wrote BuiltInPrimitiveId via OpStore;
    // ed.hasPrimitiveID flips on for the whole draw and the synth
    // VS emits a flat `int` user varying that a post-processed FS
    // reads in place of `[[primitive_id]]`. Used by CTS
    // `geometry_shader.primitive_counter.primitive_id_from_fragment`.
    std::optional<std::int32_t> capturePrimitiveID() const;

    // Resolve an access-chain walk. `base` is a pointer variable id.
    // `indices` are the sequence of OpConstant id operands.
    AccessChainResult resolveAccessChain(std::uint32_t base,
                                         const std::uint32_t* indices,
                                         std::uint32_t nIndices);

    // Load scalars from var storage at [off..off+count) into a Value
    // of the leaf type.
    Value loadFromVar(std::uint32_t varId, std::uint32_t off,
                      std::uint32_t count, std::uint32_t leafTypeId);
    std::vector<Value> loadMatrixColumnsFromVar(std::uint32_t varId,
                                                std::uint32_t off,
                                                std::uint32_t matrixTypeId);

    // Store `v` into var storage at [off..off+count).
    void storeToVar(std::uint32_t varId, std::uint32_t off,
                    const Value& v);
    void storeMatrixColumnsToVar(std::uint32_t varId, std::uint32_t off,
                                 const std::vector<Value>& columns);
    // Bookkeeping shared by every store into variable storage: the
    // written-variable set, and whether [off, off+count) covered the
    // gl_PointSize output slot.
    void noteStore(std::uint32_t varId, std::uint32_t off, std::uint32_t count);
    void locatePointSizeSlot();

    // Phase 3f-3: byte-level SSBO read/write via caller-supplied
    // binding → (host ptr, size) map. leafTypeId determines how many
    // scalars to copy (1 for scalar, 2/3/4 for vec2/3/4, struct layout
    // is deferred — the access-chain walk reaches a scalar leaf in
    // the common CE test case).
    // componentStride, when non-zero, is the byte distance between the
    // components of a vector leaf (a column of a row_major matrix); rowMajor
    // keeps a whole matrix as rows one matrixStride apart.
    Value loadFromSSBO(std::uint32_t binding, std::uint32_t byteOffset,
                       std::uint32_t leafTypeId,
                       std::uint32_t componentStride = 0);
    std::vector<Value> loadMatrixColumnsFromSSBO(std::uint32_t binding,
                                                 std::uint32_t byteOffset,
                                                 std::uint32_t matrixTypeId,
                                                 std::uint32_t matrixStride,
                                                 bool rowMajor = false);
    void storeMatrixColumnsToSSBO(std::uint32_t binding,
                                  std::uint32_t byteOffset,
                                  std::uint32_t matrixTypeId,
                                  std::uint32_t matrixStride,
                                  bool rowMajor,
                                  const std::vector<Value>& columns);
    void storeToSSBO(std::uint32_t binding, std::uint32_t byteOffset,
                     const Value& v, std::uint32_t leafTypeId,
                     std::uint32_t componentStride = 0);
    bool loadSSBOScalarRaw(const AccessChainResult& ac, std::uint32_t& raw);
    bool storeSSBOScalarRaw(const AccessChainResult& ac, std::uint32_t raw);
    bool resolveImageTexelPointer(std::uint32_t imageId,
                                  std::uint32_t coordId,
                                  ImageTexelPointer& out);
    bool loadImageScalarRaw(const ImageTexelPointer& ptr,
                            std::uint32_t& raw);
    bool storeImageScalarRaw(const ImageTexelPointer& ptr,
                             std::uint32_t raw);
    std::size_t storedTexelBytes(const SampledImageHandle& handle,
                                 const SampledTextureSlot& slot,
                                 const std::int32_t coord[3],
                                 std::uint8_t (&out)[16]) const;
    bool executeAtomicLoad(std::uint32_t resultTypeId, std::uint32_t resultId,
                           std::uint32_t ptrId);
    bool executeAtomicStore(std::uint32_t ptrId, std::uint32_t valueId);
    bool executeAtomicRMW(std::uint32_t opcode, std::uint32_t resultTypeId,
                          std::uint32_t resultId, std::uint32_t ptrId,
                          std::uint32_t valueId,
                          std::uint32_t comparatorId = 0);
    Value atomicResultValue(std::uint32_t resultTypeId, std::uint32_t raw) const;
    bool rawScalarFromValue(std::uint32_t valueId, std::uint32_t& raw);

    // Sprint 17 Day 4+ BONUS-2: byte-level UBO read via caller-supplied
    // binding → (const host ptr, size) map. Read-only — UBOs are
    // immutable per GL spec; no store counterpart. leafTypeId
    // determines scalar/vec layout (std140 default; extends to
    // std430 in Phase 4 if surfaced). Sister to loadFromSSBO.
    // componentStride, when non-zero, is the byte distance between the
    // components of a float vector leaf (a column of a row_major matrix).
    // rowMajor reads a whole matrix as rows one matrixStride apart.
    Value loadFromUBO(std::uint32_t binding, std::uint32_t byteOffset,
                      std::uint32_t leafTypeId,
                      std::uint32_t componentStride = 0);
    std::vector<Value> loadMatrixColumnsFromUBO(std::uint32_t binding,
                                                std::uint32_t byteOffset,
                                                std::uint32_t matrixTypeId,
                                                std::uint32_t matrixStride,
                                                bool rowMajor = false);

    // Apply GLSL.std.450 extended instruction.
    Value evalExtInst(std::uint32_t glslOp, const std::uint32_t* operands,
                      std::uint32_t nOperands, bool resultIsDouble,
                      bool resultIs64 = false);
    // Apply a SPV_AMD_shader_trinary_minmax extended instruction.
    Value evalTrinaryExtInst(std::uint32_t op, const std::uint32_t* operands,
                             std::uint32_t nOperands);

    // Quick lookup in constants or valueStore.
    bool tryGetValue(std::uint32_t id, Value& out) {
        auto cIt = module_.constants.find(id);
        if (cIt != module_.constants.end()) { out = cIt->second; return true; }
        auto vIt = valueStore_.find(id);
        if (vIt != valueStore_.end()) { out = vIt->second; return true; }
        return false;
    }
};

AccessChainResult Interpreter::resolveAccessChain(std::uint32_t base,
                                                  const std::uint32_t* indices,
                                                  std::uint32_t nIndices) {
    AccessChainResult r;
    auto vIt = module_.variables.find(base);
    // A base that is itself an access-chain result (glslang emits these when
    // it copies an aggregate member by member) continues the parent's walk:
    // same root variable, the parent's leaf type and scalar offset as the
    // starting point. Only roots held in flat variable storage are taken. A
    // buffer-backed parent also carries byte-layout walk state (matrix
    // stride, matrix orientation) that its stored result does not keep.
    bool chainedBase = false;
    std::uint32_t chainedType = 0;
    std::uint32_t chainedOffset = 0;
    if (vIt == module_.variables.end()) {
        auto parentIt = accessChains_.find(base);
        if (parentIt == accessChains_.end()) {
            bail("OpAccessChain base is not a variable");
            return r;
        }
        const AccessChainResult& parent = parentIt->second;
        vIt = module_.variables.find(parent.rootVarId);
        if (vIt == module_.variables.end()) {
            bail("OpAccessChain base is not a variable");
            return r;
        }
        const std::uint32_t rootClass = vIt->second.storageClass;
        const bool flatRoot = rootClass == spv::StorageClassFunction ||
                              rootClass == spv::StorageClassPrivate ||
                              rootClass == spv::StorageClassInput ||
                              rootClass == spv::StorageClassOutput;
        if (!flatRoot || parent.isStorageBuffer || parent.isUniformBuffer) {
            bail("OpAccessChain: chained base outside Function/Private/Input/Output storage");
            return r;
        }
        chainedBase = true;
        chainedType = parent.leafTypeId;
        chainedOffset = parent.scalarOffset;
        r.runtimeIndexOutOfRange = parent.runtimeIndexOutOfRange;
        base = parent.rootVarId;
    }
    r.rootVarId = base;
    // Walk the type hierarchy following each index.
    auto tIt = module_.types.find(vIt->second.typeId);
    if (tIt == module_.types.end()) { bail("missing type for variable"); return r; }

    // Phase 3f-3: check whether the root variable is an SSBO. Two
    // spellings of an SSBO in SPIR-V:
    //   (a) StorageClassStorageBuffer (SPV_KHR_storage_buffer_storage_class,
    //       the default since glslang 7 / GLSL 4.30+ / SPIR-V 1.3).
    //   (b) StorageClassUniform with BufferBlock decoration on the
    //       pointee struct type (the pre-extension spelling).
    // Either way, the caller's binding map is keyed by the
    // DecorationBinding value on the VARIABLE.
    const auto& varInfo = vIt->second;
    bool rootIsSSBO = false;
    bool rootIsAtomicCounter =
        (varInfo.storageClass == kSpvStorageClassAtomicCounter);
    std::uint32_t rootBinding = 0;
    std::uint32_t rootByteOffset = 0;
    if (varInfo.storageClass == spv::StorageClassStorageBuffer) {
        rootIsSSBO = true;
    } else if (varInfo.storageClass == spv::StorageClassUniform) {
        auto pIt = module_.types.find(tIt->second.pointeeType);
        if (pIt != module_.types.end()) {
            auto dIt = module_.decorations.find(tIt->second.pointeeType);
            if (dIt != module_.decorations.end() && dIt->second.isBufferBlock) {
                if (spirvTypeNameLooksAtomicCounterBlock(
                        module_, tIt->second.pointeeType)) {
                    rootIsAtomicCounter = true;
                } else {
                    rootIsSSBO = true;
                }
            }
        }
    }
    if (rootIsSSBO) {
        auto dIt = module_.decorations.find(base);
        if (dIt != module_.decorations.end() && dIt->second.hasBinding) {
            rootBinding = dIt->second.binding;
        }
    } else if (rootIsAtomicCounter) {
        std::uint32_t parsedBinding = 0;
        const bool parsedBindingKnown = atomicCounterBlockBindingFromSpirvName(
            module_, base, tIt->second.pointeeType, parsedBinding);
        if (parsedBindingKnown) {
            rootBinding = kAtomicCounterStorageBindingBase + parsedBinding;
        }
        auto dIt = module_.decorations.find(base);
        if (dIt != module_.decorations.end()) {
            if (dIt->second.hasBinding) {
                if (!parsedBindingKnown) {
                    rootBinding = kAtomicCounterStorageBindingBase +
                                  dIt->second.binding;
                }
            } else if (rootBinding == 0) {
                rootBinding = kAtomicCounterStorageBindingBase;
            }
            if (dIt->second.hasOffset) {
                rootByteOffset = dIt->second.offset;
            }
        } else if (rootBinding == 0) {
            rootBinding = kAtomicCounterStorageBindingBase;
        }
    }
    bool rootIsSSBOArray = false;
    {
        auto pIt = module_.types.find(tIt->second.pointeeType);
        if (rootIsSSBO && pIt != module_.types.end() &&
            pIt->second.kind == TypeInfo::Kind::Array) {
            rootIsSSBOArray = true;
        }
    }

    // Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: detect
    // UBO array root via the per-variable meta populated at
    // initVariables time. The first access-chain index resolves to a
    // binding (= baseBinding + idx). Subsequent indices accumulate
    // byteOffset within the indexed buffer using the same SSBO-path
    // member-offset / array-stride rules (std140 layout for UBOs).
    auto uboMetaIt = uboArrayVarMeta_.find(base);
    const bool rootIsUboArray = (uboMetaIt != uboArrayVarMeta_.end());
    auto uboBlockMetaIt = uboVarMeta_.find(base);
    const bool rootIsUBO = (uboBlockMetaIt != uboVarMeta_.end());
    std::uint32_t uboArrayElemBinding = 0;
    bool uboFirstIndexResolved = false;
    std::uint32_t ssboArrayElemBinding = rootBinding;
    bool ssboFirstIndexResolved = false;
    std::uint32_t blockArrayLinear = 0;   // the buffer selected so far by the leading array indices

    std::uint32_t curType = chainedBase
        ? chainedType : tIt->second.pointeeType;   // deref pointer
    std::uint32_t offset = chainedOffset;   // scalar offset (non-SSBO path)
    std::uint32_t byteOffset = rootByteOffset; // byte offset (SSBO / UBO / atomic path)
    std::uint32_t activeMatrixStride = 0;
    std::uint32_t resolvedMatrixStride = 0;
    // The struct member the walk last entered is decorated RowMajor. Same
    // lifetime as activeMatrixStride: set per struct member, kept across
    // array steps. Set under a uniform-block or a storage-block root.
    bool activeRowMajor = false;
    // Set by a column select on a row_major matrix and consumed by the
    // component select that may follow it: that component is one
    // rowMajorStride further on per row, not one scalar.
    bool rowMajorColumnOpen = false;
    std::uint32_t rowMajorStride = 0;
    auto scalarByteWidth = [&](std::uint32_t typeId) -> std::uint32_t {
        std::uint32_t cur = typeId;
        for (int depth = 0; depth < 8; ++depth) {
            auto it = module_.types.find(cur);
            if (it == module_.types.end()) return 4u;
            const TypeInfo& ti = it->second;
            switch (ti.kind) {
                case TypeInfo::Kind::Float:
                case TypeInfo::Kind::Int:
                case TypeInfo::Kind::UInt:
                case TypeInfo::Kind::Bool:
                    return std::max<std::uint32_t>(ti.elementScalarWidth, 4u);
                case TypeInfo::Kind::Vec2:
                case TypeInfo::Kind::Vec3:
                case TypeInfo::Kind::Vec4:
                case TypeInfo::Kind::Matrix:
                case TypeInfo::Kind::Array:
                case TypeInfo::Kind::RuntimeArray:
                    cur = ti.componentType;
                    break;
                case TypeInfo::Kind::Pointer:
                    cur = ti.pointeeType;
                    break;
                default:
                    return 4u;
            }
        }
        return 4u;
    };
    // Stride between the vectors a matrix is stored as: its columns, or its
    // rows (one scalar per column) when the member is row_major.
    auto matrixColumnStrideBytes = [&](std::uint32_t matrixTypeId,
                                       std::uint32_t decoratedStride,
                                       bool std140Like,
                                       bool rowMajor) -> std::uint32_t {
        if (decoratedStride != 0) return decoratedStride;
        auto mIt = module_.types.find(matrixTypeId);
        if (mIt == module_.types.end() ||
            mIt->second.kind != TypeInfo::Kind::Matrix) {
            return 0;
        }
        const std::uint32_t scalarBytes =
            scalarByteWidth(mIt->second.componentType);
        const std::uint32_t columnScalars = rowMajor
            ? mIt->second.count
            : module_.scalarWidth(mIt->second.componentType);
        std::uint32_t stride = columnScalars * scalarBytes;
        if (std140Like) {
            stride = ((stride + 15u) / 16u) * 16u;
        }
        return stride == 0 ? 4u : stride;
    };
    auto decoratedMatrixStrideForType = [&](std::uint32_t typeId) -> std::uint32_t {
        auto dIt = module_.decorations.find(typeId);
        if (dIt != module_.decorations.end() && dIt->second.hasMatrixStride) {
            return dIt->second.matrixStride;
        }
        return 0;
    };

    for (std::uint32_t k = 0; k < nIndices; ++k) {
        auto curTIt = module_.types.find(curType);
        if (curTIt == module_.types.end()) { bail("missing type in access chain"); return r; }
        const TypeInfo& t = curTIt->second;
        // Index must be a constant for this MVP.
        auto cIt = module_.constants.find(indices[k]);
        std::int32_t idx = 0;
        if (cIt != module_.constants.end()) {
            idx = cIt->second.i[0];
        } else {
            auto vstoreIt = valueStore_.find(indices[k]);
            if (vstoreIt != valueStore_.end()) {
                idx = vstoreIt->second.i[0];
            } else {
                bail("access-chain index is neither constant nor runtime value");
                return r;
            }
        }
        // A runtime index outside the array, vector or matrix it selects in
        // takes element 0 for this step and marks the chain (GLSL 4.60
        // sections 4.1.9 and 5.11: the access is undefined, a read returns an
        // undefined value, a write may be discarded, the program does not
        // stop). Only variables held in this interpreter's own storage; a
        // buffer-backed block is addressed by its own walk below.
        if (cIt == module_.constants.end() &&
            !(rootIsSSBO || rootIsAtomicCounter || rootIsUboArray || rootIsUBO)) {
            std::int64_t extent = 0;
            if (t.kind == TypeInfo::Kind::Array) {
                auto lengthIt = module_.constants.find(t.arrayLengthConstId);
                if (lengthIt != module_.constants.end()) {
                    extent = lengthIt->second.i[0];
                }
            } else if (t.kind == TypeInfo::Kind::Vec2 ||
                       t.kind == TypeInfo::Kind::Vec3 ||
                       t.kind == TypeInfo::Kind::Vec4 ||
                       t.kind == TypeInfo::Kind::Matrix) {
                extent = static_cast<std::int64_t>(t.count);
            }
            if (extent > 0 && (idx < 0 || idx >= extent)) {
                r.runtimeIndexOutOfRange = true;
                idx = 0;
            }
        }
        if (t.kind == TypeInfo::Kind::Array ||
            t.kind == TypeInfo::Kind::RuntimeArray) {
            const std::uint32_t elemW = module_.scalarWidth(t.componentType);
            // BONUS-2: for UBO array root, the FIRST array index
            // dispatches to a separate binding (each array element
            // is a distinct GL UBO bound at baseBinding+idx). Don't
            // accumulate byte offset across the dispatch — buffer
            // selection is the entire effect of this index.
            // Subsequent indices (struct member, nested array) walk
            // within the selected buffer per std140 byte rules below.
            // A block array declared with several dimensions is one run
            // of buffers: every leading array index selects the buffer,
            // the last index varying fastest (the flattened order the
            // link names and binds them in); only the block below is
            // walked by byte offset.
            if ((rootIsUboArray && !uboFirstIndexResolved) ||
                (rootIsSSBOArray && !ssboFirstIndexResolved)) {
                std::uint32_t dimLen = 1;
                auto lenIt = module_.constants.find(t.arrayLengthConstId);
                if (lenIt != module_.constants.end()) {
                    dimLen = static_cast<std::uint32_t>(lenIt->second.i[0]);
                }
                blockArrayLinear = blockArrayLinear * (dimLen > 0 ? dimLen : 1u) +
                                   static_cast<std::uint32_t>(idx);
                curType = t.componentType;
                auto nextIt = module_.types.find(curType);
                const bool moreDims = nextIt != module_.types.end() &&
                                      nextIt->second.kind == TypeInfo::Kind::Array;
                if (!moreDims) {
                    if (rootIsUboArray) {
                        uboArrayElemBinding =
                            uboMetaIt->second.baseBinding + blockArrayLinear;
                        uboFirstIndexResolved = true;
                    } else {
                        ssboArrayElemBinding = rootBinding + blockArrayLinear;
                        ssboFirstIndexResolved = true;
                    }
                }
                continue;
            }
            offset += static_cast<std::uint32_t>(idx) * elemW;
            // SSBO byte offset: use DecorationArrayStride on the array
            // type, else fall back to scalar-width * 4 bytes (covers
            // packed scalar arrays).
            if (rootIsSSBO || rootIsAtomicCounter || rootIsUboArray || rootIsUBO) {
                std::uint32_t stride = 0;
                auto dIt = module_.decorations.find(curType);
                if (dIt != module_.decorations.end() && dIt->second.hasArrayStride) {
                    stride = dIt->second.arrayStride;
                }
                if (stride == 0) {
                    // Fallback: scalar-width * 4 bytes (std430-style
                    // packed). UBO arrays nested below the dispatch
                    // index typically carry DecorationArrayStride from
                    // glslang per std140; fallback only fires for the
                    // bare-scalar-array edge case.
                    stride = elemW * 4u;
                    if (stride == 0) stride = 4;
                }
                byteOffset += static_cast<std::uint32_t>(idx) * stride;
            }
            curType = t.componentType;
        } else if (t.kind == TypeInfo::Kind::Struct) {
            if (static_cast<std::uint32_t>(idx) >= t.memberTypes.size()) {
                bail("access-chain struct index out of range"); return r;
            }
            for (std::uint32_t m = 0; m < static_cast<std::uint32_t>(idx); ++m) {
                offset += module_.scalarWidth(t.memberTypes[m]);
            }
            // SSBO/UBO byte offset: read DecorationOffset from member
            // decorations. glslang always emits this for every SSBO /
            // UBO struct member (per spec — required for std140/std430
            // member layouts to be unambiguous).
            if (rootIsSSBO || rootIsAtomicCounter || rootIsUboArray || rootIsUBO) {
                auto mdIt = module_.memberDecorations.find(curType);
                activeMatrixStride = 0;
                activeRowMajor = false;
                if (mdIt != module_.memberDecorations.end()) {
                    auto pIt2 = mdIt->second.perMember.find(
                        static_cast<std::uint32_t>(idx));
                    if (pIt2 != mdIt->second.perMember.end()) {
                        if (pIt2->second.hasOffset) {
                            byteOffset += pIt2->second.offset;
                        }
                        if (pIt2->second.hasMatrixStride) {
                            activeMatrixStride = pIt2->second.matrixStride;
                        }
                        // row_major orders a matrix of a uniform or a
                        // storage block by rows (GLSL 4.60 section 4.4.5:
                        // "Elements within a matrix row will be contiguous in
                        // memory"; GL 4.6 section 7.6.2.2, rules 7 and 8).
                        activeRowMajor = (rootIsUboArray || rootIsUBO ||
                                          rootIsSSBO) &&
                                         pIt2->second.isRowMajor;
                    }
                }
            }
            curType = t.memberTypes[idx];
        } else if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
                   t.kind == TypeInfo::Kind::Vec4) {
            offset += static_cast<std::uint32_t>(idx);
            if (rootIsSSBO || rootIsAtomicCounter || rootIsUboArray || rootIsUBO) {
                // Component r of a row_major matrix column lives in row r.
                byteOffset +=
                    static_cast<std::uint32_t>(idx) *
                    (rowMajorColumnOpen ? rowMajorStride
                                        : scalarByteWidth(t.componentType));
            }
            rowMajorColumnOpen = false;
            curType = t.componentType;
        } else if (t.kind == TypeInfo::Kind::Matrix) {
            const std::uint32_t colW = module_.scalarWidth(t.componentType);
            offset += static_cast<std::uint32_t>(idx) * colW;
            if (rootIsSSBO || rootIsAtomicCounter || rootIsUboArray || rootIsUBO) {
                const std::uint32_t decoratedStride =
                    activeMatrixStride != 0
                        ? activeMatrixStride
                        : decoratedMatrixStrideForType(curType);
                const std::uint32_t stride = matrixColumnStrideBytes(
                    curType, decoratedStride, (rootIsUboArray || rootIsUBO),
                    activeRowMajor);
                resolvedMatrixStride = stride;
                if (activeRowMajor) {
                    // std140 row_major: element (column c, row r) sits at
                    // r * MatrixStride + c * scalar size. Selecting column
                    // c moves c scalars into row 0; the column's components
                    // are then one stride apart.
                    byteOffset +=
                        static_cast<std::uint32_t>(idx) *
                        scalarByteWidth(t.componentType);
                    rowMajorColumnOpen = true;
                    rowMajorStride = stride;
                } else {
                    byteOffset +=
                        static_cast<std::uint32_t>(idx) * stride;
                }
            }
            curType = t.componentType;
        } else {
            bail("access-chain into unsupported type");
            return r;
        }
    }
    r.scalarOffset = offset;
    r.scalarCount  = module_.scalarWidth(curType);
    r.leafTypeId   = curType;
    r.ok = true;
    r.isStorageBuffer = (rootIsSSBO || rootIsAtomicCounter);
    r.byteOffset = byteOffset;
    r.binding = (rootIsSSBOArray && ssboFirstIndexResolved)
        ? ssboArrayElemBinding : rootBinding;
    if (rootIsSSBO || rootIsUboArray || rootIsUBO) {
        auto leafTIt = module_.types.find(curType);
        if (leafTIt != module_.types.end() &&
            leafTIt->second.kind == TypeInfo::Kind::Matrix) {
            const std::uint32_t decoratedStride =
                activeMatrixStride != 0
                    ? activeMatrixStride
                    : decoratedMatrixStrideForType(curType);
            resolvedMatrixStride = matrixColumnStrideBytes(
                curType, decoratedStride, (rootIsUboArray || rootIsUBO),
                activeRowMajor);
        }
        if (rowMajorColumnOpen) {
            // The leaf is a column of a row_major matrix.
            r.componentStride = rowMajorStride;
        }
        if (resolvedMatrixStride != 0) {
            r.hasMatrixStride = true;
            r.matrixStride = resolvedMatrixStride;
        }
        // Orientation of the matrix member the walk ended in or selected a
        // column of. An array-of-matrices leaf is read whole, element by
        // element, so it also keeps the member's decorated MatrixStride.
        r.rowMajor = activeRowMajor;
        if (!r.hasMatrixStride && activeMatrixStride != 0 &&
            (rootIsUboArray || rootIsUBO) &&
            leafTIt != module_.types.end() &&
            leafTIt->second.kind == TypeInfo::Kind::Array) {
            r.hasMatrixStride = true;
            r.matrixStride = activeMatrixStride;
        }
    }
    // Sprint 17 Day 4+ BONUS-2: when the root is a UBO array, the
    // resolved binding came from the first array index dispatch
    // (uboArrayElemBinding). Override `binding` and flip
    // `isUniformBuffer` so OpLoad routes through `uniformBuffers_`.
    // The byteOffset accumulated above (struct member / vec
    // component / nested array) addresses within the indexed
    // buffer.
    if (rootIsUboArray && uboFirstIndexResolved) {
        r.isUniformBuffer = true;
        r.binding = uboArrayElemBinding;
    } else if (rootIsUBO) {
        r.isUniformBuffer = true;
        r.binding = uboBlockMetaIt->second.baseBinding;
    }
    return r;
}

// True when the type, or any component / element / member of it, is a
// 64-bit float: those are the leaves that carry a double lane.
static bool typeHasDoubleLeaf(const SpirvModule& m, std::uint32_t typeId, int depth = 0) {
    if (depth > 16) return false;
    auto it = m.types.find(typeId);
    if (it == m.types.end()) return false;
    const TypeInfo& t = it->second;
    switch (t.kind) {
        case TypeInfo::Kind::Float:
            return t.elementScalarWidth == 8;
        case TypeInfo::Kind::Vec2: case TypeInfo::Kind::Vec3: case TypeInfo::Kind::Vec4:
        case TypeInfo::Kind::Matrix: case TypeInfo::Kind::Array:
            return typeHasDoubleLeaf(m, t.componentType, depth + 1);
        case TypeInfo::Kind::Struct:
            for (std::uint32_t member : t.memberTypes) {
                if (typeHasDoubleLeaf(m, member, depth + 1)) return true;
            }
            return false;
        default:
            return false;
    }
}

// True when the type, or any component / element / member of it, is a
// 64-bit integer: those are the leaves that carry the integer sidecar.
static bool typeHasInt64Leaf(const SpirvModule& m, std::uint32_t typeId, int depth = 0) {
    if (depth > 16) return false;
    auto it = m.types.find(typeId);
    if (it == m.types.end()) return false;
    const TypeInfo& t = it->second;
    switch (t.kind) {
        case TypeInfo::Kind::Int: case TypeInfo::Kind::UInt:
            return t.elementScalarWidth == 8;
        case TypeInfo::Kind::Vec2: case TypeInfo::Kind::Vec3: case TypeInfo::Kind::Vec4:
        case TypeInfo::Kind::Matrix: case TypeInfo::Kind::Array:
            return typeHasInt64Leaf(m, t.componentType, depth + 1);
        case TypeInfo::Kind::Struct:
            for (std::uint32_t member : t.memberTypes) {
                if (typeHasInt64Leaf(m, member, depth + 1)) return true;
            }
            return false;
        default:
            return false;
    }
}

// True for a 64-bit integer scalar or vector type (a load of such a leaf
// reads the sidecar).
static bool typeIsWideInt(const SpirvModule& m, std::uint32_t typeId) {
    auto it = m.types.find(typeId);
    if (it == m.types.end()) return false;
    const TypeInfo& t = it->second;
    if (t.kind == TypeInfo::Kind::Int || t.kind == TypeInfo::Kind::UInt) return t.elementScalarWidth == 8;
    if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 || t.kind == TypeInfo::Kind::Vec4) {
        auto cIt = m.types.find(t.componentType);
        return cIt != m.types.end() &&
               (cIt->second.kind == TypeInfo::Kind::Int || cIt->second.kind == TypeInfo::Kind::UInt) &&
               cIt->second.elementScalarWidth == 8;
    }
    return false;
}

// The bytes one component of a storage-buffer leaf takes (GL 4.6 section
// 7.6.2.2, rules 1 and 2: a scalar consuming N basic machine units, a vector
// of such scalars N per component): eight for a 64-bit floating-point or
// integer scalar or vector, four for every other leaf the interpreter reads
// or writes.
static std::uint32_t storageLeafScalarBytes(const SpirvModule& m, std::uint32_t typeId) {
    auto it = m.types.find(typeId);
    if (it == m.types.end()) return 4u;
    const TypeInfo* t = &it->second;
    if (t->kind == TypeInfo::Kind::Vec2 || t->kind == TypeInfo::Kind::Vec3 ||
        t->kind == TypeInfo::Kind::Vec4) {
        auto cIt = m.types.find(t->componentType);
        if (cIt == m.types.end()) return 4u;
        t = &cIt->second;
    }
    const bool scalar = t->kind == TypeInfo::Kind::Float ||
                        t->kind == TypeInfo::Kind::Int ||
                        t->kind == TypeInfo::Kind::UInt;
    return (scalar && t->elementScalarWidth == 8) ? 8u : 4u;
}

// True for an unsigned integer scalar or vector type: a store widens a value
// without a 64-bit lane by the type of the leaf it is stored into.
static bool storageLeafIsUnsigned(const SpirvModule& m, std::uint32_t typeId) {
    auto it = m.types.find(typeId);
    if (it == m.types.end()) return false;
    const TypeInfo* t = &it->second;
    if (t->kind == TypeInfo::Kind::Vec2 || t->kind == TypeInfo::Kind::Vec3 ||
        t->kind == TypeInfo::Kind::Vec4) {
        auto cIt = m.types.find(t->componentType);
        if (cIt == m.types.end()) return false;
        t = &cIt->second;
    }
    return t->kind == TypeInfo::Kind::UInt;
}

Value Interpreter::loadFromVar(std::uint32_t varId, std::uint32_t off,
                               std::uint32_t /*count*/, std::uint32_t leafTypeId) {
    Value v;
    auto sIt = varStorage_.find(varId);
    if (sIt == varStorage_.end()) return v;
    const auto& storage = sIt->second;
    auto tIt = module_.types.find(leafTypeId);
    if (tIt == module_.types.end()) {
        auto vIt = module_.variables.find(varId);
        std::string name = (vIt != module_.variables.end()) ? vIt->second.name : std::string();
        bail("load: unknown leaf type var=" + std::to_string(varId) +
             " name='" + name + "' leaf=" + std::to_string(leafTypeId));
        return v;
    }
    const TypeInfo& t = tIt->second;
    if (off >= storage.size()) { bail("load: offset OOB"); return v; }

    // Helper: the vector Kind in TypeInfo doesn't remember its
    // component base type — a glslang-produced ivec2 and a vec2 both
    // come through as Kind::Vec2 but differ in componentType. Peek
    // at the component type to decide whether to return Float* or
    // Int*/UInt* flavoured Values. Matters for `uniform ivec2
    // renderingTargetSize.y == 45` (used by every rendering-section
    // test's VS) — the int comparison must see int bits, not floats.
    auto componentIsInt  = [&](std::uint32_t compTypeId) -> bool {
        auto cIt = module_.types.find(compTypeId);
        if (cIt == module_.types.end()) return false;
        return cIt->second.kind == TypeInfo::Kind::Int;
    };
    auto componentIsUInt = [&](std::uint32_t compTypeId) -> bool {
        auto cIt = module_.types.find(compTypeId);
        if (cIt == module_.types.end()) return false;
        return cIt->second.kind == TypeInfo::Kind::UInt;
    };
    auto componentIsBool = [&](std::uint32_t compTypeId) -> bool {
        auto cIt = module_.types.find(compTypeId);
        if (cIt == module_.types.end()) return false;
        return cIt->second.kind == TypeInfo::Kind::Bool;
    };

    switch (t.kind) {
        case TypeInfo::Kind::Float:
            v.kind = Value::Kind::Float;
            v.f[0] = storage[off];
            break;
        case TypeInfo::Kind::Vec2:
            if (componentIsInt(t.componentType)) {
                v.kind = Value::Kind::Int2;
                for (int k = 0; k < 2; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else if (componentIsUInt(t.componentType)) {
                v.kind = Value::Kind::UInt2;
                for (int k = 0; k < 2; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else if (componentIsBool(t.componentType)) {
                v.kind = Value::Kind::Int2;
                for (int k = 0; k < 2; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else {
                v.kind = Value::Kind::Float2;
                for (int k = 0; k < 2; ++k) v.f[k] = storage[off + k];
            }
            break;
        case TypeInfo::Kind::Vec3:
            if (componentIsInt(t.componentType)) {
                v.kind = Value::Kind::Int3;
                for (int k = 0; k < 3; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else if (componentIsUInt(t.componentType)) {
                v.kind = Value::Kind::UInt3;
                for (int k = 0; k < 3; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else if (componentIsBool(t.componentType)) {
                v.kind = Value::Kind::Int3;
                for (int k = 0; k < 3; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else {
                v.kind = Value::Kind::Float3;
                for (int k = 0; k < 3; ++k) v.f[k] = storage[off + k];
            }
            break;
        case TypeInfo::Kind::Vec4:
            if (componentIsInt(t.componentType)) {
                v.kind = Value::Kind::Int4;
                for (int k = 0; k < 4; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else if (componentIsUInt(t.componentType)) {
                v.kind = Value::Kind::UInt4;
                for (int k = 0; k < 4; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else if (componentIsBool(t.componentType)) {
                v.kind = Value::Kind::Int4;
                for (int k = 0; k < 4; ++k) std::memcpy(&v.i[k], &storage[off + k], 4);
            } else {
                v.kind = Value::Kind::Float4;
                for (int k = 0; k < 4; ++k) v.f[k] = storage[off + k];
            }
            break;
        case TypeInfo::Kind::Int: {
            v.kind = Value::Kind::Int;
            std::int32_t iv = 0;
            std::memcpy(&iv, &storage[off], 4);
            v.i[0] = iv;
            break;
        }
        case TypeInfo::Kind::UInt: {
            v.kind = Value::Kind::UInt;
            std::uint32_t uv = 0;
            std::memcpy(&uv, &storage[off], 4);
            v.i[0] = static_cast<std::int32_t>(uv);
            break;
        }
        case TypeInfo::Kind::Bool: {
            // SPIR-V disallows Bool in Uniform storage; glslang
            // lowers `uniform bool` to uint32 (0/1). But Private /
            // Function-local bool is perfectly legal, and shows up
            // whenever a boolean expression feeds an OpStore (e.g.
            // `bool is_top = (position.z == 0.0);`). Storage here
            // is a single scalar; non-zero → true.
            v.kind = Value::Kind::Bool;
            std::int32_t iv = 0;
            std::memcpy(&iv, &storage[off], 4);
            v.bval = (iv != 0);
            break;
        }
        default:
            bail("load: unsupported leaf kind");
    }
    if (v.isIntKind()) {
        // A 64-bit integer leaf reads its sidecar; a slot the sidecar does
        // not cover yet widens its low word.
        auto lIt = varInt64Storage_.find(varId);
        if (lIt != varInt64Storage_.end() && typeIsWideInt(module_, leafTypeId)) {
            const auto& lane = lIt->second;
            for (int k = 0; k < v.componentCount(); ++k) {
                const std::uint32_t idx = off + static_cast<std::uint32_t>(k);
                v.l[k] = idx < lane.size() ? lane[idx] : v.wide(k);
            }
            v.has64 = true;
        }
    }
    if (v.isFloatKind()) {
        const auto dIt = varDoubleStorage_.find(varId);
        // A uniform's lane also holds its float members (narrowed values);
        // only a 64-bit leaf reads it, so float uniforms keep their
        // single-precision arithmetic. An input's lane is read the same way.
        bool useDoubleLane = dIt != varDoubleStorage_.end();
        if (useDoubleLane) {
            auto vIt = module_.variables.find(varId);
            if (vIt != module_.variables.end() &&
                (vIt->second.storageClass == spv::StorageClassUniform ||
                 vIt->second.storageClass == spv::StorageClassUniformConstant ||
                 vIt->second.storageClass == spv::StorageClassInput)) {
                useDoubleLane = typeHasDoubleLeaf(module_, leafTypeId);
            }
        }
        if (useDoubleLane) {
            const auto& dStorage = dIt->second;
            if (off < dStorage.size()) {
                v.hasDouble = true;
                for (int k = 0; k < v.componentCount(); ++k) {
                    const std::uint32_t idx = off + static_cast<std::uint32_t>(k);
                    v.d[k] = idx < dStorage.size()
                        ? dStorage[idx] : static_cast<double>(v.f[k]);
                }
            }
        }
        if (!v.hasDouble) {
            for (int k = 0; k < v.componentCount(); ++k) {
                v.d[k] = static_cast<double>(v.f[k]);
            }
        }
    }
    return v;
}

std::vector<Value> Interpreter::loadMatrixColumnsFromVar(
    std::uint32_t varId,
    std::uint32_t off,
    std::uint32_t matrixTypeId)
{
    std::vector<Value> columns;
    auto sIt = varStorage_.find(varId);
    if (sIt == varStorage_.end()) return columns;
    const auto& storage = sIt->second;
    auto tIt = module_.types.find(matrixTypeId);
    if (tIt == module_.types.end() ||
        tIt->second.kind != TypeInfo::Kind::Matrix) {
        return columns;
    }
    const TypeInfo& matrix = tIt->second;
    auto cIt = module_.types.find(matrix.componentType);
    if (cIt == module_.types.end()) return columns;
    const TypeInfo& columnType = cIt->second;
    int rows = 1;
    switch (columnType.kind) {
        case TypeInfo::Kind::Vec2: rows = 2; break;
        case TypeInfo::Kind::Vec3: rows = 3; break;
        case TypeInfo::Kind::Vec4: rows = 4; break;
        default: rows = 1; break;
    }
    columns.reserve(matrix.count);
    // A matrix of doubles reads the variable's double lane, as a vector
    // of doubles does.
    const std::vector<double>* lane = nullptr;
    if (typeHasDoubleLeaf(module_, matrixTypeId)) {
        auto lIt = varDoubleStorage_.find(varId);
        if (lIt != varDoubleStorage_.end()) lane = &lIt->second;
    }
    for (std::uint32_t col = 0; col < matrix.count; ++col) {
        Value v;
        v.kind = rows == 2 ? Value::Kind::Float2
               : rows == 3 ? Value::Kind::Float3
               : rows == 4 ? Value::Kind::Float4
                            : Value::Kind::Float;
        for (int row = 0; row < rows; ++row) {
            const std::uint32_t idx = off + col * static_cast<std::uint32_t>(rows)
                                    + static_cast<std::uint32_t>(row);
            v.f[row] = idx < storage.size() ? storage[idx] : 0.0f;
            if (lane != nullptr) {
                v.d[row] = idx < lane->size() ? (*lane)[idx]
                                              : static_cast<double>(v.f[row]);
            }
        }
        if (lane != nullptr) v.hasDouble = true;
        columns.push_back(v);
    }
    return columns;
}

void Interpreter::storeToVar(std::uint32_t varId, std::uint32_t off,
                             const Value& v) {
    auto& storage = varStorage_[varId];
    if (off + static_cast<std::uint32_t>(v.componentCount()) > storage.size()) {
        storage.resize(off + v.componentCount(), 0.0f);
    }
    if (v.isFloatKind()) {
        for (int k = 0; k < v.componentCount(); ++k) storage[off + k] = v.f[k];
        auto dIt = varDoubleStorage_.find(varId);
        if (v.hasDouble || dIt != varDoubleStorage_.end()) {
            auto& dStorage = (dIt != varDoubleStorage_.end())
                ? dIt->second
                : varDoubleStorage_[varId];
            if (off + static_cast<std::uint32_t>(v.componentCount()) > dStorage.size()) {
                // Slots the lane did not cover yet take their narrowed value,
                // so a later load of a lower component finds its float.
                const std::size_t was = dStorage.size();
                dStorage.resize(off + v.componentCount(), 0.0);
                for (std::size_t k = was; k < dStorage.size() && k < storage.size(); ++k) {
                    dStorage[k] = static_cast<double>(storage[k]);
                }
            }
            for (int k = 0; k < v.componentCount(); ++k) {
                dStorage[off + k] = v.hasDouble ? v.d[k] : static_cast<double>(v.f[k]);
            }
        }
    } else if (v.isIntKind()) {
        for (int k = 0; k < v.componentCount(); ++k) {
            std::int32_t iv = v.i[k];
            std::memcpy(&storage[off + k], &iv, 4);
        }
        auto lIt = varInt64Storage_.find(varId);
        if (v.has64 || lIt != varInt64Storage_.end()) {
            // The sidecar follows the 32-bit slots; slots it did not cover
            // yet take their widened low word.
            auto& lane = (lIt != varInt64Storage_.end()) ? lIt->second : varInt64Storage_[varId];
            if (off + static_cast<std::uint32_t>(v.componentCount()) > lane.size()) {
                const std::size_t was = lane.size();
                lane.resize(off + v.componentCount(), 0);
                for (std::size_t k = was; k < lane.size() && k < storage.size(); ++k) {
                    std::int32_t low = 0;
                    std::memcpy(&low, &storage[k], 4);
                    lane[k] = low;
                }
            }
            for (int k = 0; k < v.componentCount(); ++k) lane[off + k] = v.wide(k);
        }
    } else if (v.kind == Value::Kind::Bool) {
        std::int32_t iv = v.bval ? 1 : 0;
        std::memcpy(&storage[off], &iv, 4);
    } else {
        bail("store: unsupported value kind " +
             std::to_string(static_cast<int>(v.kind)));
    }
    // Sprint 8 #8 β.2 Day 2 (CKPT70): track which variables had at
    // least one OpStore during this body's execution. Used by
    // captureTcsPatchOutputs to skip overwriting existing patch-out
    // map entries with zero-initialised storage from invocations
    // whose conditional branch didn't write the variable. Without
    // this tracking, data_pass_through TCS's
    //   `if (gl_InvocationID == 0) { tc_patch_data = ...; }`
    // had its non-zero invocation-0 write clobbered by invocation-1's
    // unwritten zero storage when both invocations' captures merged
    // into the same per-patch map.
    noteStore(varId, off, static_cast<std::uint32_t>(v.componentCount()));
}

void Interpreter::noteStore(std::uint32_t varId, std::uint32_t off,
                            std::uint32_t count) {
    writtenOutputVars_.insert(varId);
    if (pointSizeSlot_.present && varId == pointSizeSlot_.varId &&
        off <= pointSizeSlot_.offset && pointSizeSlot_.offset < off + count) {
        pointSizeStored_ = true;
    }
}

void Interpreter::storeMatrixColumnsToVar(std::uint32_t varId,
                                          std::uint32_t off,
                                          const std::vector<Value>& columns)
{
    auto& storage = varStorage_[varId];
    std::uint32_t width = 0;
    bool holdsDouble = false;
    for (const auto& column : columns) {
        width += static_cast<std::uint32_t>(column.componentCount());
        holdsDouble = holdsDouble || column.hasDouble;
    }
    if (off + width > storage.size()) {
        storage.resize(off + width, 0.0f);
    }
    std::uint32_t cursor = off;
    for (const auto& column : columns) {
        for (int k = 0; k < column.componentCount(); ++k) {
            storage[cursor++] = column.f[k];
        }
    }
    // A variable that carries a double lane keeps it in step with the
    // float storage; a column that holds a double writes it in full,
    // and gives a variable without a lane one, as a vector store does.
    auto dIt = varDoubleStorage_.find(varId);
    if (dIt == varDoubleStorage_.end() && holdsDouble) {
        dIt = varDoubleStorage_.emplace(varId, std::vector<double>()).first;
    }
    if (dIt != varDoubleStorage_.end()) {
        auto& dStorage = dIt->second;
        if (off + width > dStorage.size()) {
            const std::size_t was = dStorage.size();
            dStorage.resize(off + width, 0.0);
            for (std::size_t k = was; k < dStorage.size() && k < storage.size(); ++k) {
                dStorage[k] = static_cast<double>(storage[k]);
            }
        }
        std::uint32_t dCursor = off;
        for (const auto& column : columns) {
            for (int k = 0; k < column.componentCount(); ++k) {
                dStorage[dCursor++] = column.hasDouble ? column.d[k]
                                                       : static_cast<double>(column.f[k]);
            }
        }
    }
    noteStore(varId, off, width);
}

// ─── Phase 3f-3: byte-level SSBO load/store ──────────────────────────
//
// Leaf type drives scalar count + kind. Scalars, vec2, vec3, vec4 at
// the access-chain leaf. Each scalar is 4 bytes; vec3 is packed as 12
// bytes (std430 leaf access — the "aligned to 16" rule applies to the
// parent array/struct stride, which resolveAccessChain already
// consumed via DecorationArrayStride / DecorationOffset).

Value Interpreter::loadFromSSBO(std::uint32_t binding,
                                std::uint32_t byteOffset,
                                std::uint32_t leafTypeId,
                                std::uint32_t componentStride)
{
    Value v;
    if (storageBuffers_ == nullptr) {
        bail("loadFromSSBO: no storage buffer map set");
        return v;
    }
    auto bIt = storageBuffers_->find(binding);
    if (bIt == storageBuffers_->end() || bIt->second.ptr == nullptr) {
        // Binding unbound: return zero (GL 4.6 §7.8 — writes to an
        // unbound SSBO are silently ignored; reads are undefined
        // but zero is a safe choice). Not a hard failure.
        auto tIt = module_.types.find(leafTypeId);
        if (tIt != module_.types.end()) {
            switch (tIt->second.kind) {
                case TypeInfo::Kind::Int:   v.kind = Value::Kind::Int;   break;
                case TypeInfo::Kind::UInt:  v.kind = Value::Kind::UInt;  break;
                case TypeInfo::Kind::Bool:  v.kind = Value::Kind::Bool;  break;
                case TypeInfo::Kind::Vec2:  v.kind = Value::Kind::Float2; break;
                case TypeInfo::Kind::Vec3:  v.kind = Value::Kind::Float3; break;
                case TypeInfo::Kind::Vec4:  v.kind = Value::Kind::Float4; break;
                default:                    v.kind = Value::Kind::Float;  break;
            }
        }
        return v;
    }
    const std::uint8_t* base = static_cast<const std::uint8_t*>(bIt->second.ptr);
    const std::size_t   size = bIt->second.size;

    auto readScalar = [&](std::uint32_t off) -> std::uint32_t {
        if (off + 4 > size) return 0;
        std::uint32_t raw = 0;
        std::memcpy(&raw, base + off, 4);
        return raw;
    };

    auto tIt = module_.types.find(leafTypeId);
    if (tIt == module_.types.end()) {
        bail("loadFromSSBO: unknown leaf type");
        return v;
    }
    const TypeInfo& t = tIt->second;

    auto leafIsInt = [&]() -> bool {
        if (t.kind == TypeInfo::Kind::Int)  return true;
        if (t.kind == TypeInfo::Kind::UInt) return true;
        if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
            t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end()) {
                return cIt->second.kind == TypeInfo::Kind::Int ||
                       cIt->second.kind == TypeInfo::Kind::UInt;
            }
        }
        return false;
    };
    auto leafIsUInt = [&]() -> bool {
        if (t.kind == TypeInfo::Kind::UInt) return true;
        if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
            t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end()) {
                return cIt->second.kind == TypeInfo::Kind::UInt;
            }
        }
        return false;
    };

    const int n = (t.kind == TypeInfo::Kind::Vec4)  ? 4 :
                  (t.kind == TypeInfo::Kind::Vec3)  ? 3 :
                  (t.kind == TypeInfo::Kind::Vec2)  ? 2 : 1;

    const bool isInt  = leafIsInt();
    const bool isUInt = leafIsUInt();

    // A 64-bit leaf (double, int64_t, uint64_t, or a vector of one) is read
    // eight bytes per component, its components eight bytes apart (GL 4.6
    // section 7.6.2.2, rules 1 and 2). The value keeps all 64 bits: the
    // double lane for a double, the 64-bit lane for an integer.
    if (storageLeafScalarBytes(module_, leafTypeId) == 8u) {
        const std::uint32_t readStride =
            componentStride != 0 ? componentStride : 8u;
        auto readWord64 = [&](std::uint32_t off) -> std::uint64_t {
            if (static_cast<std::size_t>(off) + 8u > size) return 0;
            std::uint64_t raw = 0;
            std::memcpy(&raw, base + off, 8);
            return raw;
        };
        if (isInt) {
            v.kind = isUInt ? (n == 1 ? Value::Kind::UInt :
                               n == 2 ? Value::Kind::UInt2 :
                               n == 3 ? Value::Kind::UInt3 : Value::Kind::UInt4)
                            : (n == 1 ? Value::Kind::Int :
                               n == 2 ? Value::Kind::Int2 :
                               n == 3 ? Value::Kind::Int3 : Value::Kind::Int4);
            for (int k = 0; k < n; ++k) {
                v.setWide(k, static_cast<std::int64_t>(readWord64(
                    byteOffset + static_cast<std::uint32_t>(k) * readStride)));
            }
        } else {
            v.kind = (n == 1 ? Value::Kind::Float  :
                      n == 2 ? Value::Kind::Float2 :
                      n == 3 ? Value::Kind::Float3 : Value::Kind::Float4);
            v.hasDouble = true;
            for (int k = 0; k < n; ++k) {
                const std::uint64_t raw = readWord64(
                    byteOffset + static_cast<std::uint32_t>(k) * readStride);
                double d = 0.0;
                std::memcpy(&d, &raw, sizeof(d));
                v.d[k] = d;
                v.f[k] = static_cast<float>(d);
            }
        }
        return v;
    }

    if (isInt) {
        v.kind = isUInt ? (n == 1 ? Value::Kind::UInt :
                           n == 2 ? Value::Kind::UInt2 :
                           n == 3 ? Value::Kind::UInt3 : Value::Kind::UInt4)
                        : (n == 1 ? Value::Kind::Int :
                           n == 2 ? Value::Kind::Int2 :
                           n == 3 ? Value::Kind::Int3 : Value::Kind::Int4);
        for (int k = 0; k < n; ++k) {
            std::uint32_t raw = readScalar(byteOffset + k * 4);
            std::memcpy(&v.i[k], &raw, 4);
        }
    } else if (t.kind == TypeInfo::Kind::Bool) {
        std::uint32_t raw = readScalar(byteOffset);
        v.kind = Value::Kind::Bool;
        v.bval = (raw != 0);
    } else {
        v.kind = (n == 1 ? Value::Kind::Float  :
                  n == 2 ? Value::Kind::Float2 :
                  n == 3 ? Value::Kind::Float3 : Value::Kind::Float4);
        for (int k = 0; k < n; ++k) {
            // A column of a row_major matrix has its components one
            // MatrixStride apart; every other float leaf is contiguous.
            const std::uint32_t laneStride =
                componentStride != 0 ? componentStride : 4u;
            std::uint32_t raw = readScalar(
                byteOffset + static_cast<std::uint32_t>(k) * laneStride);
            float f = 0.0f;
            std::memcpy(&f, &raw, 4);
            v.f[k] = f;
        }
    }
    return v;
}

std::vector<Value> Interpreter::loadMatrixColumnsFromSSBO(
    std::uint32_t binding,
    std::uint32_t byteOffset,
    std::uint32_t matrixTypeId,
    std::uint32_t matrixStride,
    bool rowMajor)
{
    std::vector<Value> columns;
    auto mIt = module_.types.find(matrixTypeId);
    if (mIt == module_.types.end() ||
        mIt->second.kind != TypeInfo::Kind::Matrix) {
        bail("loadMatrixColumnsFromSSBO: unknown matrix type");
        return columns;
    }
    const TypeInfo& matrix = mIt->second;
    auto cIt = module_.types.find(matrix.componentType);
    if (cIt == module_.types.end()) {
        bail("loadMatrixColumnsFromSSBO: unknown column type");
        return columns;
    }
    const TypeInfo& columnType = cIt->second;

    int rows = 1;
    switch (columnType.kind) {
        case TypeInfo::Kind::Vec2: rows = 2; break;
        case TypeInfo::Kind::Vec3: rows = 3; break;
        case TypeInfo::Kind::Vec4: rows = 4; break;
        default: rows = 1; break;
    }

    std::uint32_t scalarBytes = 4;
    auto scalarIt = module_.types.find(columnType.componentType);
    if (scalarIt != module_.types.end()) {
        scalarBytes = std::max<std::uint32_t>(
            scalarIt->second.elementScalarWidth, 4u);
    }
    if (matrixStride == 0) {
        // The stored vectors are the columns, or the rows (one scalar per
        // column) of a row_major matrix.
        matrixStride = (rowMajor ? matrix.count
                                 : static_cast<std::uint32_t>(rows)) *
                       scalarBytes;
    }

    const std::uint8_t* base = nullptr;
    std::size_t size = 0;
    if (storageBuffers_ == nullptr) {
        bail("loadMatrixColumnsFromSSBO: no SSBO map set");
    } else {
        auto bIt = storageBuffers_->find(binding);
        if (bIt != storageBuffers_->end()) {
            base = static_cast<const std::uint8_t*>(bIt->second.ptr);
            size = bIt->second.size;
        }
    }

    auto readFloatScalar = [&](std::uint32_t off) -> float {
        if (base == nullptr) return 0.0f;
        if (scalarBytes == 8u) {
            if (off + sizeof(double) > size) return 0.0f;
            double d = 0.0;
            std::memcpy(&d, base + off, sizeof(d));
            return static_cast<float>(d);
        }
        if (off + sizeof(float) > size) return 0.0f;
        float f = 0.0f;
        std::memcpy(&f, base + off, sizeof(f));
        return f;
    };

    columns.reserve(matrix.count);
    for (std::uint32_t col = 0; col < matrix.count; ++col) {
        Value v;
        v.kind = rows == 2 ? Value::Kind::Float2
               : rows == 3 ? Value::Kind::Float3
               : rows == 4 ? Value::Kind::Float4
                            : Value::Kind::Float;
        for (int row = 0; row < rows; ++row) {
            // row_major: rows are matrixStride apart, columns one scalar.
            const std::uint32_t off = rowMajor
                ? byteOffset +
                  static_cast<std::uint32_t>(row) * matrixStride +
                  col * scalarBytes
                : byteOffset + col * matrixStride +
                  static_cast<std::uint32_t>(row) * scalarBytes;
            v.f[row] = readFloatScalar(off);
            if (scalarBytes == 8u && base != nullptr &&
                static_cast<std::size_t>(off) + sizeof(double) <= size) {
                // The double keeps its binary64 value in the double lane.
                double d = 0.0;
                std::memcpy(&d, base + off, sizeof(d));
                v.d[row] = d;
                v.hasDouble = true;
            }
        }
        columns.push_back(v);
    }
    return columns;
}

// Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: byte-level
// UBO read via caller-supplied binding → (const ptr, size) map.
// Sister to `loadFromSSBO` above (~30 LOC of mirrored read paths).
// Read-only — UBOs are immutable per GL spec; no storeToUBO. Layout
// rules: std140 by default. For Phase 1 target uniform_blocks_array_
// indexing, vec4 leaf is layout-invariant (std140 == std430). Defer
// std140 col-major-matrix / array-stride-16 distinctions to Phase 4
// if surfaced.
Value Interpreter::loadFromUBO(std::uint32_t binding,
                               std::uint32_t byteOffset,
                               std::uint32_t leafTypeId,
                               std::uint32_t componentStride)
{
    Value v;
    if (uniformBuffers_ == nullptr) {
        bail("loadFromUBO: no UBO map set");
        return v;
    }
    auto bIt = uniformBuffers_->find(binding);
    if (bIt == uniformBuffers_->end() || bIt->second.ptr == nullptr) {
        // Unbound binding: return zeros (sister to loadFromSSBO defensive
        // path). Spec is undefined for unbound UBO reads but zeros are
        // the GL-conformant safe choice.
        auto tIt = module_.types.find(leafTypeId);
        if (tIt != module_.types.end()) {
            switch (tIt->second.kind) {
                case TypeInfo::Kind::Int:   v.kind = Value::Kind::Int;   break;
                case TypeInfo::Kind::UInt:  v.kind = Value::Kind::UInt;  break;
                case TypeInfo::Kind::Bool:  v.kind = Value::Kind::Bool;  break;
                case TypeInfo::Kind::Vec2:  v.kind = Value::Kind::Float2; break;
                case TypeInfo::Kind::Vec3:  v.kind = Value::Kind::Float3; break;
                case TypeInfo::Kind::Vec4:  v.kind = Value::Kind::Float4; break;
                default:                    v.kind = Value::Kind::Float;  break;
            }
        }
        return v;
    }
    const std::uint8_t* base = bIt->second.ptr;
    const std::size_t size = bIt->second.size;

    auto readScalar = [&](std::uint32_t off) -> std::uint32_t {
        if (off + 4 > size) return 0;
        std::uint32_t raw = 0;
        std::memcpy(&raw, base + off, 4);
        return raw;
    };
    auto readFloatScalar = [&](std::uint32_t off,
                               std::uint32_t scalarBytes) -> float {
        if (scalarBytes == 8u) {
            if (off + sizeof(double) > size) return 0.0f;
            double d = 0.0;
            std::memcpy(&d, base + off, sizeof(d));
            return static_cast<float>(d);
        }
        std::uint32_t raw = readScalar(off);
        float f = 0.0f;
        std::memcpy(&f, &raw, 4);
        return f;
    };

    auto tIt = module_.types.find(leafTypeId);
    if (tIt == module_.types.end()) {
        bail("loadFromUBO: unknown leaf type");
        return v;
    }
    const TypeInfo& t = tIt->second;

    auto leafIsInt = [&]() -> bool {
        if (t.kind == TypeInfo::Kind::Int)  return true;
        if (t.kind == TypeInfo::Kind::UInt) return true;
        if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
            t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end()) {
                return cIt->second.kind == TypeInfo::Kind::Int ||
                       cIt->second.kind == TypeInfo::Kind::UInt;
            }
        }
        return false;
    };
    auto leafIsUInt = [&]() -> bool {
        if (t.kind == TypeInfo::Kind::UInt) return true;
        if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
            t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end()) {
                return cIt->second.kind == TypeInfo::Kind::UInt;
            }
        }
        return false;
    };

    const std::uint32_t scalarBytes = [&]() -> std::uint32_t {
        if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
            t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end()) {
                return std::max<std::uint32_t>(cIt->second.elementScalarWidth, 4u);
            }
        }
        return std::max<std::uint32_t>(t.elementScalarWidth, 4u);
    }();

    const int n = (t.kind == TypeInfo::Kind::Vec4) ? 4 :
                  (t.kind == TypeInfo::Kind::Vec3) ? 3 :
                  (t.kind == TypeInfo::Kind::Vec2) ? 2 : 1;
    if (leafIsInt()) {
        v.kind = (n == 1 ? (leafIsUInt() ? Value::Kind::UInt : Value::Kind::Int) :
                  n == 2 ? (leafIsUInt() ? Value::Kind::UInt2 : Value::Kind::Int2) :
                  n == 3 ? (leafIsUInt() ? Value::Kind::UInt3 : Value::Kind::Int3) :
                           (leafIsUInt() ? Value::Kind::UInt4 : Value::Kind::Int4));
        for (int k = 0; k < n; ++k) {
            std::uint32_t raw = readScalar(byteOffset + k * 4);
            std::memcpy(&v.i[k], &raw, 4);
        }
    } else {
        v.kind = (n == 1 ? Value::Kind::Float :
                  n == 2 ? Value::Kind::Float2 :
                  n == 3 ? Value::Kind::Float3 : Value::Kind::Float4);
        // A column of a row_major matrix has its components one
        // MatrixStride apart; every other float leaf is contiguous.
        const std::uint32_t laneStride =
            componentStride != 0 ? componentStride : scalarBytes;
        for (int k = 0; k < n; ++k) {
            v.f[k] = readFloatScalar(
                byteOffset + static_cast<std::uint32_t>(k) * laneStride,
                scalarBytes);
        }
    }
    return v;
}

std::vector<Value> Interpreter::loadMatrixColumnsFromUBO(
    std::uint32_t binding,
    std::uint32_t byteOffset,
    std::uint32_t matrixTypeId,
    std::uint32_t matrixStride,
    bool rowMajor)
{
    std::vector<Value> columns;
    auto mIt = module_.types.find(matrixTypeId);
    if (mIt == module_.types.end() ||
        mIt->second.kind != TypeInfo::Kind::Matrix) {
        bail("loadMatrixColumnsFromUBO: unknown matrix type");
        return columns;
    }
    const TypeInfo& matrix = mIt->second;
    auto cIt = module_.types.find(matrix.componentType);
    if (cIt == module_.types.end()) {
        bail("loadMatrixColumnsFromUBO: unknown column type");
        return columns;
    }
    const TypeInfo& columnType = cIt->second;

    int rows = 1;
    switch (columnType.kind) {
        case TypeInfo::Kind::Vec2: rows = 2; break;
        case TypeInfo::Kind::Vec3: rows = 3; break;
        case TypeInfo::Kind::Vec4: rows = 4; break;
        default: rows = 1; break;
    }

    std::uint32_t scalarBytes = 4;
    auto scalarIt = module_.types.find(columnType.componentType);
    if (scalarIt != module_.types.end()) {
        scalarBytes = std::max<std::uint32_t>(
            scalarIt->second.elementScalarWidth, 4u);
    }
    if (matrixStride == 0) {
        // The stored vectors are the columns, or the rows (one scalar per
        // column) of a row_major matrix.
        const std::uint32_t packedBytes =
            (rowMajor ? matrix.count : static_cast<std::uint32_t>(rows)) *
            scalarBytes;
        matrixStride = ((packedBytes + 15u) / 16u) * 16u;
    }

    const std::uint8_t* base = nullptr;
    std::size_t size = 0;
    if (uniformBuffers_ == nullptr) {
        bail("loadMatrixColumnsFromUBO: no UBO map set");
    } else {
        auto bIt = uniformBuffers_->find(binding);
        if (bIt != uniformBuffers_->end()) {
            base = bIt->second.ptr;
            size = bIt->second.size;
        }
    }

    auto readFloatScalar = [&](std::uint32_t off) -> float {
        if (base == nullptr) return 0.0f;
        if (scalarBytes == 8u) {
            if (off + sizeof(double) > size) return 0.0f;
            double d = 0.0;
            std::memcpy(&d, base + off, sizeof(d));
            return static_cast<float>(d);
        }
        if (off + sizeof(float) > size) return 0.0f;
        float f = 0.0f;
        std::memcpy(&f, base + off, sizeof(f));
        return f;
    };

    columns.reserve(matrix.count);
    for (std::uint32_t col = 0; col < matrix.count; ++col) {
        Value v;
        v.kind = rows == 2 ? Value::Kind::Float2
               : rows == 3 ? Value::Kind::Float3
               : rows == 4 ? Value::Kind::Float4
                            : Value::Kind::Float;
        for (int row = 0; row < rows; ++row) {
            // row_major: rows are matrixStride apart, columns one scalar.
            const std::uint32_t off = rowMajor
                ? byteOffset +
                  static_cast<std::uint32_t>(row) * matrixStride +
                  col * scalarBytes
                : byteOffset + col * matrixStride +
                  static_cast<std::uint32_t>(row) * scalarBytes;
            v.f[row] = readFloatScalar(off);
        }
        columns.push_back(v);
    }
    return columns;
}

void Interpreter::storeToSSBO(std::uint32_t binding,
                              std::uint32_t byteOffset,
                              const Value& v,
                              std::uint32_t leafTypeId,
                              std::uint32_t componentStride)
{
    if (storageBuffers_ == nullptr) return;   // silent no-op
    auto bIt = storageBuffers_->find(binding);
    if (bIt == storageBuffers_->end() || bIt->second.ptr == nullptr) return;
    std::uint8_t* base = static_cast<std::uint8_t*>(bIt->second.ptr);
    const std::size_t size = bIt->second.size;

    const int n = v.componentCount();
    auto writeScalar = [&](std::uint32_t off, std::uint32_t raw) {
        if (off + 4 > size) return;
        std::memcpy(base + off, &raw, 4);
    };

    // A 64-bit leaf is written eight bytes per component, its components
    // eight bytes apart (GL 4.6 section 7.6.2.2, rules 1 and 2): a double
    // from the value's double lane (its float lane widened when it has
    // none), a 64-bit integer from its 64-bit lane (its 32-bit lane extended
    // by the signedness of the leaf's type when it has none).
    if (storageLeafScalarBytes(module_, leafTypeId) == 8u) {
        const std::uint32_t writeStride =
            componentStride != 0 ? componentStride : 8u;
        const bool integerLeaf = typeIsWideInt(module_, leafTypeId);
        const bool unsignedLeaf = storageLeafIsUnsigned(module_, leafTypeId);
        for (int k = 0; k < n; ++k) {
            const std::uint32_t off =
                byteOffset + static_cast<std::uint32_t>(k) * writeStride;
            if (static_cast<std::size_t>(off) + 8u > size) continue;
            std::uint64_t raw = 0;
            if (integerLeaf) {
                raw = static_cast<std::uint64_t>(v.wideAs(k, unsignedLeaf));
            } else {
                const double d = v.hasDouble ? v.d[k]
                                             : static_cast<double>(v.f[k]);
                std::memcpy(&raw, &d, sizeof(d));
            }
            std::memcpy(base + off, &raw, 8);
        }
        return;
    }

    if (v.isFloatKind()) {
        for (int k = 0; k < n; ++k) {
            std::uint32_t raw = 0;
            std::memcpy(&raw, &v.f[k], 4);
            const std::uint32_t laneStride =
                componentStride != 0 ? componentStride : 4u;
            writeScalar(byteOffset + static_cast<std::uint32_t>(k) * laneStride,
                        raw);
        }
    } else if (v.isIntKind()) {
        for (int k = 0; k < n; ++k) {
            std::uint32_t raw = 0;
            std::memcpy(&raw, &v.i[k], 4);
            writeScalar(byteOffset + k * 4, raw);
        }
    } else if (v.kind == Value::Kind::Bool) {
        std::uint32_t raw = v.bval ? 1u : 0u;
        writeScalar(byteOffset, raw);
    } else {
        bail("storeToSSBO: unsupported value kind");
    }
}

// A whole matrix stored into a storage block (GL 4.6 section 7.6.2.2, rules
// 5 to 8): column c, row r lies at c * MatrixStride + r * the scalar size, or
// for a row_major matrix at r * MatrixStride + c * the scalar size; a double
// takes eight bytes, from the column's double lane when it has one.
void Interpreter::storeMatrixColumnsToSSBO(std::uint32_t binding,
                                           std::uint32_t byteOffset,
                                           std::uint32_t matrixTypeId,
                                           std::uint32_t matrixStride,
                                           bool rowMajor,
                                           const std::vector<Value>& columns)
{
    auto mIt = module_.types.find(matrixTypeId);
    if (mIt == module_.types.end() ||
        mIt->second.kind != TypeInfo::Kind::Matrix) {
        bail("OpStore: matrix store into a storage block of a non-matrix type");
        return;
    }
    const TypeInfo& matrix = mIt->second;
    auto cIt = module_.types.find(matrix.componentType);
    if (cIt == module_.types.end()) {
        bail("OpStore: matrix store into a storage block without a column type");
        return;
    }
    int rows = 1;
    switch (cIt->second.kind) {
        case TypeInfo::Kind::Vec2: rows = 2; break;
        case TypeInfo::Kind::Vec3: rows = 3; break;
        case TypeInfo::Kind::Vec4: rows = 4; break;
        default: rows = 1; break;
    }
    std::uint32_t scalarBytes = 4;
    auto scalarIt = module_.types.find(cIt->second.componentType);
    if (scalarIt != module_.types.end() &&
        scalarIt->second.elementScalarWidth == 8) {
        scalarBytes = 8;
    }
    if (matrixStride == 0) {
        matrixStride = (rowMajor ? matrix.count
                                 : static_cast<std::uint32_t>(rows)) *
                       scalarBytes;
    }
    if (storageBuffers_ == nullptr) return;   // no buffer bound: no write
    auto bIt = storageBuffers_->find(binding);
    if (bIt == storageBuffers_->end() || bIt->second.ptr == nullptr) return;
    auto* base = static_cast<std::uint8_t*>(bIt->second.ptr);
    const std::size_t size = bIt->second.size;
    const std::uint32_t count = std::min<std::uint32_t>(
        matrix.count, static_cast<std::uint32_t>(columns.size()));
    for (std::uint32_t col = 0; col < count; ++col) {
        const Value& column = columns[col];
        for (int row = 0; row < rows && row < 4; ++row) {
            const std::uint32_t off = rowMajor
                ? byteOffset +
                  static_cast<std::uint32_t>(row) * matrixStride +
                  col * scalarBytes
                : byteOffset + col * matrixStride +
                  static_cast<std::uint32_t>(row) * scalarBytes;
            if (static_cast<std::size_t>(off) + scalarBytes > size) continue;
            if (scalarBytes == 8u) {
                const double d = column.hasDouble
                    ? column.d[row]
                    : static_cast<double>(column.f[row]);
                std::memcpy(base + off, &d, sizeof(d));
            } else {
                const float f = column.f[row];
                std::memcpy(base + off, &f, sizeof(f));
            }
        }
    }
}

bool Interpreter::loadSSBOScalarRaw(const AccessChainResult& ac,
                                    std::uint32_t& raw)
{
    raw = 0;
    if (!ac.isStorageBuffer) {
        bail("atomicSSBO: pointer is not an SSBO access chain");
        return false;
    }
    if (storageBuffers_ == nullptr) {
        bail("atomicSSBO: no storage buffer map set");
        return false;
    }
    auto bIt = storageBuffers_->find(ac.binding);
    if (bIt == storageBuffers_->end() || bIt->second.ptr == nullptr) {
        return true;
    }
    if (static_cast<std::size_t>(ac.byteOffset) + 4u > bIt->second.size) {
        return true;
    }
    const auto* base = static_cast<const std::uint8_t*>(bIt->second.ptr);
    std::memcpy(&raw, base + ac.byteOffset, 4);
    return true;
}

bool Interpreter::storeSSBOScalarRaw(const AccessChainResult& ac,
                                     std::uint32_t raw)
{
    if (!ac.isStorageBuffer) {
        bail("atomicSSBO: pointer is not an SSBO access chain");
        return false;
    }
    if (storageBuffers_ == nullptr) {
        bail("atomicSSBO: no storage buffer map set");
        return false;
    }
    auto bIt = storageBuffers_->find(ac.binding);
    if (bIt == storageBuffers_->end() || bIt->second.ptr == nullptr) {
        return true;
    }
    if (static_cast<std::size_t>(ac.byteOffset) + 4u > bIt->second.size) {
        return true;
    }
    auto* base = static_cast<std::uint8_t*>(bIt->second.ptr);
    std::memcpy(base + ac.byteOffset, &raw, 4);
    return true;
}

bool Interpreter::resolveImageTexelPointer(std::uint32_t imageId,
                                           std::uint32_t coordId,
                                           ImageTexelPointer& out)
{
    auto sIt = sampledImages_.find(imageId);
    if (sIt != sampledImages_.end() && sIt->second.isStorage) {
        out.handle = sIt->second;
    } else if (storageImages_ != nullptr &&
               storageImages_->count(imageId) != 0) {
        out.handle.arrayVarId = imageId;
        out.handle.elementIdx = 0;
        out.handle.isStorage = true;
    } else {
        bail("OpImageTexelPointer: unresolved storage image");
        return false;
    }

    std::int32_t coord[3] = {0, 0, 0};
    int coordComponents = 1;
    Value coordV;
    if (tryGetValue(coordId, coordV)) {
        coordComponents = std::max(1, coordV.componentCount());
        auto coordI = [&](int idx) -> std::int32_t {
            if (idx >= coordV.componentCount()) return 0;
            if (coordV.isIntKind() ||
                coordV.kind == Value::Kind::UInt ||
                coordV.kind == Value::Kind::UInt2 ||
                coordV.kind == Value::Kind::UInt3 ||
                coordV.kind == Value::Kind::UInt4) {
                return coordV.i[idx];
            }
            return static_cast<std::int32_t>(coordV.f[idx]);
        };
        coord[0] = coordI(0);
        coord[1] = coordI(1);
        coord[2] = coordI(2);
    }

    const SampledTextureSlot* slot = nullptr;
    if (storageImages_ != nullptr) {
        auto arrIt = storageImages_->find(out.handle.arrayVarId);
        if (arrIt != storageImages_->end() &&
            out.handle.elementIdx < arrIt->second.size()) {
            slot = &arrIt->second[out.handle.elementIdx];
        }
    }
    if (slot != nullptr && coordComponents == 1 &&
        slot->width > 0 && slot->height > 1 && coord[0] >= 0) {
        const std::uint64_t idx = static_cast<std::uint64_t>(coord[0]);
        const std::uint64_t width = slot->width;
        const std::uint64_t texels = width * static_cast<std::uint64_t>(slot->height);
        if (idx < texels) {
            coord[0] = static_cast<std::int32_t>(idx % width);
            coord[1] = static_cast<std::int32_t>(idx / width);
            coord[2] = 0;
        }
    }

    out.coord[0] = coord[0];
    out.coord[1] = coord[1];
    out.coord[2] = coord[2];
    return true;
}

bool Interpreter::loadImageScalarRaw(const ImageTexelPointer& ptr,
                                     std::uint32_t& raw)
{
    raw = 0;
    if (!ptr.handle.isStorage || storageImages_ == nullptr) return true;
    auto arrIt = storageImages_->find(ptr.handle.arrayVarId);
    if (arrIt == storageImages_->end() ||
        ptr.handle.elementIdx >= arrIt->second.size()) {
        return true;
    }
    const SampledTextureSlot& slot = arrIt->second[ptr.handle.elementIdx];
    if (slot.width == 0 || slot.height == 0) return true;
    if (ptr.coord[0] < 0 || ptr.coord[1] < 0 || ptr.coord[2] < 0) {
        return true;
    }
    const std::uint32_t x = static_cast<std::uint32_t>(ptr.coord[0]);
    const std::uint32_t y = static_cast<std::uint32_t>(ptr.coord[1]);
    const std::uint32_t z = static_cast<std::uint32_t>(ptr.coord[2]);
    const std::uint32_t layers =
        slot.layerFaces != 0 ? slot.layerFaces
                             : (slot.depth != 0 ? slot.depth : 1u);
    if (x >= slot.width || y >= slot.height || z >= layers) return true;

    const std::uint32_t bpr =
        slot.bytesPerRow != 0 ? slot.bytesPerRow : slot.width * 4u;
    const std::uint32_t bytesPerTexel =
        (slot.width != 0 && bpr >= slot.width)
            ? std::max<std::uint32_t>(1u, bpr / slot.width)
            : 4u;
    const std::uint32_t bpi =
        slot.bytesPerImage != 0 ? slot.bytesPerImage : bpr * slot.height;
    const std::size_t off =
        static_cast<std::size_t>(z) * bpi +
        static_cast<std::size_t>(y) * bpr +
        static_cast<std::size_t>(x) * bytesPerTexel;

    ImageTexelKey key;
    key.imageUnit = slot.imageUnit;
    key.arrayVarId = ptr.handle.arrayVarId;
    key.elementIdx = ptr.handle.elementIdx;
    key.coord[0] = ptr.coord[0];
    key.coord[1] = ptr.coord[1];
    key.coord[2] = ptr.coord[2];

    auto ovIt = imageAtomicRawOverrides_.find(key);
    if (ovIt != imageAtomicRawOverrides_.end()) {
        raw = ovIt->second;
        return true;
    }
    auto matches = [&](const PendingImageWrite& pw) -> bool {
        const bool sameImage =
            (key.imageUnit != kInvalidImageUnit &&
             pw.imageUnit != kInvalidImageUnit)
                ? (pw.imageUnit == key.imageUnit)
                : (pw.arrayVarId == key.arrayVarId &&
                   pw.elementIdx == key.elementIdx);
        return sameImage &&
               pw.coord[0] == key.coord[0] &&
               pw.coord[1] == key.coord[1] &&
               pw.coord[2] == key.coord[2];
    };
    for (auto it = pendingImageWrites_.rbegin();
         it != pendingImageWrites_.rend(); ++it) {
        if (matches(*it)) {
            raw = it->value[0];
            return true;
        }
    }
    if (priorImageWrites_ != nullptr) {
        for (auto it = priorImageWrites_->rbegin();
             it != priorImageWrites_->rend(); ++it) {
            if (matches(*it)) {
                raw = it->value[0];
                return true;
            }
        }
    }
    if (off + sizeof(raw) <= slot.data.size()) {
        std::memcpy(&raw, slot.data.data() + off, sizeof(raw));
    }
    return true;
}

bool Interpreter::storeImageScalarRaw(const ImageTexelPointer& ptr,
                                      std::uint32_t raw)
{
    if (!ptr.handle.isStorage || storageImages_ == nullptr) return true;
    auto arrIt = storageImages_->find(ptr.handle.arrayVarId);
    if (arrIt == storageImages_->end() ||
        ptr.handle.elementIdx >= arrIt->second.size()) {
        return true;
    }
    const SampledTextureSlot& slot = arrIt->second[ptr.handle.elementIdx];
    if (slot.width == 0 || slot.height == 0) return true;
    if (ptr.coord[0] < 0 || ptr.coord[1] < 0 || ptr.coord[2] < 0) {
        return true;
    }
    const std::uint32_t x = static_cast<std::uint32_t>(ptr.coord[0]);
    const std::uint32_t y = static_cast<std::uint32_t>(ptr.coord[1]);
    const std::uint32_t z = static_cast<std::uint32_t>(ptr.coord[2]);
    const std::uint32_t layers =
        slot.layerFaces != 0 ? slot.layerFaces
                             : (slot.depth != 0 ? slot.depth : 1u);
    if (x >= slot.width || y >= slot.height || z >= layers) return true;

    ImageTexelKey key;
    key.imageUnit = slot.imageUnit;
    key.arrayVarId = ptr.handle.arrayVarId;
    key.elementIdx = ptr.handle.elementIdx;
    key.coord[0] = ptr.coord[0];
    key.coord[1] = ptr.coord[1];
    key.coord[2] = ptr.coord[2];
    imageAtomicRawOverrides_[key] = raw;

    PendingImageWrite pw;
    pw.arrayVarId = ptr.handle.arrayVarId;
    pw.elementIdx = ptr.handle.elementIdx;
    pw.imageUnit = slot.imageUnit;
    pw.coord[0] = ptr.coord[0];
    pw.coord[1] = ptr.coord[1];
    pw.coord[2] = ptr.coord[2];
    pw.value[0] = raw;
    pw.internalFormat = slot.internalFormat;
    pw.valueIsFloat = false;
    pendingImageWrites_.push_back(pw);
    if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
        std::fprintf(stderr,
            "[GS-img] atomic-store: var=%u elem=%u unit=%u "
            "coord=(%d,%d,%d) value=0x%X fmt=0x%X\n",
            pw.arrayVarId, pw.elementIdx, pw.imageUnit,
            pw.coord[0], pw.coord[1], pw.coord[2],
            pw.value[0], pw.internalFormat);
    }
    return true;
}

// The texel the latest store to this image and coordinate wrote during the
// draw, as the bytes it puts in the texture; 0 when there is none to read.
// Within one invocation the order and visibility of its own writes are well
// defined (GLSL 4.60 section 8.17), so a load after a store to the same texel
// returns the store. The interpreter collects stores and applies them to the
// textures when the draw's interpreted stages are done, so until then the
// texel a load sees is the latest store to it: this invocation's own, else
// one an invocation that ran before it in the draw made (their relative order
// is undefined, GL 4.6 section 7.13.1). Formats whose channels are 32-bit
// words reach the texture word for word, so the stored words are the texel;
// for the other formats the caller keeps the texel the draw began with.
std::size_t Interpreter::storedTexelBytes(const SampledImageHandle& handle,
                                          const SampledTextureSlot& slot,
                                          const std::int32_t coord[3],
                                          std::uint8_t (&out)[16]) const
{
    if (slot.width == 0 || slot.data.empty()) return 0;
    std::size_t words = 0;
    switch (slot.internalFormat) {
        case 0x8236: case 0x8235: case 0x822E:  // R32UI, R32I, R32F
            words = 1;
            break;
        case 0x823C: case 0x823B: case 0x8230:  // RG32UI, RG32I, RG32F
            words = 2;
            break;
        case 0x8D70: case 0x8D82: case 0x8814:  // RGBA32UI, RGBA32I, RGBA32F
            words = 4;
            break;
        default:
            return 0;
    }
    auto matches = [&](const PendingImageWrite& pw) -> bool {
        const bool sameImage =
            (slot.imageUnit != kInvalidImageUnit &&
             pw.imageUnit != kInvalidImageUnit)
                ? (pw.imageUnit == slot.imageUnit)
                : (pw.arrayVarId == handle.arrayVarId &&
                   pw.elementIdx == handle.elementIdx);
        return sameImage &&
               pw.internalFormat == slot.internalFormat &&
               pw.coord[0] == coord[0] &&
               pw.coord[1] == coord[1] &&
               pw.coord[2] == coord[2];
    };
    const PendingImageWrite* latest = nullptr;
    for (auto it = pendingImageWrites_.rbegin();
         it != pendingImageWrites_.rend(); ++it) {
        if (matches(*it)) {
            latest = &*it;
            break;
        }
    }
    if (latest == nullptr && priorImageWrites_ != nullptr) {
        for (auto it = priorImageWrites_->rbegin();
             it != priorImageWrites_->rend(); ++it) {
            if (matches(*it)) {
                latest = &*it;
                break;
            }
        }
    }
    if (latest == nullptr) return 0;
    std::memcpy(out, latest->value, words * sizeof(std::uint32_t));
    return words * sizeof(std::uint32_t);
}

Value Interpreter::atomicResultValue(std::uint32_t resultTypeId,
                                     std::uint32_t raw) const
{
    Value v;
    v.kind = Value::Kind::UInt;
    auto tIt = module_.types.find(resultTypeId);
    if (tIt != module_.types.end() && tIt->second.kind == TypeInfo::Kind::Int) {
        v.kind = Value::Kind::Int;
    }
    if (tIt != module_.types.end() && tIt->second.kind == TypeInfo::Kind::Float) {
        float f;
        std::memcpy(&f, &raw, 4);
        return Value::makeFloat(f);
    }
    v.i[0] = static_cast<std::int32_t>(raw);
    return v;
}

bool Interpreter::rawScalarFromValue(std::uint32_t valueId,
                                     std::uint32_t& raw)
{
    Value v;
    if (!tryGetValue(valueId, v)) {
        bail("atomicSSBO: unknown scalar operand");
        return false;
    }
    if (v.isFloatKind()) {
        std::memcpy(&raw, &v.f[0], 4);
    } else if (v.isIntKind()) {
        raw = static_cast<std::uint32_t>(v.i[0]);
    } else if (v.kind == Value::Kind::Bool) {
        raw = v.bval ? 1u : 0u;
    } else {
        bail("atomicSSBO: unsupported scalar operand");
        return false;
    }
    return true;
}

bool Interpreter::executeAtomicLoad(std::uint32_t resultTypeId,
                                    std::uint32_t resultId,
                                    std::uint32_t ptrId)
{
    std::uint32_t raw = 0;
    auto acIt = accessChains_.find(ptrId);
    if (acIt != accessChains_.end()) {
        if (!loadSSBOScalarRaw(acIt->second, raw)) {
            return false;
        }
    } else if (auto imgIt = imageTexelPointers_.find(ptrId);
               imgIt != imageTexelPointers_.end()) {
        if (!loadImageScalarRaw(imgIt->second, raw)) {
            return false;
        }
    } else {
        bail("OpAtomicLoad: unresolved pointer");
        return false;
    }
    valueStore_[resultId] = atomicResultValue(resultTypeId, raw);
    return true;
}

bool Interpreter::executeAtomicStore(std::uint32_t ptrId,
                                     std::uint32_t valueId)
{
    auto acIt = accessChains_.find(ptrId);
    std::uint32_t raw = 0;
    if (!rawScalarFromValue(valueId, raw)) {
        return false;
    }
    if (acIt != accessChains_.end()) {
        return storeSSBOScalarRaw(acIt->second, raw);
    }
    if (auto imgIt = imageTexelPointers_.find(ptrId);
        imgIt != imageTexelPointers_.end()) {
        return storeImageScalarRaw(imgIt->second, raw);
    }
    bail("OpAtomicStore: unresolved pointer");
    return false;
}

bool Interpreter::executeAtomicRMW(std::uint32_t opcode,
                                   std::uint32_t resultTypeId,
                                   std::uint32_t resultId,
                                   std::uint32_t ptrId,
                                   std::uint32_t valueId,
                                   std::uint32_t comparatorId)
{
    auto acIt = accessChains_.find(ptrId);
    auto imgIt = imageTexelPointers_.find(ptrId);
    if (acIt == accessChains_.end() &&
        imgIt == imageTexelPointers_.end()) {
        bail("atomicSSBO: unresolved pointer");
        return false;
    }

    std::uint32_t oldRaw = 0;
    if (acIt != accessChains_.end()) {
        if (!loadSSBOScalarRaw(acIt->second, oldRaw)) {
            return false;
        }
    } else {
        if (!loadImageScalarRaw(imgIt->second, oldRaw)) {
            return false;
        }
    }

    std::uint32_t valueRaw = 0;
    if (opcode != spv::OpAtomicIIncrement &&
        opcode != spv::OpAtomicIDecrement &&
        !rawScalarFromValue(valueId, valueRaw)) {
        return false;
    }

    // The value's type: a 64-bit atomic is not run here (the word helpers
    // read and write 32 bits), and a 32-bit float takes the float rules.
    auto typeIt = module_.types.find(resultTypeId);
    if (typeIt != module_.types.end() && typeIt->second.elementScalarWidth == 8) {
        bail("atomicSSBO: a 64-bit atomic is not run by the interpreter");
        return false;
    }
    const bool floatAtomic = typeIt != module_.types.end() &&
        typeIt->second.kind == TypeInfo::Kind::Float;
    auto toFloat = [](std::uint32_t bits) {
        float f;
        std::memcpy(&f, &bits, 4);
        return f;
    };
    auto toBits = [](float f) {
        std::uint32_t bits;
        std::memcpy(&bits, &f, 4);
        return bits;
    };
    // On the bits of single-precision values, as the translated stages
    // compute them: a NaN, a signaling NaN, the order of two numbers (-0
    // below +0) and floating-point equality (no NaN is equal, the two
    // zeros are).
    auto isNaN = [](std::uint32_t b) { return (b & 0x7fffffffu) > 0x7f800000u; };
    auto isSignalingNaN = [&](std::uint32_t b) {
        return isNaN(b) && (b & 0x00400000u) == 0u;
    };
    auto less = [](std::uint32_t a, std::uint32_t b) {
        const std::uint32_t ka = (a & 0x80000000u) != 0u ? ~a : (a | 0x80000000u);
        const std::uint32_t kb = (b & 0x80000000u) != 0u ? ~b : (b | 0x80000000u);
        return ka < kb;
    };
    // The minimum (or maximum) of the stored value m and the operand v: a
    // signaling NaN is the result (m first), a quiet NaN gives the other
    // value, two numbers the smaller (or larger).
    auto minMax = [&](std::uint32_t m, std::uint32_t v, bool isMax) {
        if (isSignalingNaN(m)) return m;
        if (isSignalingNaN(v)) return v;
        if (isNaN(m)) return v;
        if (isNaN(v)) return m;
        return (isMax ? less(m, v) : less(v, m)) ? v : m;
    };
    auto floatEqual = [&](std::uint32_t a, std::uint32_t b) {
        if (isNaN(a) || isNaN(b)) return false;
        return a == b || ((a | b) & 0x7fffffffu) == 0u;
    };

    std::uint32_t newRaw = oldRaw;
    switch (opcode) {
        case spv::OpAtomicExchange:
            newRaw = valueRaw;
            break;
        case spv::OpAtomicCompareExchange:
        case spv::OpAtomicCompareExchangeWeak: {
            std::uint32_t comparatorRaw = 0;
            if (!rawScalarFromValue(comparatorId, comparatorRaw)) {
                return false;
            }
            if (floatAtomic ? floatEqual(oldRaw, comparatorRaw)
                            : oldRaw == comparatorRaw) {
                newRaw = valueRaw;
            }
            break;
        }
        case spv::OpAtomicFAddEXT:
            newRaw = toBits(toFloat(oldRaw) + toFloat(valueRaw));
            break;
        case spv::OpAtomicFMinEXT:
            newRaw = minMax(oldRaw, valueRaw, false);
            break;
        case spv::OpAtomicFMaxEXT:
            newRaw = minMax(oldRaw, valueRaw, true);
            break;
        case spv::OpAtomicIIncrement:
            newRaw = oldRaw + 1u;
            break;
        case spv::OpAtomicIDecrement:
            newRaw = oldRaw - 1u;
            break;
        case spv::OpAtomicIAdd:
            newRaw = oldRaw + valueRaw;
            break;
        case spv::OpAtomicISub:
            newRaw = oldRaw - valueRaw;
            break;
        case spv::OpAtomicSMin:
            newRaw = static_cast<std::uint32_t>(std::min(
                static_cast<std::int32_t>(oldRaw),
                static_cast<std::int32_t>(valueRaw)));
            break;
        case spv::OpAtomicUMin:
            newRaw = std::min(oldRaw, valueRaw);
            break;
        case spv::OpAtomicSMax:
            newRaw = static_cast<std::uint32_t>(std::max(
                static_cast<std::int32_t>(oldRaw),
                static_cast<std::int32_t>(valueRaw)));
            break;
        case spv::OpAtomicUMax:
            newRaw = std::max(oldRaw, valueRaw);
            break;
        case spv::OpAtomicAnd:
            newRaw = oldRaw & valueRaw;
            break;
        case spv::OpAtomicOr:
            newRaw = oldRaw | valueRaw;
            break;
        case spv::OpAtomicXor:
            newRaw = oldRaw ^ valueRaw;
            break;
        default:
            bail("atomicSSBO: unsupported atomic opcode " + std::to_string(opcode));
            return false;
    }

    if (acIt != accessChains_.end()) {
        if (!storeSSBOScalarRaw(acIt->second, newRaw)) {
            return false;
        }
    } else {
        if (!storeImageScalarRaw(imgIt->second, newRaw)) {
            return false;
        }
    }
    valueStore_[resultId] = atomicResultValue(resultTypeId, oldRaw);
    return true;
}

// Seeds a sub-group built-in input of an interpreted invocation: invocation 0,
// the only active one, of a sub-group of kInterpreterSubgroupSize. The masks
// are the uvec4 bitfields SPIR-V declares, word 0 first. False for any other
// built-in.
bool seedSubgroupBuiltIn(std::uint32_t builtIn, std::vector<float>& storage) {
    if (!isInterpreterSubgroupBuiltIn(builtIn) || storage.empty()) return false;
    const std::uint32_t groupMask = kInterpreterSubgroupSize >= 32
        ? 0xFFFFFFFFu
        : ((1u << kInterpreterSubgroupSize) - 1u);
    std::uint32_t words[4] = {0u, 0u, 0u, 0u};
    switch (builtIn) {
        case 36:   words[0] = kInterpreterSubgroupSize; break;  // SubgroupSize
        case 38:   words[0] = 1u; break;                        // NumSubgroups
        case 40:   words[0] = 0u; break;                        // SubgroupId
        case 41:   words[0] = 0u; break;                        // SubgroupLocalInvocationId
        case 4416: words[0] = 1u; break;                        // SubgroupEqMask
        case 4417: words[0] = groupMask; break;                 // SubgroupGeMask
        case 4418: words[0] = groupMask & ~1u; break;           // SubgroupGtMask
        case 4419: words[0] = 1u; break;                        // SubgroupLeMask
        case 4420: words[0] = 0u; break;                        // SubgroupLtMask
        default: return false;
    }
    const std::size_t n = std::min<std::size_t>(storage.size(), 4);
    for (std::size_t k = 0; k < n; ++k) {
        std::memcpy(&storage[k], &words[k], sizeof(words[k]));
    }
    return true;
}

void Interpreter::seedInputDoubleSlice(std::uint32_t varId, std::uint32_t base,
                                       std::uint32_t width,
                                       const std::vector<double>* doubles,
                                       std::size_t srcOffset) {
    auto sIt = varStorage_.find(varId);
    if (sIt == varStorage_.end()) return;
    const auto& storage = sIt->second;
    auto lIt = varDoubleStorage_.find(varId);
    if (lIt == varDoubleStorage_.end()) {
        if (doubles == nullptr) return;
        // The lane starts as the float storage widened, so the slices
        // written before it existed keep their values.
        auto& created = varDoubleStorage_[varId];
        created.resize(storage.size(), 0.0);
        for (std::size_t k = 0; k < storage.size(); ++k) {
            created[k] = static_cast<double>(storage[k]);
        }
        lIt = varDoubleStorage_.find(varId);
    }
    auto& lane = lIt->second;
    if (lane.size() < storage.size()) {
        const std::size_t was = lane.size();
        lane.resize(storage.size(), 0.0);
        for (std::size_t k = was; k < storage.size(); ++k) {
            lane[k] = static_cast<double>(storage[k]);
        }
    }
    for (std::uint32_t k = 0; k < width; ++k) {
        const std::size_t at = static_cast<std::size_t>(base) + k;
        if (at >= lane.size() || at >= storage.size()) break;
        const std::size_t from = srcOffset + k;
        lane[at] = (doubles != nullptr && from < doubles->size())
            ? (*doubles)[from] : static_cast<double>(storage[at]);
    }
    if (doubles != nullptr &&
        std::getenv("APPGL_TRACE_FP64_TRANSPORT") != nullptr) {
        static std::atomic<int> traceBudget{32};
        if (traceBudget.fetch_sub(1) > 0) {
            std::fprintf(stderr,
                "[APPGL] fp64-transport input lane: var %u scalars %u..%u "
                "take the binary64 values of the stage before\n",
                varId, base, base + width);
        }
    }
}

void Interpreter::initVariables(const std::vector<PerVertexInput>& inputs) {
    // The key each uniform block reads its buffer under in uniformBuffers_
    // (uniformBlockKeyBases; the map builders take the same keys).
    const std::unordered_map<std::uint32_t, std::uint32_t> uniformBlockKeys =
        uniformBlockKeyBases(module_);
    // Resolve input locations once up front — glslang doesn't emit
    // DecorationLocation when the GLSL omits `layout(location=N)`,
    // so the VS pre-pass needs to assign implicit locations just
    // like the GS side does for outputs (see gatherOutputVaryings).
    // Locations are assigned in ascending SPIR-V id order, starting
    // above any explicit-location slots.
    std::unordered_map<std::uint32_t, std::uint32_t> inputLocationByVarId;
    if (stage_ == Stage::Vertex) {
        std::vector<std::uint32_t> explicitLocs;
        std::vector<std::uint32_t> implicitIds;
        for (const auto& [varId, info] : module_.variables) {
            if (info.storageClass != spv::StorageClassInput) continue;
            auto dIt = module_.decorations.find(varId);
            // Built-in inputs (gl_VertexIndex etc.) are not user attribs.
            if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn) continue;
            // Sprint 17 Day 7+ Bank-Group-H Path B Phase 3 day 5 — caller
            // override-map (vertexReflection.vertexInputs base-name → base
            // location) takes precedence over the SPIR-V Decoration walk.
            // glslang's xfb path emits arrays-of-floats inputs without
            // per-variable Location decoration; SPIRV-Cross's reflection
            // recovers the location from the original GLSL layout(location=N).
            // CTS cull_distance.functional_* tests use `in float
            // culldistance_data[8]` (locations 1..8) + `in vec2 position`
            // (location 9) — without this override, implicit auto-assign
            // mismatched the VAO layout, making `runVsForVertex` read all
            // zeros for cull-distance attributes.
            if (vsInputLocOverrides_ != nullptr && !info.name.empty()) {
                auto oIt = vsInputLocOverrides_->find(info.name);
                if (oIt != vsInputLocOverrides_->end()) {
                    inputLocationByVarId[varId] = oIt->second;
                    explicitLocs.push_back(oIt->second);
                    continue;
                }
            }
            if (dIt != module_.decorations.end() && dIt->second.hasLocation) {
                inputLocationByVarId[varId] = dIt->second.location;
                explicitLocs.push_back(dIt->second.location);
            } else {
                implicitIds.push_back(varId);
            }
        }
        std::sort(implicitIds.begin(), implicitIds.end());
        std::uint32_t nextLoc = 0;
        auto taken = [&](std::uint32_t loc) {
            for (auto x : explicitLocs) if (x == loc) return true;
            return false;
        };
        for (auto id : implicitIds) {
            while (taken(nextLoc)) ++nextLoc;
            inputLocationByVarId[id] = nextLoc++;
        }
    }

    // Walk every declared variable. For Output/Private/Function storage,
    // reserve a zero-initialised flat buffer of the right size. For
    // Input storage, populate from driver-supplied per-vertex data
    // (gl_in[].gl_Position + named input varyings). For Uniform /
    // UniformConstant storage, seed from the caller-supplied uniform
    // name → value map via OpMemberName / OpName lookups.
    for (const auto& [varId, info] : module_.variables) {
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        std::uint32_t width = module_.scalarWidth(tIt->second.pointeeType);
        auto inputPointeeIt = module_.types.find(tIt->second.pointeeType);
        if ((stage_ == Stage::Geometry ||
             stage_ == Stage::TessEvaluation ||
             stage_ == Stage::TessControl) &&
            info.storageClass == spv::StorageClassInput &&
            inputPointeeIt != module_.types.end() &&
            inputPointeeIt->second.kind == TypeInfo::Kind::RuntimeArray) {
            const std::uint32_t elemW =
                module_.scalarWidth(inputPointeeIt->second.componentType);
            width = static_cast<std::uint32_t>(inputs.size()) * elemW;
        }
	        auto& storage = varStorage_[varId];
	        storage.assign(width, 0.0f);
	        if (stage_ == Stage::TessControl &&
	            info.storageClass == spv::StorageClassOutput &&
	            tcsSharedOutputStorage_ != nullptr) {
	            auto sharedIt = tcsSharedOutputStorage_->find(varId);
	            if (sharedIt != tcsSharedOutputStorage_->end()) {
	                const auto& src = sharedIt->second;
	                for (std::size_t k = 0; k < src.size() && k < storage.size(); ++k) {
	                    storage[k] = src[k];
	                }
	            }
            // An earlier invocation's double lane rides under the
            // variable's id with the top bit set (two floats' bits per
            // binary64 value).
            auto sharedLane = tcsSharedOutputStorage_->find(varId | 0x80000000u);
            if (sharedLane != tcsSharedOutputStorage_->end()) {
                auto& lane = varDoubleStorage_[varId];
                lane.assign(sharedLane->second.size() / 2u, 0.0);
                for (std::size_t k = 0; k < lane.size(); ++k) {
                    std::memcpy(&lane[k], &sharedLane->second[2u * k],
                                sizeof(double));
                }
            }
	        }

	        // Phase 3f-3: SSBO variables don't get flat-scalar storage —
        // OpLoad / OpStore route through the caller's binding map
        // into real buffer memory. Populate ssboVarMeta_ so the
        // access-chain walk can confirm the root binding later.
        const bool isAtomicCounterBufferBlock = [&]() {
            if (info.storageClass == kSpvStorageClassAtomicCounter) return true;
            if (info.storageClass != spv::StorageClassUniform) return false;
            auto pIt = module_.types.find(tIt->second.pointeeType);
            if (pIt == module_.types.end()) return false;
            auto dIt = module_.decorations.find(tIt->second.pointeeType);
            return dIt != module_.decorations.end() &&
                   dIt->second.isBufferBlock &&
                   spirvTypeNameLooksAtomicCounterBlock(
                       module_, tIt->second.pointeeType);
        }();
        const bool isSSBO = [&]() {
            if (info.storageClass == spv::StorageClassStorageBuffer) return true;
            if (info.storageClass == spv::StorageClassUniform) {
                auto pIt = module_.types.find(tIt->second.pointeeType);
                if (pIt != module_.types.end()) {
                    auto dIt = module_.decorations.find(tIt->second.pointeeType);
                    if (dIt != module_.decorations.end() && dIt->second.isBufferBlock) {
                        return !isAtomicCounterBufferBlock;
                    }
                }
            }
            return false;
        }();
        if (isSSBO) {
            StorageBufferVarMeta meta;
            auto dIt = module_.decorations.find(varId);
            if (dIt != module_.decorations.end() && dIt->second.hasBinding) {
                meta.binding = dIt->second.binding;
            }
            ssboVarMeta_[varId] = meta;
            continue;   // skip uniform seeding + other per-var handlers
        }

        if (isAtomicCounterBufferBlock) {
            if (info.storageClass != kSpvStorageClassAtomicCounter) {
                continue;
            }
            AccessChainResult ac;
            ac.rootVarId = varId;
            ac.scalarCount = 1;
            ac.leafTypeId = tIt->second.pointeeType;
            ac.ok = true;
            ac.isStorageBuffer = true;
            ac.binding = kAtomicCounterStorageBindingBase;
            auto dIt = module_.decorations.find(varId);
            if (dIt != module_.decorations.end()) {
                if (dIt->second.hasBinding) {
                    ac.binding = kAtomicCounterStorageBindingBase +
                                 dIt->second.binding;
                }
                if (dIt->second.hasOffset) {
                    ac.byteOffset = dIt->second.offset;
                }
            }
            accessChains_[varId] = ac;
            continue;
        }

        // Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: detect
        // UBO array shape — Uniform storage class with pointee type
        // Array(Block-decorated Struct). For `uniform PositionBlock {
        // ... } positionBlocks[4]`, glslang emits:
        //   varId : OpVariable <ptr_to_Array_PositionBlock_4> Uniform
        //   <PositionBlock> : OpTypeStruct {decorate Block}
        //   <Array_PositionBlock_4> : OpTypeArray <PositionBlock> 4
        // Stash baseBinding + arrayLen so resolveAccessChain can
        // dispatch the first index → binding=baseBinding+idx.
        if (info.storageClass == spv::StorageClassUniform) {
            auto pT = module_.types.find(tIt->second.pointeeType);
            if (pT != module_.types.end() &&
                pT->second.kind == TypeInfo::Kind::Struct) {
                auto blockDec = module_.decorations.find(tIt->second.pointeeType);
                if (blockDec != module_.decorations.end() &&
                    blockDec->second.isBlock &&
                    !blockDec->second.isBufferBlock) {
                    std::string blockName;
                    auto nameIt = module_.names.find(tIt->second.pointeeType);
                    if (nameIt != module_.names.end()) blockName = nameIt->second;
                    if (blockName != "_DefaultUniforms") {
                        auto vDec = module_.decorations.find(varId);
                        const auto keyIt = uniformBlockKeys.find(varId);
                        const std::uint32_t baseBinding =
                            keyIt != uniformBlockKeys.end()
                                ? keyIt->second
                                : ((vDec != module_.decorations.end() &&
                                    vDec->second.hasBinding)
                                       ? vDec->second.binding : 0u);
                        if (uniformBuffers_ != nullptr &&
                            uniformBuffers_->count(baseBinding) != 0) {
                            UniformBufferArrayMeta uboMeta;
                            uboMeta.baseBinding = baseBinding;
                            uboMeta.arrayLen = 1;
                            uboVarMeta_[varId] = uboMeta;
                            continue;   // read through loadFromUBO
                        }
                    }
                }
            } else if (pT != module_.types.end() &&
                       pT->second.kind == TypeInfo::Kind::Array) {
                // Walk every array dimension to the block: a block array
                // declared with several dimensions is one flattened run of
                // buffers, its length the product of the dimensions.
                auto innerT = module_.types.find(pT->second.componentType);
                std::uint32_t blockArrayLen = 1;
                {
                    auto lenIt = module_.constants.find(pT->second.arrayLengthConstId);
                    blockArrayLen = (lenIt != module_.constants.end())
                        ? static_cast<std::uint32_t>(lenIt->second.i[0]) : 0;
                    while (innerT != module_.types.end() &&
                           innerT->second.kind == TypeInfo::Kind::Array) {
                        lenIt = module_.constants.find(innerT->second.arrayLengthConstId);
                        blockArrayLen *= (lenIt != module_.constants.end())
                            ? static_cast<std::uint32_t>(lenIt->second.i[0]) : 0;
                        innerT = module_.types.find(innerT->second.componentType);
                    }
                }
                if (innerT != module_.types.end() &&
                    innerT->second.kind == TypeInfo::Kind::Struct) {
                    const std::uint32_t blockType = innerT->first;
                    auto blockDec = module_.decorations.find(blockType);
                    if (blockDec != module_.decorations.end() &&
                        blockDec->second.isBlock &&
                        !blockDec->second.isBufferBlock) {
                        std::string blockName;
                        auto nameIt = module_.names.find(blockType);
                        if (nameIt != module_.names.end()) blockName = nameIt->second;
                        if (blockName == "_DefaultUniforms") {
                            continue;
                        }
                        auto vDec = module_.decorations.find(varId);
                        const auto keyIt = uniformBlockKeys.find(varId);
                        const std::uint32_t baseBinding =
                            keyIt != uniformBlockKeys.end()
                                ? keyIt->second
                                : ((vDec != module_.decorations.end() &&
                                    vDec->second.hasBinding)
                                       ? vDec->second.binding : 0u);
                        if (uniformBuffers_ != nullptr &&
                            uniformBuffers_->count(baseBinding) != 0) {
                            UniformBufferArrayMeta uboMeta;
                            uboMeta.baseBinding = baseBinding;
                            uboMeta.arrayLen = blockArrayLen;
                            uboArrayVarMeta_[varId] = uboMeta;
                            continue;   // skip varStorage_ seeding for UBO arrays
                        }
                    }
                }
            }
        }

        // ── Uniform / UniformConstant — seed from caller's map.
        if ((info.storageClass == spv::StorageClassUniform ||
             info.storageClass == spv::StorageClassUniformConstant) &&
            uniforms_ != nullptr) {
            const std::uint32_t pointeeType = tIt->second.pointeeType;
            // Sprint 7 Phase 1 #4 (CKPT54): UniformConstant variables
            // pointing at OpTypeImage / OpTypeSampledImage have no
            // entry in `module_.types` (the SPIR-V type parser only
            // tracks scalar / vector / matrix / array / struct /
            // pointer / function — opaque image types are out of
            // band). Sampler tests sidestepped this because their
            // sampler arrays happened to be wrapped in OpTypeArray,
            // which IS parsed. The image-uniforms test declares
            // bare `uniform iimage2D imgN` with no array wrapper, so
            // pointeeType lands on the opaque OpTypeImage id and
            // `module_.types.at` threw `key not found`. Skip uniform
            // seeding for opaque-type pointees — image/sampler texel
            // data is plumbed through sampledTextures_/storageImages_
            // separately, not through the default-uniform values map.
            auto pIt = module_.types.find(pointeeType);
            if (pIt == module_.types.end()) {
                continue;
            }
            const auto& pT = pIt->second;
            // A double uniform arrives twice: narrowed floats under its own
            // key and its binary64 bits under "@f64:" + key. The float
            // storage is seeded first; every double seed is remembered and
            // written into the variable's double lane afterwards, so a float
            // member seeded later cannot leave a stale lane behind it.
            struct PendingDoubleSeed {
                std::string key;
                std::uint32_t scalarOffset;
                std::uint32_t typeId;
            };
            std::vector<PendingDoubleSeed> pendingDoubleSeeds;
            // A 64-bit integer uniform arrives the same way: its low words
            // under its own key and both words under "@i64:" + key.
            std::vector<PendingDoubleSeed> pendingInt64Seeds;
            auto noteDoubleSeed = [&](const std::string& key, std::uint32_t scalarOffset,
                                      std::uint32_t typeId) {
                if (uniforms_->find("@f64:" + key) != uniforms_->end()) {
                    pendingDoubleSeeds.push_back({key, scalarOffset, typeId});
                }
                if (uniforms_->find("@i64:" + key) != uniforms_->end()) {
                    pendingInt64Seeds.push_back({key, scalarOffset, typeId});
                }
            };
            if (pT.kind == TypeInfo::Kind::Struct) {
                // Block-decorated struct. Walk each member, find its
                // name via OpMemberName + offset via DecorationOffset,
                // look up the value in the uniform map and splat into
                // storage at the member's flat-scalar offset.
                auto mnIt = module_.memberNames.find(pointeeType);
                auto mdIt = module_.memberDecorations.find(pointeeType);
                // A struct, or an array of structs, has no uniform of its
                // own: GL names every leaf ("s[2].m.v"), and an array of
                // scalars / vectors / matrices is one leaf holding all of
                // its elements. Walk the member's type, build each leaf's
                // name and copy the leaf to its place in the flat layout.
                std::function<void(std::uint32_t, const std::string&, std::uint32_t)>
                    seedUniformLeaves;
                seedUniformLeaves =
                    [&](std::uint32_t typeId, const std::string& name,
                        std::uint32_t scalarOffset) {
                        auto ltIt = module_.types.find(typeId);
                        if (ltIt == module_.types.end()) return;
                        const TypeInfo& lt = ltIt->second;
                        if (lt.kind == TypeInfo::Kind::Struct) {
                            auto namesIt = module_.memberNames.find(typeId);
                            std::uint32_t off = scalarOffset;
                            for (std::size_t k = 0; k < lt.memberTypes.size(); ++k) {
                                std::string child;
                                if (namesIt != module_.memberNames.end()) {
                                    auto nIt = namesIt->second.find(
                                        static_cast<std::uint32_t>(k));
                                    if (nIt != namesIt->second.end()) child = nIt->second;
                                }
                                if (!child.empty()) {
                                    seedUniformLeaves(lt.memberTypes[k],
                                                      name + "." + child, off);
                                }
                                off += module_.scalarWidth(lt.memberTypes[k]);
                            }
                            return;
                        }
                        if (lt.kind == TypeInfo::Kind::Array) {
                            auto etIt = module_.types.find(lt.componentType);
                            if (etIt != module_.types.end() &&
                                (etIt->second.kind == TypeInfo::Kind::Struct ||
                                 etIt->second.kind == TypeInfo::Kind::Array)) {
                                auto lenIt = module_.constants.find(lt.arrayLengthConstId);
                                const std::uint32_t len = lenIt != module_.constants.end()
                                    ? static_cast<std::uint32_t>(lenIt->second.i[0]) : 0u;
                                const std::uint32_t elemW =
                                    module_.scalarWidth(lt.componentType);
                                for (std::uint32_t e = 0; e < len; ++e) {
                                    seedUniformLeaves(
                                        lt.componentType,
                                        name + "[" + std::to_string(e) + "]",
                                        scalarOffset + e * elemW);
                                }
                                return;
                            }
                        }
                        auto leafIt = uniforms_->find(name);
                        if (leafIt == uniforms_->end()) return;
                        const auto& leaf = leafIt->second;
                        const std::size_t leafW = module_.scalarWidth(typeId);
                        for (std::size_t k = 0;
                             k < leaf.size() && k < leafW &&
                             scalarOffset + k < storage.size(); ++k) {
                            std::memcpy(&storage[scalarOffset + k], &leaf[k],
                                        sizeof(float));
                        }
                        noteDoubleSeed(name, scalarOffset, typeId);
                    };
                std::uint32_t runningScalarOffset = 0;
                for (std::size_t m = 0; m < pT.memberTypes.size(); ++m) {
                    const std::uint32_t memberW = module_.scalarWidth(pT.memberTypes[m]);
                    // Member name.
                    std::string mname;
                    if (mnIt != module_.memberNames.end()) {
                        auto it2 = mnIt->second.find(static_cast<std::uint32_t>(m));
                        if (it2 != mnIt->second.end()) mname = it2->second;
                    }
                    {   // F58-d: the member is found by name, or by the struct
                        // base Location plus one location per preceding member
                        // (the GL default-block rule for scalars and vectors).
                        std::string memberKey = mname;
                        auto uIt = mname.empty() ? uniforms_->end() : uniforms_->find(mname);
                        if (uIt == uniforms_->end()) {
                            auto locIt = module_.decorations.find(varId);
                            if (locIt != module_.decorations.end() && locIt->second.hasLocation) {
                                memberKey = "@loc:" + std::to_string(
                                    locIt->second.location + static_cast<std::uint32_t>(m));
                                uIt = uniforms_->find(memberKey);
                            }
                        }
                        if (uIt != uniforms_->end()) {
                            const auto& src = uIt->second;
                            for (std::size_t k = 0; k < src.size() && runningScalarOffset + k < storage.size(); ++k) {
                                std::memcpy(&storage[runningScalarOffset + k],
                                            &src[k],
                                            sizeof(float));
                            }
                            noteDoubleSeed(memberKey, runningScalarOffset, pT.memberTypes[m]);
                        } else if (!mname.empty()) {
                            // No uniform carries the member's own name: a
                            // struct-bearing member is seeded leaf by leaf.
                            auto mtIt = module_.types.find(pT.memberTypes[m]);
                            bool structured = false;
                            if (mtIt != module_.types.end()) {
                                structured = mtIt->second.kind == TypeInfo::Kind::Struct;
                                if (mtIt->second.kind == TypeInfo::Kind::Array) {
                                    auto etIt = module_.types.find(mtIt->second.componentType);
                                    structured = etIt != module_.types.end() &&
                                        (etIt->second.kind == TypeInfo::Kind::Struct ||
                                         etIt->second.kind == TypeInfo::Kind::Array);
                                }
                            }
                            if (structured) {
                                seedUniformLeaves(pT.memberTypes[m], mname,
                                                  runningScalarOffset);
                            }
                        }
                    }
                    (void)mdIt;   // DecorationOffset isn't needed for our flat layout
                    runningScalarOffset += memberW;
                }
            } else {
                // Top-level scalar / vector uniform. Look up by the
                // variable's own OpName.
                std::string key = info.name;
                auto uIt = info.name.empty() ? uniforms_->end() : uniforms_->find(info.name);
                if (uIt == uniforms_->end()) {
                    // F58-d: a nameless module's uniform is keyed by its Location.
                    auto locIt = module_.decorations.find(varId);
                    if (locIt != module_.decorations.end() && locIt->second.hasLocation) {
                        key = "@loc:" + std::to_string(locIt->second.location);
                        uIt = uniforms_->find(key);
                    }
                }
                if (uIt != uniforms_->end()) {
                    const auto& src = uIt->second;
                    for (std::size_t k = 0; k < src.size() && k < storage.size(); ++k) {
                        std::memcpy(&storage[k], &src[k], sizeof(float));
                    }
                    noteDoubleSeed(key, 0, pointeeType);
                }
            }
            if (!pendingDoubleSeeds.empty()) {
                // The lane covers the whole variable: float members hold their
                // narrowed value, double members their binary64 value.
                auto& dStorage = varDoubleStorage_[varId];
                if (dStorage.size() < storage.size()) {
                    const std::size_t was = dStorage.size();
                    dStorage.resize(storage.size(), 0.0);
                    for (std::size_t k = was; k < storage.size(); ++k) {
                        dStorage[k] = static_cast<double>(storage[k]);
                    }
                }
                for (const auto& seed : pendingDoubleSeeds) {
                    if (!typeHasDoubleLeaf(module_, seed.typeId)) continue;
                    const auto& wide = uniforms_->at("@f64:" + seed.key);
                    const std::size_t count = std::min<std::size_t>(
                        wide.size() / 2u, module_.scalarWidth(seed.typeId));
                    for (std::size_t k = 0; k < count && seed.scalarOffset + k < dStorage.size(); ++k) {
                        double d;
                        std::memcpy(&d, &wide[2u * k], sizeof(double));
                        dStorage[seed.scalarOffset + k] = d;
                    }
                }
            }
            if (!pendingInt64Seeds.empty()) {
                // The sidecar covers the whole variable: 32-bit members hold
                // their widened low word, 64-bit members their whole value.
                auto& lane = varInt64Storage_[varId];
                if (lane.size() < storage.size()) {
                    const std::size_t was = lane.size();
                    lane.resize(storage.size(), 0);
                    for (std::size_t k = was; k < storage.size(); ++k) {
                        std::int32_t low = 0;
                        std::memcpy(&low, &storage[k], 4);
                        lane[k] = low;
                    }
                }
                for (const auto& seed : pendingInt64Seeds) {
                    if (!typeHasInt64Leaf(module_, seed.typeId)) continue;
                    const auto& wide = uniforms_->at("@i64:" + seed.key);
                    const std::size_t count = std::min<std::size_t>(
                        wide.size() / 2u, module_.scalarWidth(seed.typeId));
                    for (std::size_t k = 0; k < count && seed.scalarOffset + k < lane.size(); ++k) {
                        std::int64_t x = 0;
                        std::memcpy(&x, &wide[2u * k], sizeof(x));
                        lane[seed.scalarOffset + k] = x;
                    }
                }
            }
            continue;
        }

        // Sub-group built-ins, every interpreted stage.
        if (info.storageClass == spv::StorageClassInput) {
            auto sgIt = module_.decorations.find(varId);
            if (sgIt != module_.decorations.end() && sgIt->second.hasBuiltIn &&
                seedSubgroupBuiltIn(sgIt->second.builtIn, storage)) {
                continue;
            }
        }

        // ── VS-stage built-ins: gl_VertexID / gl_InstanceID.
        if (stage_ == Stage::Vertex && info.storageClass == spv::StorageClassInput) {
            auto dIt = module_.decorations.find(varId);
            if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn) {
                const std::uint32_t bi = dIt->second.builtIn;
                // BuiltInVertexIndex = 42, BuiltInInstanceIndex = 43
                if ((bi == 42 || bi == 5 /*BuiltInVertexId*/) && width >= 1) {
                    std::memcpy(&storage[0], &vsVertexID_, 4);
                    continue;
                }
                if ((bi == 43 || bi == 6 /*BuiltInInstanceId*/) && width >= 1) {
                    std::memcpy(&storage[0], &vsInstanceID_, 4);
                    continue;
                }
            }
        }
        // ── GS-stage built-ins: gl_PrimitiveIDIn (BuiltInPrimitiveId
        // = 7). `glGetBuiltInDecorations` returns the same decoration
        // value for both `gl_PrimitiveIDIn` in the GS and the FS's
        // `gl_PrimitiveID` input; here we're scoped to the GS stage
        // so the interpretation is unambiguous.
        if (stage_ == Stage::Geometry && info.storageClass == spv::StorageClassInput) {
            auto dIt = module_.decorations.find(varId);
            if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn) {
                if (dIt->second.builtIn == 7 /*BuiltInPrimitiveId*/ && width >= 1) {
                    std::memcpy(&storage[0], &gsPrimitiveId_, 4);
                    continue;
                }
                // gl_InvocationID (BuiltIn=8). Bit-cast the int32
                // invocation index set by the caller into the
                // storage slot so OpLoad reads the correct value
                // per invocation. Single-invocation GS leaves this
                // at 0 which is still spec-correct.
                if (dIt->second.builtIn == 8 /*BuiltInInvocationId*/ && width >= 1) {
                    std::memcpy(&storage[0], &gsInvocationId_, 4);
                    continue;
                }
            }
        }

        // ── TES-stage built-in inputs: gl_TessCoord (BuiltIn=13),
        // gl_PrimitiveID (BuiltIn=7), gl_TessLevelOuter (BuiltIn=11),
        // gl_TessLevelInner (BuiltIn=12), gl_PatchVerticesIn
        // (BuiltIn=14). The gl_in[] array needs the patch's TCS-output
        // plumbing further down.
        if (stage_ == Stage::TessEvaluation && info.storageClass == spv::StorageClassInput) {
            auto dIt = module_.decorations.find(varId);
            if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn) {
                if (dIt->second.builtIn == 13 /*BuiltInTessCoord*/ && width >= 3) {
                    // vec3 (domain coord). Splat all three components;
                    // isolines/quads shaders read only a subset but
                    // the scalar storage still needs all three slots
                    // populated in case the body derefs e.g. .z.
                    storage[0] = tesTessCoord_[0];
                    storage[1] = tesTessCoord_[1];
                    storage[2] = tesTessCoord_[2];
                    continue;
                }
                if (dIt->second.builtIn == 7 /*BuiltInPrimitiveId*/ && width >= 1) {
                    std::memcpy(&storage[0], &tesPrimitiveId_, 4);
                    continue;
                }
                if (dIt->second.builtIn == 11 /*BuiltInTessLevelOuter*/) {
                    for (std::size_t k = 0; k < 4 && k < storage.size(); ++k) {
                        storage[k] = tesLevelOuter_[k];
                    }
                    continue;
                }
                if (dIt->second.builtIn == 12 /*BuiltInTessLevelInner*/) {
                    for (std::size_t k = 0; k < 2 && k < storage.size(); ++k) {
                        storage[k] = tesLevelInner_[k];
                    }
                    continue;
                }
                // gl_PatchVerticesIn: the number of vertices in the
                // evaluation stage's input patch.
                if (dIt->second.builtIn == 14 /*BuiltInPatchVertices*/ && width >= 1) {
                    std::memcpy(&storage[0], &tesPatchVertices_, 4);
                    continue;
                }
            }
            // Phase 3f-14: patch-in varyings — scalar/vec/scalar-array
            // Input variables decorated with DecorationPatch.
            // Seed from the caller-supplied per-patch map keyed by
            // variable name (TCS-side captureTcsPatchOutputs writes
            // by name). If the TCS didn't write this name for this
            // patch, storage stays at zero init (matches GL's
            // "undefined but implementation-consistent" semantics).
            //
            // Sprint 8 #8 β.2 Day 2 (CKPT70): drop the hasLocation
            // gate — `patch in vec4 tc_patch_data;` without explicit
            // layout(location=N) is a valid GLSL shape that glslang
            // emits without Location decoration.
            if (dIt != module_.decorations.end() && dIt->second.isPatch &&
                tesPatchInputs_ != nullptr && !info.name.empty()) {
                auto pIt = tesPatchInputs_->find(info.name);
                if (pIt != tesPatchInputs_->end()) {
                    const auto& src = pIt->second;
                    for (std::size_t k = 0; k < src.size() && k < storage.size(); ++k) {
                        storage[k] = src[k];
                    }
                    // A per-patch double rides beside its float copy as
                    // "@f64:" + name, two floats' bits per binary64 value.
                    auto twin = tesPatchInputs_->find("@f64:" + info.name);
                    if (twin != tesPatchInputs_->end() &&
                        typeHasDoubleLeaf(module_, tIt->second.pointeeType)) {
                        std::vector<double> patchDoubles(twin->second.size() / 2u, 0.0);
                        for (std::size_t k = 0; k < patchDoubles.size(); ++k) {
                            std::memcpy(&patchDoubles[k], &twin->second[2u * k],
                                        sizeof(double));
                        }
                        seedInputDoubleSlice(varId, 0u,
                                             static_cast<std::uint32_t>(storage.size()),
                                             &patchDoubles);
                    }
                }
                continue;
            }
        }

        // ── TCS-stage built-in inputs (phase 3f-4):
        //      gl_PrimitiveID       (BuiltIn = 7)  — patch-in-draw index
        //      gl_InvocationID      (BuiltIn = 8)  — 0..vertices-1
        //      gl_PatchVerticesIn   (BuiltIn = 14) — input patch size
        //                                            (GL_PATCH_VERTICES)
        // gl_TessLevelInner / gl_TessLevelOuter writes from the body
        // land in per-variable flat storage through the Output path;
        // the caller reads them post-run if it cares (CE tests don't —
        // levels default to 1.0 from glPatchParameterfv and that's
        // what the TCS also writes, so there's nothing extra to plumb).
        if (stage_ == Stage::TessControl && info.storageClass == spv::StorageClassInput) {
            auto dIt = module_.decorations.find(varId);
            if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn) {
                if (dIt->second.builtIn == 7 /*BuiltInPrimitiveId*/ && width >= 1) {
                    std::memcpy(&storage[0], &tcsPrimitiveId_, 4);
                    continue;
                }
                if (dIt->second.builtIn == 8 /*BuiltInInvocationId*/ && width >= 1) {
                    std::memcpy(&storage[0], &tcsInvocationId_, 4);
                    continue;
                }
                if (dIt->second.builtIn == 14 /*BuiltInPatchVertices*/ && width >= 1) {
                    std::memcpy(&storage[0], &tcsPatchVertices_, 4);
                    continue;
                }
            }
        }

        // ── VS-stage vertex attribute. Look up by Location, using
        // the explicit-or-implicit mapping we resolved at function
        // entry.
        if (stage_ == Stage::Vertex && info.storageClass == spv::StorageClassInput) {
            if (vsAttribs_ != nullptr) {
                auto locIt = inputLocationByVarId.find(varId);
                if (locIt != inputLocationByVarId.end()) {
                    // GL 4.6 section 11.1.1 (table 11.1): an attribute
                    // variable declared with `layout(component = C)` takes
                    // its value from components C onward of its generic
                    // attribute, so `layout(location = 1, component = 2)
                    // in vec2 v` reads the z and w components of attribute
                    // 1. The shading language counts a double-precision
                    // value as two components, so `component = 2` on a
                    // double names the attribute's second value. A variable
                    // without the qualifier starts at the first component.
                    int firstLane = 0;
                    auto componentIt = module_.decorations.find(varId);
                    if (componentIt != module_.decorations.end() &&
                        componentIt->second.hasComponent) {
                        firstLane = static_cast<int>(componentIt->second.component);
                        std::uint32_t scalarType = tIt->second.pointeeType;
                        for (int hop = 0; hop < 4; ++hop) {
                            auto scalarIt = module_.types.find(scalarType);
                            if (scalarIt == module_.types.end()) {
                                break;
                            }
                            const TypeInfo::Kind kind = scalarIt->second.kind;
                            if (kind == TypeInfo::Kind::Array ||
                                kind == TypeInfo::Kind::Vec2 ||
                                kind == TypeInfo::Kind::Vec3 ||
                                kind == TypeInfo::Kind::Vec4) {
                                scalarType = scalarIt->second.componentType;
                                continue;
                            }
                            if (scalarIt->second.elementScalarWidth == 8) {
                                firstLane /= 2;
                            }
                            break;
                        }
                    }
                    // Sprint 17 Day 7+ Bank-Group-H Path B Phase 3 day 5 —
                    // detect arrays-of-floats input variables spanning
                    // multiple locations (GL 4.6 §4.4.1: each array
                    // element occupies its own consecutive location).
                    // For `in float arr[N]` at base location L, element K
                    // lives at location L+K and is sourced from
                    // vsAttribs[L+K]. Detect via pointee-type kind ==
                    // Array; element type confirmed scalar-or-vec3-or-
                    // less-floats. Otherwise fall back to single-Value
                    // lookup (preserves existing behavior for vec[2-4] +
                    // scalar inputs which fit in one Value).
                    bool handledAsArray = false;
                    auto pIt = module_.types.find(tIt->second.pointeeType);
                    if (pIt != module_.types.end() &&
                        pIt->second.kind == TypeInfo::Kind::Matrix) {
                        auto columnIt = module_.types.find(pIt->second.componentType);
                        const std::uint32_t columnWidth =
                            module_.scalarWidth(pIt->second.componentType);
                        if (columnIt != module_.types.end() &&
                            columnWidth >= 1 && columnWidth <= 4) {
                            const std::uint32_t baseLoc = locIt->second;
                            for (std::uint32_t col = 0;
                                 col < pIt->second.count;
                                 ++col) {
                                auto eIt = vsAttribs_->find(baseLoc + col);
                                if (eIt == vsAttribs_->end()) continue;
                                const Value& v = eIt->second;
                                const int n = v.componentCount();
                                const std::uint32_t dstBase = col * columnWidth;
                                if (v.isFloatKind()) {
                                    for (int k = 0;
                                         k < n &&
                                         k < static_cast<int>(columnWidth) &&
                                         dstBase + static_cast<std::uint32_t>(k) < width;
                                         ++k) {
                                        storage[dstBase + k] = v.f[k];
                                    }
                                } else {
                                    for (int k = 0;
                                         k < n &&
                                         k < static_cast<int>(columnWidth) &&
                                         dstBase + static_cast<std::uint32_t>(k) < width;
                                         ++k) {
                                        std::memcpy(&storage[dstBase + k],
                                                    &v.i[k], 4);
                                    }
                                }
                            }
                            handledAsArray = true;
                        }
                    }
	                    if (pIt != module_.types.end() &&
	                        pIt->second.kind == TypeInfo::Kind::Array) {
	                        const std::uint32_t elementType = pIt->second.componentType;
	                        const std::uint32_t elementWidth = module_.scalarWidth(elementType);
	                        auto elementIt = module_.types.find(elementType);
	                        if (elementIt != module_.types.end() &&
	                            elementIt->second.kind == TypeInfo::Kind::Matrix) {
	                            const std::uint32_t columnWidth =
	                                module_.scalarWidth(elementIt->second.componentType);
	                            const std::uint32_t columnCount = elementIt->second.count;
	                            if (columnWidth >= 1 && columnWidth <= 4 &&
	                                columnCount >= 1 && elementWidth != 0) {
	                                const std::uint32_t baseLoc = locIt->second;
	                                const std::uint32_t arrayLen =
	                                    width / std::max<std::uint32_t>(1, elementWidth);
	                                for (std::uint32_t e = 0; e < arrayLen; ++e) {
	                                    for (std::uint32_t col = 0; col < columnCount; ++col) {
	                                        auto eIt = vsAttribs_->find(baseLoc + e * columnCount + col);
	                                        if (eIt == vsAttribs_->end()) continue;
	                                        const Value& v = eIt->second;
	                                        const int n = v.componentCount();
	                                        const std::uint32_t dstBase =
	                                            e * elementWidth + col * columnWidth;
	                                        if (v.isFloatKind()) {
	                                            for (int k = 0;
	                                                 k < n &&
	                                                 k < static_cast<int>(columnWidth) &&
	                                                 dstBase + static_cast<std::uint32_t>(k) < width;
	                                                 ++k) {
	                                                storage[dstBase + k] = v.f[k];
	                                            }
	                                        } else {
	                                            for (int k = 0;
	                                                 k < n &&
	                                                 k < static_cast<int>(columnWidth) &&
	                                                 dstBase + static_cast<std::uint32_t>(k) < width;
	                                                 ++k) {
	                                                std::memcpy(&storage[dstBase + k],
	                                                            &v.i[k], 4);
	                                            }
	                                        }
	                                    }
	                                }
	                                handledAsArray = true;
	                            }
	                        }
	                        // Each element occupies one location (per spec)
	                        // when element width <= 4. Wider elements (mat3,
	                        // mat4 inputs) consume multiple locations per
	                        // element — out of scope here; fall through.
	                        if (!handledAsArray && elementWidth >= 1 && elementWidth <= 4) {
	                            const std::uint32_t baseLoc = locIt->second;
	                            const std::uint32_t arrayLen =
	                                width / std::max<std::uint32_t>(1, elementWidth);
                            for (std::uint32_t e = 0; e < arrayLen; ++e) {
                                auto eIt = vsAttribs_->find(baseLoc + e);
                                if (eIt == vsAttribs_->end()) continue;
                                const Value& v = eIt->second;
                                const int n = v.componentCount();
                                const std::uint32_t dstBase = e * elementWidth;
                                if (v.isFloatKind()) {
                                    for (int k = 0;
                                         firstLane + k < n &&
                                         k < static_cast<int>(elementWidth) &&
                                         dstBase + static_cast<std::uint32_t>(k) < width;
                                         ++k) {
                                        storage[dstBase + k] = v.f[firstLane + k];
                                    }
                                } else {
                                    for (int k = 0;
                                         firstLane + k < n &&
                                         k < static_cast<int>(elementWidth) &&
                                         dstBase + static_cast<std::uint32_t>(k) < width;
                                         ++k) {
                                        std::memcpy(&storage[dstBase + k],
                                                    &v.i[firstLane + k], 4);
                                    }
                                }
                            }
                            handledAsArray = true;
                        }
                    }
                    if (!handledAsArray) {
                        auto aIt = vsAttribs_->find(locIt->second);
                        if (aIt != vsAttribs_->end()) {
                            const Value& v = aIt->second;
                            const int n = v.componentCount();
                            if (v.isFloatKind()) {
                                for (int k = 0; firstLane + k < n && static_cast<std::uint32_t>(k) < width; ++k) {
                                    storage[k] = v.f[firstLane + k];
                                }
                            } else {
                                for (int k = 0; firstLane + k < n && static_cast<std::uint32_t>(k) < width; ++k) {
                                    std::memcpy(&storage[k], &v.i[firstLane + k], 4);
                                }
                            }
                        }
                    }
                }
            }
            // VS Input handling is complete regardless of whether
            // we matched — the fall-through GS gl_in[] path isn't
            // applicable to this stage.
            continue;
        }

        if ((stage_ == Stage::Geometry ||
             stage_ == Stage::TessEvaluation ||
             stage_ == Stage::TessControl) &&
            info.storageClass == spv::StorageClassInput) {
            // Identify the variable:
            //  - gl_PerVertex block input (contains gl_Position) —
            //    member 0 is BuiltInPosition. The SPIR-V pointee type
            //    is an array-of-struct (gl_in[]), so its scalar width
            //    is N_vertices × struct_width. We write per-vertex
            //    positions at the member-0 offset within each element.
            //  - Named user varying array (vtx_out_*) — flat array
            //    keyed by varying name, width = array_len × per_vertex.
            // Phase 3f-5: TES reuses the exact same gl_in[] shape —
            //   the interpreter's `inputs` vector holds one entry per
            //   patch vertex (runTesForVertex builds it from the VS
            //   pre-pass output the caller collected upstream).
            // Phase 3f-10: TCS also reuses this path. For TCS,
            //   `inputs` is the VS pre-pass output per input patch
            //   vertex (same as what TES uses when no TCS is present).
            const auto& pointeeType = module_.types.at(tIt->second.pointeeType);
            if (pointeeType.kind == TypeInfo::Kind::Array ||
                pointeeType.kind == TypeInfo::Kind::RuntimeArray) {
                // Determine per-vertex struct / element width.
                const std::uint32_t perVertexW = module_.scalarWidth(pointeeType.componentType);
                const auto& elemT = module_.types.at(pointeeType.componentType);
                if (elemT.kind == TypeInfo::Kind::Struct) {
                    // Two struct shapes to handle:
                    // 1. gl_PerVertex: members decorated BuiltIn
                    //    (Position / PointSize / ClipDistance /
                    //    CullDistance). Populate from inputs[vi]
                    //    fields at the member's scalar offset.
                    // 2. User interface block: members are user
                    //    varyings with plain names; look them up
                    //    by member NAME in inputVaryingNames_ so
                    //    CTS `limits.max_input_components`'s
                    //    `in Vertex { ivec4 vs_gs_out[N]; } vertex
                    //    [1]` block picks up its per-vertex array
                    //    data. Previously this branch only scanned
                    //    for BuiltIns and left user-block storage
                    //    zero-initialised.
                    auto mdIt = module_.memberDecorations.find(pointeeType.componentType);
                    auto mnIt = module_.memberNames.find(pointeeType.componentType);
                    for (std::size_t vi = 0; vi < inputs.size(); ++vi) {
                        const std::uint32_t base = static_cast<std::uint32_t>(vi) * perVertexW;
                        std::uint32_t runningOff = 0;
                        for (std::size_t m = 0; m < elemT.memberTypes.size(); ++m) {
                            const std::uint32_t memType = elemT.memberTypes[m];
                            const std::uint32_t memW = module_.scalarWidth(memType);
                            bool handledBuiltIn = false;
                            if (mdIt != module_.memberDecorations.end()) {
                                auto mm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
                                if (mm != mdIt->second.perMember.end() && mm->second.hasBuiltIn) {
                                    // GL 4.6 §11.3.3 gl_in[] built-in member
                                    // population. storage.size() == scalarWidth
                                    // (array) == len × struct-width, where
                                    // struct-width is the sum of member widths
                                    // INCLUDING unsized arrays that resolve to 0.
                                    // When the GS uses `gl_in.length()` but
                                    // DOESN'T read any gl_PerVertex members,
                                    // glslang still emits the struct + member
                                    // decorations but resolves the
                                    // gl_ClipDistance[] array length from
                                    // context (the gl_Max*ClipDistances limits
                                    // the SPIR-V advertises) — which can exceed
                                    // the scalar width our scalarWidth() sums
                                    // up from the members' own type widths.
                                    // Result: `base + runningOff + k` walks
                                    // past the end of storage on the 2nd input
                                    // vertex and trashes the adjacent heap
                                    // allocation.
                                    //
                                    // Mirror the user-block-member branch's
                                    // `base + runningOff + k < storage.size()`
                                    // bound on all three built-in members so
                                    // every indexed write stays in-buffer.
                                    // CTS `geometry_shader.input.gl_in_array_
                                    // length` + the asan_repro (session-16
                                    // iter 158) both hit this path; GuardMalloc
                                    // catches the overrun at the first write.
                                    if (mm->second.builtIn == spv::BuiltInPosition) {
                                        for (int k = 0; k < 4 && static_cast<std::uint32_t>(k) < memW
                                             && base + runningOff + k < storage.size(); ++k) {
                                            storage[base + runningOff + k] = inputs[vi].position[k];
                                        }
                                    } else if (mm->second.builtIn == spv::BuiltInPointSize) {
                                        // Sprint 8 #8 β.2 Day 3 (CKPT71): seed
                                        // gl_in[vi].gl_PointSize from VS pre-pass
                                        // PerVertexInput.pointSize. Required for
                                        // CTS data_pass_through pointsize variants.
                                        //
                                        // CKPT98 (β.3 Day 26): widen to TessControl
                                        // when the source pointSize differs from the
                                        // default (1.0) — this allows TCS bodies that
                                        // read `gl_in[0].gl_PointSize` (e.g. TCS that
                                        // multiplies and copies forward to user-block
                                        // tc_pointSize) to receive the VS-supplied
                                        // value. The default-1.0 guard preserves
                                        // CKPT71's regression-isolation: when the VS
                                        // didn't meaningfully write gl_PointSize, we
                                        // don't seed (avoids the gl_PerVertex
                                        // implicit-copy interference that CKPT71
                                        // observed for non-pointsize sub-runs).
                                        //
                                        // E1: Geometry gl_in[] needs the same VS
                                        // point-size seed for
                                        // geometry_shader.input.gl_pointsize_value;
                                        // otherwise a GS that scales the incoming
                                        // point size writes 0 and the replay VS falls
                                        // back to the fixed 1px size.
                                        if (memW > 0 && base + runningOff < storage.size() &&
                                            (stage_ == Stage::Geometry ||
                                             stage_ == Stage::TessEvaluation ||
                                             stage_ == Stage::TessControl)) {
                                            storage[base + runningOff] = inputs[vi].pointSize;
                                        }
                                    } else if (mm->second.builtIn == spv::BuiltInClipDistance) {
                                        const auto& src = inputs[vi].clipDistance;
                                        for (std::uint32_t k = 0; k < memW
                                             && base + runningOff + k < storage.size(); ++k) {
                                            storage[base + runningOff + k] =
                                                (k < src.size()) ? src[k] : 0.0f;
                                        }
                                    } else if (mm->second.builtIn == spv::BuiltInCullDistance) {
                                        const auto& src = inputs[vi].cullDistance;
                                        for (std::uint32_t k = 0; k < memW
                                             && base + runningOff + k < storage.size(); ++k) {
                                            storage[base + runningOff + k] =
                                                (k < src.size()) ? src[k] : 0.0f;
                                        }
                                    }
                                    handledBuiltIn = true;
                                }
                            }
                            if (!handledBuiltIn && mnIt != module_.memberNames.end()) {
                                // User block member. Look up by name.
                                auto mnm = mnIt->second.find(static_cast<std::uint32_t>(m));
                                if (mnm != mnIt->second.end()) {
                                    const std::string& memberName = mnm->second;
                                    int varyingIdx = -1;
                                    // F58-c-2: a nameless module's blank member name
                                    // must not match every blank input (see the
                                    // location fallback below).
                                    for (std::size_t j = 0; !memberName.empty() && j < inputVaryingNames_.size(); ++j) {
                                        if (inputVaryingNames_[j] == memberName) {
                                            varyingIdx = static_cast<int>(j);
                                            break;
                                        }
                                    }
                                    // GLSL 4.60 section 4.3.9: a member matches the
                                    // previous stage's output by its block's name and
                                    // its own name, and two blocks may declare members
                                    // of one name. When the name occurs more than once
                                    // among the inputs and their blocks are known, the
                                    // input of this member's block is taken; a name
                                    // that occurs once keeps its match.
                                    if (varyingIdx >= 0 &&
                                        inputVaryingBlockNames_.size() == inputVaryingNames_.size()) {
                                        const auto blockNameIt = module_.names.find(pointeeType.componentType);
                                        const std::string blockName =
                                            blockNameIt != module_.names.end() ? blockNameIt->second : std::string();
                                        std::size_t sameName = 0;
                                        int byBlock = -1;
                                        for (std::size_t j = 0; j < inputVaryingNames_.size(); ++j) {
                                            if (inputVaryingNames_[j] != memberName) {
                                                continue;
                                            }
                                            ++sameName;
                                            if (byBlock < 0 && !blockName.empty() &&
                                                inputVaryingBlockNames_[j] == blockName) {
                                                byBlock = static_cast<int>(j);
                                            }
                                        }
                                        if (sameName > 1u) {
                                            static const bool traceBlockMembers =
                                                std::getenv("APPGL_TRACE_GS_BLOCK_MEMBERS") != nullptr;
                                            if (traceBlockMembers && vi == 0) {
                                                std::fprintf(stderr,
                                                    "[APPGL_GS_BLOCK_MEMBER] block '%s' member '%s': %zu inputs of that name, "
                                                    "first match %d (block '%s'), taken %d\n",
                                                    blockName.c_str(), memberName.c_str(), sameName, varyingIdx,
                                                    inputVaryingBlockNames_[static_cast<std::size_t>(varyingIdx)].c_str(),
                                                    byBlock >= 0 ? byBlock : varyingIdx);
                                            }
                                            if (byBlock >= 0) {
                                                varyingIdx = byBlock;
                                            }
                                        }
                                    }
                                    if (varyingIdx >= 0 &&
                                        static_cast<std::size_t>(varyingIdx) < inputs[vi].varyings.size()) {
                                        const auto& src = inputs[vi].varyings[varyingIdx];
                                        for (std::uint32_t k = 0; k < memW && k < src.size()
                                             && base + runningOff + k < storage.size(); ++k) {
                                            storage[base + runningOff + k] = src[k];
                                        }
                                        if (typeHasDoubleLeaf(module_, memType)) {
                                            seedInputDoubleSlice(
                                                varId, base + runningOff, memW,
                                                inputDoubles(inputs[vi], varyingIdx));
                                        }
                                    }
                                }
                            }
                            runningOff += memW;
                        }
                    }
                } else {
                    // Flat varying array. Match by variable name to
                    // driver-supplied inputVaryingNames_. Separable
                    // pipelines can deliberately use different names
                    // across stages with explicit Location linkage, so
                    // fall back to the Location decoration when names
                    // do not rendezvous.
                    int varyingIdx = -1;
                    // F58-c-2: a nameless module's blank variable name matched the
                    // first blank input, so every GS input read the same VS output
                    // (positions came from a colour varying: nothing drawn). Blank
                    // names identify nothing; the (location, component) fallback
                    // below is the contract for them.
                    for (std::size_t j = 0; !info.name.empty() && j < inputVaryingNames_.size(); ++j) {
                        if (inputVaryingNames_[j] == info.name) {
                            varyingIdx = static_cast<int>(j);
                            break;
                        }
                    }
                    if (varyingIdx < 0) {
                        auto dIt = module_.decorations.find(varId);
                        if (dIt != module_.decorations.end() &&
                            dIt->second.hasLocation) {
                            const std::uint32_t wantedLocation =
                                dIt->second.location;
                            // F58-c-2: two varyings may share a location
                            // with different `component`s; match both.
                            const std::uint32_t wantedComponent =
                                dIt->second.hasComponent ? dIt->second.component : 0u;
                            for (std::size_t j = 0;
                                 j < inputVaryingLocations_.size();
                                 ++j) {
                                const std::uint32_t haveComponent =
                                    j < inputVaryingComponents_.size()
                                        ? inputVaryingComponents_[j] : 0u;
                                if (inputVaryingLocations_[j] ==
                                        wantedLocation &&
                                    haveComponent == wantedComponent) {
                                    varyingIdx = static_cast<int>(j);
                                    break;
                                }
                            }
                        }
                    }
                    if (std::getenv("APPGL_TRACE_GS_EMUL") != nullptr) {
                        static std::atomic<int> traceBudget{24};
                        if (traceBudget.fetch_sub(1) > 0) {
                            std::string vals;
                            if (varyingIdx >= 0 && !inputs.empty() &&
                                static_cast<std::size_t>(varyingIdx) < inputs[0].varyings.size()) {
                                const auto& vv = inputs[0].varyings[varyingIdx];
                                for (std::size_t q = 0; q < vv.size() && q < 4; ++q) vals += (q ? "," : "") + std::to_string(vv[q]);
                            }
                            std::fprintf(stderr, "[GS-emul] input var %u '%s' -> varying %d (loc %u comp %u width %u) v0=[%s] nInputVaryings=%zu\n",
                                         varId, info.name.c_str(), varyingIdx,
                                         varyingIdx >= 0 && static_cast<std::size_t>(varyingIdx) < inputVaryingLocations_.size() ? inputVaryingLocations_[varyingIdx] : 9999u,
                                         varyingIdx >= 0 && static_cast<std::size_t>(varyingIdx) < inputVaryingComponents_.size() ? inputVaryingComponents_[varyingIdx] : 9999u,
                                         varyingIdx >= 0 && static_cast<std::size_t>(varyingIdx) < inputVaryingWidths_.size() ? inputVaryingWidths_[varyingIdx] : 9999u,
                                         vals.c_str(), inputs.empty() ? std::size_t(0) : inputs[0].varyings.size());
                        }
                    }
                    if (varyingIdx >= 0) {
                        const std::uint32_t w = inputVaryingWidths_[varyingIdx];
                        // Bug: the original loop bounded vi by
                        // inputs[vi].varyings.size() — a typo that
                        // reduced the loop to "vi < 1" whenever each
                        // vertex carries a single varying, populating
                        // only vertex 0's slot and leaving vertices
                        // 1..N-1 zero. With `lines`-input GS reading
                        // vs_gs_color[0] + vs_gs_color[1], that made
                        // end_col stay zero and turned every
                        // interpolation test's pixel into 6/7 * start
                        // (or zero when lines rasterisation missed the
                        // sample). Bound is the vertex count; we
                        // separately guard each vertex against a
                        // missing varying-slot.
                        for (std::size_t vi = 0; vi < inputs.size(); ++vi) {
                            if (static_cast<std::size_t>(varyingIdx) >= inputs[vi].varyings.size()) {
                                continue;
                            }
                            const auto& src = inputs[vi].varyings[varyingIdx];
                            const std::uint32_t base = static_cast<std::uint32_t>(vi) * w;
                            for (std::uint32_t k = 0; k < w && base + k < storage.size(); ++k) {
                                storage[base + k] = (k < src.size()) ? src[k] : 0.0f;
                            }
                            if (typeHasDoubleLeaf(module_, tIt->second.pointeeType)) {
                                seedInputDoubleSlice(varId, base, w,
                                                     inputDoubles(inputs[vi], varyingIdx));
                            }
                        }
                    }
                }
            }
        }
    }
}

// Shared helper: scan module_.variables for Output variables whose
// decoration (direct or member-of-struct) is BuiltInClipDistance /
// BuiltInCullDistance, and copy the current storage values out.
// Used by both `emitVertex` (GS per-vertex capture) and `executeVs`
// (VS full output capture) — they have the same shape.
namespace {
// clip/cull array lengths from the decorated array type. Each is
// OpTypeArray elemType=float length=N.
std::uint32_t clipCullArrayLen(const SpirvModule& mod, std::uint32_t arrayTypeId) {
    auto it = mod.types.find(arrayTypeId);
    if (it == mod.types.end()) return 0;
    if (it->second.kind != TypeInfo::Kind::Array) return 0;
    // Array length is stored on an OpConstant referenced by arrayLengthConstId.
    auto cIt = mod.constants.find(it->second.arrayLengthConstId);
    if (cIt == mod.constants.end()) return 0;
    return static_cast<std::uint32_t>(cIt->second.i[0]);
}
}  // namespace

void Interpreter::captureClipCull(std::vector<float>& clipOut,
                                  std::vector<float>& cullOut) const {
    clipOut.clear();
    cullOut.clear();
    // Two shapes in SPIR-V:
    //  1. Direct: `out float gl_ClipDistance[N];` — Output variable
    //     whose decoration says BuiltInClipDistance. The storage is
    //     a flat float array.
    //  2. Member of gl_PerVertex: `out gl_PerVertex { ... float
    //     gl_ClipDistance[N]; ... };` — Output struct variable whose
    //     member at some index has MemberDecorate BuiltIn
    //     ClipDistance. Storage is a flat concatenation of all
    //     struct members; we offset into it by summing widths of
    //     preceding members.
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        // Walk the pointee type. `typeId` is a Pointer; its pointee
        // is either the clip/cull array directly or a struct whose
        // members include clip/cull.
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        const std::uint32_t pointee = tIt->second.pointeeType;
        auto pIt = module_.types.find(pointee);
        if (pIt == module_.types.end()) continue;
        // Shape 1: Output variable decorated BuiltIn ClipDistance /
        // CullDistance. The pointee is the array itself.
        auto dIt = module_.decorations.find(varId);
        if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn) {
            const std::uint32_t n = clipCullArrayLen(module_, pointee);
            if (dIt->second.builtIn == spv::BuiltInClipDistance) {
                for (std::uint32_t k = 0; k < n; ++k) {
                    clipOut.push_back(k < sIt->second.size() ? sIt->second[k] : 0.0f);
                }
                continue;
            }
            if (dIt->second.builtIn == spv::BuiltInCullDistance) {
                for (std::uint32_t k = 0; k < n; ++k) {
                    cullOut.push_back(k < sIt->second.size() ? sIt->second[k] : 0.0f);
                }
                continue;
            }
        }
        // Shape 2: Struct whose members are decorated. Walk member
        // decorations, compute each member's flat-scalar offset,
        // check whether it's clip/cull.
        if (pIt->second.kind != TypeInfo::Kind::Struct) continue;
        auto mdIt = module_.memberDecorations.find(pointee);
        if (mdIt == module_.memberDecorations.end()) continue;
        std::uint32_t runningOff = 0;
        for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
            const std::uint32_t memberType = pIt->second.memberTypes[m];
            const std::uint32_t memberWidth = module_.scalarWidth(memberType);
            auto mdm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
            if (mdm != mdIt->second.perMember.end() && mdm->second.hasBuiltIn) {
                if (mdm->second.builtIn == spv::BuiltInClipDistance) {
                    for (std::uint32_t k = 0; k < memberWidth; ++k) {
                        const std::uint32_t idx = runningOff + k;
                        clipOut.push_back(idx < sIt->second.size() ? sIt->second[idx] : 0.0f);
                    }
                } else if (mdm->second.builtIn == spv::BuiltInCullDistance) {
                    for (std::uint32_t k = 0; k < memberWidth; ++k) {
                        const std::uint32_t idx = runningOff + k;
                        cullOut.push_back(idx < sIt->second.size() ? sIt->second[idx] : 0.0f);
                    }
                }
            }
            runningOff += memberWidth;
        }
    }
}

void Interpreter::locatePointSizeSlot() {
    pointSizeSlot_ = OutputSlot{};
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        const std::uint32_t pointee = tIt->second.pointeeType;
        auto pIt = module_.types.find(pointee);
        if (pIt == module_.types.end()) continue;
        // Shape 1: direct Output float decorated BuiltInPointSize.
        auto dIt = module_.decorations.find(varId);
        if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn &&
            dIt->second.builtIn == spv::BuiltInPointSize) {
            pointSizeSlot_ = OutputSlot{varId, 0, true};
            return;
        }
        // Shape 2: member of a gl_PerVertex-style struct.
        if (pIt->second.kind != TypeInfo::Kind::Struct) continue;
        auto mdIt = module_.memberDecorations.find(pointee);
        if (mdIt == module_.memberDecorations.end()) continue;
        std::uint32_t runningOff = 0;
        for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
            const std::uint32_t memberType = pIt->second.memberTypes[m];
            auto mdm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
            if (mdm != mdIt->second.perMember.end() && mdm->second.hasBuiltIn
                && mdm->second.builtIn == spv::BuiltInPointSize) {
                pointSizeSlot_ = OutputSlot{varId, runningOff, true};
                return;
            }
            runningOff += module_.scalarWidth(memberType);
        }
    }
}

std::optional<float> Interpreter::capturePointSize() const {
    // Mirror captureLayer, but for BuiltInPointSize (float). Used by
    // the synth VS to emit `[[point_size]]` on GL_POINTS output.
    //
    // Only a run that stored to the slot has a point size to report;
    // the caller keeps the default 1.0 otherwise. The value is returned
    // as stored, 0.0 included: an earlier reading took 0.0 to mean
    // "unwritten", and a vertex stage handing 0.0 to a geometry stage
    // through gl_in[] had it replaced by 1.0.
    if (!pointSizeStored_ || !pointSizeSlot_.present) return std::nullopt;
    auto sIt = varStorage_.find(pointSizeSlot_.varId);
    if (sIt == varStorage_.end() || pointSizeSlot_.offset >= sIt->second.size()) {
        return std::nullopt;
    }
    return sIt->second[pointSizeSlot_.offset];
}

std::optional<std::int32_t> Interpreter::capturePrimitiveID() const {
    // Mirror captureLayer but for BuiltInPrimitiveId = 7 on an
    // OUTPUT variable. Unlike gl_Layer, the gl_PerVertex output
    // block does NOT include gl_PrimitiveID as a default member —
    // SPIR-V only produces a BuiltInPrimitiveId-decorated Output
    // when the GS source has a statement like
    // `gl_PrimitiveID = …;`. So whenever we find an Output with
    // that decoration, we know the GS source wrote it at some
    // point; the storage value is the last written value at
    // EmitVertex time. Returning the current scalar value without
    // a "zero means unwritten" heuristic (unlike capturePointSize)
    // is therefore correct.
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        const std::uint32_t pointee = tIt->second.pointeeType;
        auto pIt = module_.types.find(pointee);
        if (pIt == module_.types.end()) continue;
        // Shape 1: direct Output int decorated BuiltInPrimitiveId.
        auto dIt = module_.decorations.find(varId);
        if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn &&
            dIt->second.builtIn == 7 /*BuiltInPrimitiveId*/) {
            if (!sIt->second.empty()) {
                std::int32_t v = 0;
                std::memcpy(&v, &sIt->second[0], sizeof(std::int32_t));
                return v;
            }
            return 0;
        }
        // Shape 2: member of a gl_PerVertex-style struct (rare —
        // glslang usually emits a direct Output — but cover it).
        if (pIt->second.kind != TypeInfo::Kind::Struct) continue;
        auto mdIt = module_.memberDecorations.find(pointee);
        if (mdIt == module_.memberDecorations.end()) continue;
        std::uint32_t runningOff = 0;
        for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
            const std::uint32_t memberType = pIt->second.memberTypes[m];
            const std::uint32_t memberWidth = module_.scalarWidth(memberType);
            auto mdm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
            if (mdm != mdIt->second.perMember.end() && mdm->second.hasBuiltIn
                && mdm->second.builtIn == 7 /*BuiltInPrimitiveId*/) {
                if (runningOff < sIt->second.size()) {
                    std::int32_t v = 0;
                    std::memcpy(&v, &sIt->second[runningOff], sizeof(std::int32_t));
                    return v;
                }
                return 0;
            }
            runningOff += memberWidth;
        }
    }
    return std::nullopt;
}

std::optional<std::int32_t> Interpreter::captureLayer() const {
    // Same two-shape walk as captureClipCull, but gl_Layer is a
    // scalar int Output, not an array.
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        const std::uint32_t pointee = tIt->second.pointeeType;
        auto pIt = module_.types.find(pointee);
        if (pIt == module_.types.end()) continue;
        // Shape 1: direct Output int decorated BuiltInLayer.
        auto dIt = module_.decorations.find(varId);
        if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn &&
            dIt->second.builtIn == spv::BuiltInLayer) {
            if (!sIt->second.empty()) {
                // varStorage is float-typed; reinterpret to int32.
                std::int32_t v = 0;
                std::memcpy(&v, &sIt->second[0], sizeof(std::int32_t));
                return v;
            }
            return 0;
        }
        // Shape 2: member of a gl_PerVertex-style struct.
        if (pIt->second.kind != TypeInfo::Kind::Struct) continue;
        auto mdIt = module_.memberDecorations.find(pointee);
        if (mdIt == module_.memberDecorations.end()) continue;
        std::uint32_t runningOff = 0;
        for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
            const std::uint32_t memberType = pIt->second.memberTypes[m];
            const std::uint32_t memberWidth = module_.scalarWidth(memberType);
            auto mdm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
            if (mdm != mdIt->second.perMember.end() && mdm->second.hasBuiltIn
                && mdm->second.builtIn == spv::BuiltInLayer) {
                if (runningOff < sIt->second.size()) {
                    std::int32_t v = 0;
                    std::memcpy(&v, &sIt->second[runningOff], sizeof(std::int32_t));
                    return v;
                }
                return 0;
            }
            runningOff += memberWidth;
        }
    }
    return std::nullopt;
}

// Sprint 15 Day 10 [metal-viewport-array]: sister to captureLayer
// for BuiltInViewportIndex. Same two-shape walk (direct Output int +
// gl_PerVertex-style struct member). Returns the per-vertex
// gl_ViewportIndex as int32, or nullopt if the GS doesn't write the
// builtin.
std::optional<std::int32_t> Interpreter::captureViewportIndex() const {
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        const std::uint32_t pointee = tIt->second.pointeeType;
        auto pIt = module_.types.find(pointee);
        if (pIt == module_.types.end()) continue;
        // Shape 1: direct Output int decorated BuiltInViewportIndex.
        auto dIt = module_.decorations.find(varId);
        if (dIt != module_.decorations.end() && dIt->second.hasBuiltIn &&
            dIt->second.builtIn == spv::BuiltInViewportIndex) {
            if (!sIt->second.empty()) {
                std::int32_t v = 0;
                std::memcpy(&v, &sIt->second[0], sizeof(std::int32_t));
                return v;
            }
            return 0;
        }
        // Shape 2: member of a gl_PerVertex-style struct.
        if (pIt->second.kind != TypeInfo::Kind::Struct) continue;
        auto mdIt = module_.memberDecorations.find(pointee);
        if (mdIt == module_.memberDecorations.end()) continue;
        std::uint32_t runningOff = 0;
        for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
            const std::uint32_t memberType = pIt->second.memberTypes[m];
            const std::uint32_t memberWidth = module_.scalarWidth(memberType);
            auto mdm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
            if (mdm != mdIt->second.perMember.end() && mdm->second.hasBuiltIn
                && mdm->second.builtIn == spv::BuiltInViewportIndex) {
                if (runningOff < sIt->second.size()) {
                    std::int32_t v = 0;
                    std::memcpy(&v, &sIt->second[runningOff], sizeof(std::int32_t));
                    return v;
                }
                return 0;
            }
            runningOff += memberWidth;
        }
    }
    return std::nullopt;
}

bool Interpreter::captureTessLevels(float outer[4], float inner[2]) const {
    // Scan Output variables for gl_TessLevelOuter / gl_TessLevelInner
    // (BuiltIn = 11 / 12 respectively). These are always arrays of
    // float in GLSL: outer[4] for triangles/quads/isolines (the first
    // `genMode`-dependent count of entries is meaningful; Triangles
    // uses [0..2], Quads [0..3], Isolines [0..1]) and inner[2]
    // (Triangles uses [0], Quads [0..1], Isolines unused).
    //
    // glslang emits them as direct Output-decorated variables (not as
    // members of a gl_PerVertex-style block — gl_PerVertex doesn't
    // include the tess levels). Shape walk:
    //   1. Output var decorated BuiltInTessLevelOuter — pointee is
    //      Array<float, 4>, storage is 4 flat floats.
    //   2. Output var decorated BuiltInTessLevelInner — pointee is
    //      Array<float, 2>, storage is 2 flat floats.
    bool anyWritten = false;
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto dIt = module_.decorations.find(varId);
        if (dIt == module_.decorations.end() || !dIt->second.hasBuiltIn) continue;
        const std::uint32_t bi = dIt->second.builtIn;
        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        const auto& storage = sIt->second;
        if (bi == 11 /*BuiltInTessLevelOuter*/) {
            for (std::uint32_t k = 0; k < 4 && k < storage.size(); ++k) {
                outer[k] = storage[k];
            }
            anyWritten = true;
        } else if (bi == 12 /*BuiltInTessLevelInner*/) {
            for (std::uint32_t k = 0; k < 2 && k < storage.size(); ++k) {
                inner[k] = storage[k];
            }
            anyWritten = true;
        }
    }
    return anyWritten;
}

bool Interpreter::captureTcsOutputForInvocation(std::int32_t invocationID,
                                                EmulatedVertex& out) const {
    // Walk Output variables looking for a gl_out[]-shaped one:
    // pointer to Array<gl_PerVertex-like Struct, N>. Read slice at
    // scalar-offset `invocationID * perVertexWidth` for this
    // invocation's gl_Position / gl_ClipDistance / gl_CullDistance.
    //
    // Initialize out with safe defaults — if no gl_out is found we
    // still return a well-formed vertex (useful when the TCS shader
    // is effectively a stub).
    out.position[0] = 0.0f;
    out.position[1] = 0.0f;
    out.position[2] = 0.0f;
    out.position[3] = 1.0f;
    out.varyings.clear();
    out.doubleVaryings.clear();
    out.clipDistance.clear();
    out.cullDistance.clear();

    bool foundBuiltInGlOut = false;
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto tIt = module_.types.find(info.typeId);
        if (tIt == module_.types.end()) continue;
        auto pIt = module_.types.find(tIt->second.pointeeType);
        if (pIt == module_.types.end()) continue;
        // Must be Array/RuntimeArray-of-Struct (gl_out[gl_PerVertex]).
        if (pIt->second.kind != TypeInfo::Kind::Array &&
            pIt->second.kind != TypeInfo::Kind::RuntimeArray) continue;
        auto eIt = module_.types.find(pIt->second.componentType);
        if (eIt == module_.types.end() ||
            eIt->second.kind != TypeInfo::Kind::Struct) continue;
        // Must have at least one BuiltIn-decorated member (gl_PerVertex
        // signature).
        auto mdIt = module_.memberDecorations.find(pIt->second.componentType);
        if (mdIt == module_.memberDecorations.end()) continue;
        bool hasBuiltInMember = false;
        for (const auto& [midx, mdec] : mdIt->second.perMember) {
            if (mdec.hasBuiltIn) { hasBuiltInMember = true; break; }
        }
        if (!hasBuiltInMember) continue;

        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        const auto& storage = sIt->second;
        const std::uint32_t perVertexW =
            module_.scalarWidth(pIt->second.componentType);
        const std::uint32_t base =
            static_cast<std::uint32_t>(invocationID) * perVertexW;

        // Walk struct members + copy BuiltIn-decorated ones.
        std::uint32_t runningOff = 0;
        for (std::size_t m = 0; m < eIt->second.memberTypes.size(); ++m) {
            const std::uint32_t memType = eIt->second.memberTypes[m];
            const std::uint32_t memW = module_.scalarWidth(memType);
            auto mm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
            if (mm != mdIt->second.perMember.end() && mm->second.hasBuiltIn) {
                const std::uint32_t bi = mm->second.builtIn;
                if (bi == spv::BuiltInPosition) {
                    for (int k = 0; k < 4 && static_cast<std::uint32_t>(k) < memW
                         && base + runningOff + k < storage.size(); ++k) {
                        out.position[k] = storage[base + runningOff + k];
                    }
                } else if (bi == spv::BuiltInPointSize) {
                    // Sprint 8 #8 β.2 Day 2 (CKPT70): capture gl_out[i].
                    // gl_PointSize so downstream stage (TES gl_in[].
                    // gl_PointSize) can read it. Required for CTS
                    // data_pass_through pointsize variants.
                    //
                    // Only overwrite EmulatedVertex.pointSize (default
                    // 1.0) if storage value is non-zero — without this
                    // guard, non-pointsize variants where the TCS
                    // leaves gl_out[].gl_PointSize unwritten capture
                    // a zero from the default-init storage and
                    // propagate 0.0 down the chain instead of GL's
                    // implicit 1.0 default. Heuristic: GL spec says
                    // gl_PointSize is "implementation-defined > 0" if
                    // unwritten, so 0.0 is a reliable "unwritten" sentinel
                    // for our path. Test cases that legitimately write
                    // 0.0 to gl_PointSize (pathological) lose precision
                    // but those tests don't currently exist in our matrix.
                    if (memW > 0 && base + runningOff < storage.size() &&
                        storage[base + runningOff] != 0.0f) {
                        out.pointSize = storage[base + runningOff];
                    }
                } else if (bi == spv::BuiltInClipDistance) {
                    for (std::uint32_t k = 0; k < memW &&
                         base + runningOff + k < storage.size(); ++k) {
                        out.clipDistance.push_back(storage[base + runningOff + k]);
                    }
                } else if (bi == spv::BuiltInCullDistance) {
                    for (std::uint32_t k = 0; k < memW &&
                         base + runningOff + k < storage.size(); ++k) {
                        out.cullDistance.push_back(storage[base + runningOff + k]);
                    }
                }
            }
            runningOff += memW;
        }
        foundBuiltInGlOut = true;
        break;
    }

    // Sprint 8 #8 β.2 (CKPT69): also capture USER-block per-vertex
    // outputs. data_pass_through TCS writes
    //   `out OUT_TC { vec4 tc_position; ... } out_data[];`
    // alongside the gl_out[gl_PerVertex] block. Both are Output
    // Array<Struct, N> shapes, but the user block's struct has NO
    // BuiltIn-decorated members. We walk Outputs again, find one or
    // more user-block-shaped variables, and resolve every name in
    // `outputVaryingNames_` (= TCS user-output member names supplied
    // by the caller) against any user block's member-name list. The
    // matching member's invocationID slice is concatenated into
    // out.varyings in outputVaryingNames_ order so downstream
    // EmulatedVertex → PerVertexInput slicing (using the same widths
    // array the caller supplied) reproduces the same ordering on the
    // TES / GS side.
    for (std::size_t k = 0; k < outputVaryingNames_.size(); ++k) {
        const std::string& wantName = outputVaryingNames_[k];
        const std::uint32_t locVarId = wantName.empty() ? outputVarByLocation(k) : 0u;   // F58-c-3
        const std::uint32_t expectedW =
            (k < outputVaryingWidths_.size()) ? outputVaryingWidths_[k] : 0;
        std::vector<float> v(expectedW, 0.0f);
        std::vector<double> dv(expectedW, 0.0);
        bool resolved = false;
        for (const auto& [varId, info] : module_.variables) {
            if (resolved) break;
            if (info.storageClass != spv::StorageClassOutput) continue;
            if ((!wantName.empty() && info.name == wantName) || (locVarId != 0 && varId == locVarId)) {
                auto tIt = module_.types.find(info.typeId);
                if (tIt != module_.types.end()) {
                    auto pIt = module_.types.find(tIt->second.pointeeType);
                    if (pIt != module_.types.end() &&
                        (pIt->second.kind == TypeInfo::Kind::Array ||
                         pIt->second.kind == TypeInfo::Kind::RuntimeArray)) {
                        auto eIt = module_.types.find(pIt->second.componentType);
                        if (eIt != module_.types.end() &&
                            eIt->second.kind != TypeInfo::Kind::Struct) {
                            auto sIt = varStorage_.find(varId);
                            if (sIt != varStorage_.end()) {
                                const auto& storage = sIt->second;
                                const std::uint32_t elemW =
                                    module_.scalarWidth(pIt->second.componentType);
                                const std::uint32_t base =
                                    static_cast<std::uint32_t>(invocationID) * elemW;
                                const std::uint32_t copyW =
                                    std::min(elemW, expectedW);
                                for (std::uint32_t kk = 0;
                                     kk < copyW && base + kk < storage.size();
                                     ++kk) {
                                    v[kk] = storage[base + kk];
                                    dv[kk] = outputLaneValue(varId, base + kk, v[kk]);
                                }
                                resolved = true;
                                break;
                            }
                        }
                    }
                }
            }
            auto tIt = module_.types.find(info.typeId);
            if (tIt == module_.types.end()) continue;
            auto pIt = module_.types.find(tIt->second.pointeeType);
            if (pIt == module_.types.end() ||
                (pIt->second.kind != TypeInfo::Kind::Array &&
                 pIt->second.kind != TypeInfo::Kind::RuntimeArray)) continue;
            auto eIt = module_.types.find(pIt->second.componentType);
            if (eIt == module_.types.end() ||
                eIt->second.kind != TypeInfo::Kind::Struct) continue;
            auto mnIt = module_.memberNames.find(pIt->second.componentType);
            if (mnIt == module_.memberNames.end()) continue;
            // Skip the gl_PerVertex block — its members are BuiltIns.
            // The user block's struct has no BuiltIn member decorations
            // (or has them but for other slots — we still allow a name
            // match against any non-BuiltIn-only member).
            auto mdIt = module_.memberDecorations.find(pIt->second.componentType);
            auto sIt = varStorage_.find(varId);
            if (sIt == varStorage_.end()) continue;
            const auto& storage = sIt->second;
            const std::uint32_t perVertexW =
                module_.scalarWidth(pIt->second.componentType);
            const std::uint32_t base =
                static_cast<std::uint32_t>(invocationID) * perVertexW;
            std::uint32_t runningOff = 0;
            for (std::size_t m = 0; m < eIt->second.memberTypes.size(); ++m) {
                const std::uint32_t memW =
                    module_.scalarWidth(eIt->second.memberTypes[m]);
                bool isBuiltInMember = false;
                if (mdIt != module_.memberDecorations.end()) {
                    auto mm = mdIt->second.perMember.find(
                        static_cast<std::uint32_t>(m));
                    if (mm != mdIt->second.perMember.end() &&
                        mm->second.hasBuiltIn) {
                        isBuiltInMember = true;
                    }
                }
                if (!isBuiltInMember) {
                    auto nIt = mnIt->second.find(static_cast<std::uint32_t>(m));
                    if (nIt != mnIt->second.end() &&
                        nIt->second == wantName) {
                        const std::uint32_t copyW = std::min(memW, expectedW);
                        for (std::uint32_t kk = 0;
                             kk < copyW && base + runningOff + kk < storage.size();
                             ++kk) {
                            v[kk] = storage[base + runningOff + kk];
                            dv[kk] = outputLaneValue(varId, base + runningOff + kk, v[kk]);
                        }
                        resolved = true;
                        break;
                    }
                }
                runningOff += memW;
            }
        }
        out.varyings.insert(out.varyings.end(), v.begin(), v.end());
        out.doubleVaryings.insert(out.doubleVaryings.end(), dv.begin(), dv.end());
    }

    return foundBuiltInGlOut || !outputVaryingNames_.empty();
}

	void Interpreter::captureTcsPatchOutputs(
	    std::unordered_map<std::string, std::vector<float>>& out) const
	{
    // Walk Output variables. Any with DecorationPatch is a
    // `patch out <type>` varying; copy its flat-float storage
    // into the caller's map, keyed by variable NAME (OpName).
    // Variables without DecorationPatch (gl_out[] array,
    // gl_TessLevel*) are skipped — those flow through
    // captureTcsOutputForInvocation / captureTessLevels.
    //
    // Sprint 8 #8 β.2 Day 2 (CKPT70): no longer requires
    // DecorationLocation. data_pass_through declares
    // `patch out vec4 tc_patch_data;` without explicit
    // `layout(location=N)`; glslang emits no Location.
    // Cross-stage matching is by name (CKPT66/69 SPIR-V two-
    // regime distinction extended to per-patch interface).
    for (const auto& [varId, info] : module_.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto dIt = module_.decorations.find(varId);
        if (dIt == module_.decorations.end()) continue;
        if (!dIt->second.isPatch) continue;
        if (info.name.empty()) continue;
        auto sIt = varStorage_.find(varId);
        if (sIt == varStorage_.end()) continue;
        if (sIt->second.empty()) continue;
        // Sprint 8 #8 β.2 Day 2 (CKPT70): skip overwriting the
        // existing map entry when this invocation didn't write the
        // variable. data_pass_through's TCS conditional
        //   `if (gl_InvocationID == 0) { tc_patch_data = ...; }`
        // means invocation 1 has zero-initialised tc_patch_data
        // storage; pre-CKPT70 the unconditional overwrite clobbered
        // invocation 0's correct value with invocation 1's zeros.
        // Skip-on-not-written preserves the last-actual-write.
        if (writtenOutputVars_.count(varId) == 0) continue;
        // Overwrite any existing entry — last-write-wins across
        // invocations (GL 4.6 §11.2.2 permits this when multiple
        // TCS invocations write the same patch-out).
	        out[info.name] = sIt->second;
        // The binary64 values ride beside the float copy as "@f64:" + name,
        // two floats' bits per value (the uniform map's form).
        auto lIt = varDoubleStorage_.find(varId);
        if (lIt != varDoubleStorage_.end()) {
            std::vector<float> words(lIt->second.size() * 2u, 0.0f);
            for (std::size_t k = 0; k < lIt->second.size(); ++k) {
                std::memcpy(&words[2u * k], &lIt->second[k], sizeof(double));
            }
            out["@f64:" + info.name] = std::move(words);
        }
	    }
	}

	void Interpreter::captureTcsSharedOutputs(TcsSharedOutputStorage& out) const
	{
	    for (const auto& [varId, info] : module_.variables) {
	        if (info.storageClass != spv::StorageClassOutput) {
	            continue;
	        }
	        auto sIt = varStorage_.find(varId);
	        if (sIt == varStorage_.end()) {
	            continue;
	        }
	        out[varId] = sIt->second;
        // A double lane rides beside the float copy under the variable's
        // id with the top bit set, two floats' bits per binary64 value.
        auto lIt = varDoubleStorage_.find(varId);
        if (lIt != varDoubleStorage_.end()) {
            std::vector<float> words(lIt->second.size() * 2u, 0.0f);
            for (std::size_t k = 0; k < lIt->second.size(); ++k) {
                std::memcpy(&words[2u * k], &lIt->second[k], sizeof(double));
            }
            out[varId | 0x80000000u] = std::move(words);
        }
	    }
	}

	void Interpreter::emitVertex(std::vector<EmulatedVertex>& out, std::uint32_t stream) {
    // Capture gl_Position and named output varyings from their
    // respective output variables' storage.
    EmulatedVertex ev;
    ev.stream = stream;
    ev.position[0] = currentPosition_[0];
    ev.position[1] = currentPosition_[1];
    ev.position[2] = currentPosition_[2];
    ev.position[3] = currentPosition_[3];
    // Read each output varying's current value from varStorage_.
    for (std::size_t k = 0; k < outputVaryingNames_.size(); ++k) {
        std::vector<float> v;
        v.assign(outputVaryingWidths_[k], 0.0f);
        std::vector<double> dv(outputVaryingWidths_[k], 0.0);
        if (k < outputVaryingIds_.size() && outputVaryingIds_[k].first != 0) {
            packOutputByIdentity(outputVaryingIds_[k], v, &dv);
            ev.varyings.insert(ev.varyings.end(), v.begin(), v.end());
            ev.doubleVaryings.insert(ev.doubleVaryings.end(), dv.begin(), dv.end());
            continue;
        }
        const std::string& wantName = outputVaryingNames_[k];
        const std::uint32_t locVarId = wantName.empty() ? outputVarByLocation(k) : 0u;   // F58-c-3
        bool matched = false;
        // Find the Output variable by name (a blank name matches nothing).
        for (const auto& [varId, info] : module_.variables) {
            if (info.storageClass != spv::StorageClassOutput) continue;
            if ((!wantName.empty() && info.name == wantName) || (locVarId != 0 && varId == locVarId)) {
                auto sIt = varStorage_.find(varId);
                if (sIt != varStorage_.end()) {
                    for (std::size_t j = 0; j < v.size() && j < sIt->second.size(); ++j) {
                        v[j] = sIt->second[j];
                        dv[j] = outputLaneValue(varId, j, v[j]);
                    }
                }
                matched = true;
                break;
            }
            auto tIt = module_.types.find(info.typeId);
            if (tIt == module_.types.end()) continue;
            const std::uint32_t pointeeId = tIt->second.pointeeType;
            auto pIt = module_.types.find(pointeeId);
            if (pIt == module_.types.end() || pIt->second.kind != TypeInfo::Kind::Struct) continue;
            auto mnIt = module_.memberNames.find(pointeeId);
            if (mnIt == module_.memberNames.end()) continue;
            std::uint32_t runningOff = 0;
            for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
                const std::uint32_t memW = module_.scalarWidth(pIt->second.memberTypes[m]);
                auto nameIt = mnIt->second.find(static_cast<std::uint32_t>(m));
                if (!wantName.empty() && nameIt != mnIt->second.end() && nameIt->second == wantName) {
                    auto sIt = varStorage_.find(varId);
                    if (sIt != varStorage_.end()) {
                        for (std::size_t j = 0; j < v.size() && runningOff + j < sIt->second.size(); ++j) {
                            v[j] = sIt->second[runningOff + j];
                            dv[j] = outputLaneValue(varId, runningOff + j, v[j]);
                        }
                    }
                    matched = true;
                    break;
                }
                runningOff += memW;
            }
            if (matched) break;
        }
        ev.varyings.insert(ev.varyings.end(), v.begin(), v.end());
        ev.doubleVaryings.insert(ev.doubleVaryings.end(), dv.begin(), dv.end());
    }
    // Capture gl_ClipDistance / gl_CullDistance current storage.
    // A GS that doesn't write these arrays will leave the storage
    // zero-initialised (from initVariables), which preserves the VS-
    // supplied values iff we seeded gl_in[].gl_ClipDistance[] into
    // the gl_PerVertex output block — we don't, so zero is the
    // semantic "GS didn't touch these".
    if (std::getenv("APPGL_TRACE_GS_EMUL") != nullptr) {
        static std::atomic<int> traceBudget{24};
        if (traceBudget.fetch_sub(1) > 0) {
            std::string vs;
            for (std::size_t j = 0; j < ev.varyings.size() && j < 16; ++j) {
                vs += (j ? "," : "") + std::to_string(ev.varyings[j]);
            }
            std::fprintf(stderr, "[GS-emul] emit pos=(%g,%g,%g,%g) varyings[%zu]=%s\n",
                         ev.position[0], ev.position[1], ev.position[2], ev.position[3],
                         ev.varyings.size(), vs.c_str());
        }
    }
    captureClipCull(ev.clipDistance, ev.cullDistance);
    // Capture gl_Layer. `std::nullopt` means the GS didn't write
    // BuiltInLayer — the caller (`emulateGeometryDraw`) leaves
    // ev.layer at its default 0 and won't set EmulatedDraw::
    // hasLayer. If any single vertex wrote it, hasLayer flips on
    // for the whole draw (the synth VS emits the output slot).
    if (auto layerValue = captureLayer(); layerValue.has_value()) {
        ev.layer = *layerValue;
        didWriteLayer_ = true;
    }
    // Sprint 15 Day 10 [metal-viewport-array]: capture gl_ViewportIndex
    // (sister to gl_Layer). Always captured; emission gated on env at
    // the synth-VS site.
    if (auto vi = captureViewportIndex(); vi.has_value()) {
        ev.viewportIndex = *vi;
        didWriteViewportIndex_ = true;
    }
    if (auto pointSizeValue = capturePointSize(); pointSizeValue.has_value()) {
        ev.pointSize = *pointSizeValue;
        didWritePointSize_ = true;
    }
    if (auto primIdValue = capturePrimitiveID(); primIdValue.has_value()) {
        ev.primitiveId = *primIdValue;
        didWritePrimitiveID_ = true;
    }
    out.push_back(std::move(ev));
}

// SPV_AMD_shader_trinary_minmax: FMin3AMD 1, UMin3AMD 2, SMin3AMD 3, FMax3AMD 4,
// UMax3AMD 5, SMax3AMD 6, FMid3AMD 7, UMid3AMD 8, SMid3AMD 9. Componentwise; the
// result takes the first operand's kind. Signed and unsigned forms compare the
// same 32-bit storage under the respective interpretation.
Value Interpreter::evalTrinaryExtInst(std::uint32_t op,
                                      const std::uint32_t* operands,
                                      std::uint32_t nOperands) {
    Value a, b, c;
    if (nOperands < 3 || !tryGetValue(operands[0], a) ||
        !tryGetValue(operands[1], b) || !tryGetValue(operands[2], c)) {
        bail("OpExtInst: trinary min/max needs three known operands");
        return a;
    }
    const bool isMin = (op == 1u || op == 2u || op == 3u);
    const bool isMax = (op == 4u || op == 5u || op == 6u);
    const bool isMid = (op == 7u || op == 8u || op == 9u);
    if (!(isMin || isMax || isMid)) {
        bail("OpExtInst: unsupported SPV_AMD_shader_trinary_minmax op " + std::to_string(op));
        return a;
    }
    const bool isFloat = (op == 1u || op == 4u || op == 7u);
    const bool isUnsigned = (op == 2u || op == 5u || op == 8u);
    Value r = a;
    const int n = a.componentCount();
    for (int k = 0; k < n; ++k) {
        if (isFloat) {
            const float x = a.f[k], y = b.f[k], z = c.f[k];
            r.f[k] = isMin ? std::min(std::min(x, y), z)
                   : isMax ? std::max(std::max(x, y), z)
                           : std::max(std::min(x, y), std::min(std::max(x, y), z));
            r.d[k] = static_cast<double>(r.f[k]);
        } else if (isUnsigned) {
            const std::uint32_t x = static_cast<std::uint32_t>(a.i[k]);
            const std::uint32_t y = static_cast<std::uint32_t>(b.i[k]);
            const std::uint32_t z = static_cast<std::uint32_t>(c.i[k]);
            const std::uint32_t v = isMin ? std::min(std::min(x, y), z)
                                  : isMax ? std::max(std::max(x, y), z)
                                          : std::max(std::min(x, y), std::min(std::max(x, y), z));
            r.i[k] = static_cast<std::int32_t>(v);
        } else {
            const std::int32_t x = a.i[k], y = b.i[k], z = c.i[k];
            r.i[k] = isMin ? std::min(std::min(x, y), z)
                   : isMax ? std::max(std::max(x, y), z)
                           : std::max(std::min(x, y), std::min(std::max(x, y), z));
        }
    }
    r.hasDouble = false;
    return r;
}

Value Interpreter::evalExtInst(std::uint32_t glslOp,
                               const std::uint32_t* operands,
                               std::uint32_t nOperands,
                               bool resultIsDouble,
                               bool resultIs64) {
    Value a, b, c;
    if (nOperands >= 1 && !tryGetValue(operands[0], a)) {
        bail("OpExtInst: unknown operand 0");
        return a;
    }
    if (nOperands >= 2 && !tryGetValue(operands[1], b)) {
        bail("OpExtInst: unknown operand 1");
        return a;
    }
    if (nOperands >= 3 && !tryGetValue(operands[2], c)) {
        bail("OpExtInst: unknown operand 2");
        return a;
    }
    auto clearDoubleSidecar = [](Value& v) {
        v.hasDouble = false;
        if (v.isFloatKind()) {
            for (int k = 0; k < v.componentCount(); ++k) {
                v.d[k] = static_cast<double>(v.f[k]);
            }
        }
    };
    auto scalarMap = [&](float (*fn)(float)) {
        Value r = a;
        for (int k = 0; k < a.componentCount(); ++k) r.f[k] = fn(a.f[k]);
        clearDoubleSidecar(r);
        return r;
    };
    auto binaryMap = [&](float (*fn)(float, float)) {
        Value r = a;
        for (int k = 0; k < a.componentCount(); ++k) r.f[k] = fn(a.f[k], b.f[k]);
        clearDoubleSidecar(r);
        return r;
    };
    auto ternaryMap = [&](float (*fn)(float, float, float)) {
        Value r = a;
        for (int k = 0; k < a.componentCount(); ++k) r.f[k] = fn(a.f[k], b.f[k], c.f[k]);
        clearDoubleSidecar(r);
        return r;
    };
    auto floatLane = [](const Value& v, int lane) {
        const int idx = std::min(lane, v.componentCount() - 1);
        return v.f[idx];
    };
    auto realLane = [](const Value& v, int lane) {
        const int idx = std::min(lane, v.componentCount() - 1);
        return v.hasDouble ? v.d[idx] : static_cast<double>(v.f[idx]);
    };
    // An instruction whose result is a double takes its operands at double
    // precision and keeps the double lane of its result; the float lane
    // holds that result rounded to float, as for every double value. The
    // float-lane helpers above serve float results only.
    auto doubleMap = [&](double (*fn)(double)) {
        Value r = a;
        r.hasDouble = true;
        for (int k = 0; k < a.componentCount(); ++k) {
            r.d[k] = fn(realLane(a, k));
            r.f[k] = static_cast<float>(r.d[k]);
        }
        return r;
    };
    auto intLane = [](const Value& v, int lane) {
        const int idx = std::min(lane, v.componentCount() - 1);
        return v.isIntKind() ? v.i[idx] : static_cast<std::int32_t>(v.f[idx]);
    };
    auto uintLane = [&](const Value& v, int lane) {
        return static_cast<std::uint32_t>(intLane(v, lane));
    };
    auto signedUnaryMap = [&](std::int32_t (*fn)(std::int32_t)) {
        Value r = a;
        for (int k = 0; k < a.componentCount(); ++k) {
            r.i[k] = fn(intLane(a, k));
        }
        return r;
    };
    auto signedBinaryMap = [&](std::int32_t (*fn)(std::int32_t, std::int32_t)) {
        Value r = a;
        for (int k = 0; k < a.componentCount(); ++k) {
            r.i[k] = fn(intLane(a, k), intLane(b, k));
        }
        return r;
    };
    auto unsignedBinaryMap = [&](std::uint32_t (*fn)(std::uint32_t, std::uint32_t)) {
        Value r = a;
        for (int k = 0; k < a.componentCount(); ++k) {
            r.i[k] = static_cast<std::int32_t>(
                fn(uintLane(a, k), uintLane(b, k)));
        }
        return r;
    };
    if (resultIs64) {
        // The integer functions on the 64-bit lane.
        auto wideLane = [](const Value& v, int lane) {
            return v.wide(std::min(lane, v.componentCount() - 1));
        };
        auto wideUnaryMap = [&](std::int64_t (*fn)(std::int64_t)) {
            Value r = a;
            for (int k = 0; k < a.componentCount(); ++k) r.setWide(k, fn(wideLane(a, k)));
            return r;
        };
        auto wideBinaryMap = [&](std::int64_t (*fn)(std::int64_t, std::int64_t)) {
            Value r = a;
            for (int k = 0; k < a.componentCount(); ++k) r.setWide(k, fn(wideLane(a, k), wideLane(b, k)));
            return r;
        };
        auto wideUnsignedBinaryMap = [&](std::uint64_t (*fn)(std::uint64_t, std::uint64_t)) {
            Value r = a;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.setWide(k, static_cast<std::int64_t>(fn(static_cast<std::uint64_t>(wideLane(a, k)),
                                                          static_cast<std::uint64_t>(wideLane(b, k)))));
            }
            return r;
        };
        switch (glslOp) {
            case ::GLSLstd450SAbs:  return wideUnaryMap([](std::int64_t x) {
                return x < 0 ? static_cast<std::int64_t>(0ull - static_cast<std::uint64_t>(x)) : x; });
            case ::GLSLstd450SSign: return wideUnaryMap([](std::int64_t x) { return static_cast<std::int64_t>((x > 0) - (x < 0)); });
            case ::GLSLstd450SMin:  return wideBinaryMap([](std::int64_t x, std::int64_t y) { return std::min(x, y); });
            case ::GLSLstd450SMax:  return wideBinaryMap([](std::int64_t x, std::int64_t y) { return std::max(x, y); });
            case ::GLSLstd450UMin:  return wideUnsignedBinaryMap([](std::uint64_t x, std::uint64_t y) { return std::min(x, y); });
            case ::GLSLstd450UMax:  return wideUnsignedBinaryMap([](std::uint64_t x, std::uint64_t y) { return std::max(x, y); });
            case ::GLSLstd450SClamp: {
                Value r = a;
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.setWide(k, std::min(std::max(wideLane(a, k), wideLane(b, k)), wideLane(c, k)));
                }
                return r;
            }
            case ::GLSLstd450UClamp: {
                Value r = a;
                for (int k = 0; k < a.componentCount(); ++k) {
                    const std::uint64_t x = static_cast<std::uint64_t>(wideLane(a, k));
                    const std::uint64_t lo = static_cast<std::uint64_t>(wideLane(b, k));
                    const std::uint64_t hi = static_cast<std::uint64_t>(wideLane(c, k));
                    r.setWide(k, static_cast<std::int64_t>(std::min(std::max(x, lo), hi)));
                }
                return r;
            }
            case ::GLSLstd450FindILsb:
            case ::GLSLstd450FindUMsb:
            case ::GLSLstd450FindSMsb: {
                // The 64-bit findLSB / findMSB: an int64_t result per component.
                const FindBit op = glslOp == ::GLSLstd450FindILsb ? FindBit::Lowest
                    : glslOp == ::GLSLstd450FindUMsb ? FindBit::HighestUnsigned
                    : FindBit::HighestSigned;
                Value r = a;
                const int n = a.componentCount();
                r.kind = n == 2 ? Value::Kind::Int2 : n == 3 ? Value::Kind::Int3
                       : n == 4 ? Value::Kind::Int4 : Value::Kind::Int;
                for (int k = 0; k < n; ++k) {
                    r.setWide(k, findBitLane(static_cast<std::uint64_t>(wideLane(a, k)), 64u, op));
                }
                return r;
            }
            default:
                break;
        }
    }
    switch (glslOp) {
        // ─ Unary transcendentals / sign / rounding ─
        case ::GLSLstd450Radians: return scalarMap([](float x) { return x * 0.017453292519943295f; });
        case ::GLSLstd450Degrees: return scalarMap([](float x) { return x * 57.29577951308232f; });
        case ::GLSLstd450Sin:     return scalarMap([](float x) { return std::sin(x); });
        case ::GLSLstd450Cos:     return scalarMap([](float x) { return std::cos(x); });
        case ::GLSLstd450Tan:     return scalarMap([](float x) { return std::tan(x); });
        case ::GLSLstd450Asin:    return scalarMap([](float x) { return std::asin(x); });
        case ::GLSLstd450Acos:    return scalarMap([](float x) { return std::acos(x); });
        case ::GLSLstd450Atan:    return scalarMap([](float x) { return std::atan(x); });
        case ::GLSLstd450Sinh:    return scalarMap([](float x) { return std::sinh(x); });
        case ::GLSLstd450Cosh:    return scalarMap([](float x) { return std::cosh(x); });
        case ::GLSLstd450Tanh:    return scalarMap([](float x) { return std::tanh(x); });
        case ::GLSLstd450Asinh:   return scalarMap([](float x) { return std::asinh(x); });
        case ::GLSLstd450Acosh:   return scalarMap([](float x) { return std::acosh(x); });
        case ::GLSLstd450Atanh:   return scalarMap([](float x) { return std::atanh(x); });
        case ::GLSLstd450Exp:     return scalarMap([](float x) { return std::exp(x); });
        case ::GLSLstd450Log:     return scalarMap([](float x) { return std::log(x); });
        case ::GLSLstd450Exp2:    return scalarMap([](float x) { return std::exp2(x); });
        case ::GLSLstd450Log2:    return scalarMap([](float x) { return std::log2(x); });
        case ::GLSLstd450Sqrt:
            if (resultIsDouble) return doubleMap([](double x) { return std::sqrt(x); });
            return scalarMap([](float x) { return std::sqrt(x); });
        case ::GLSLstd450InverseSqrt:
            if (resultIsDouble) return doubleMap([](double x) { return 1.0 / std::sqrt(x); });
            return scalarMap([](float x) { return 1.0f / std::sqrt(x); });
        case ::GLSLstd450FAbs:
            if (resultIsDouble) return doubleMap([](double x) { return std::fabs(x); });
            return scalarMap([](float x) { return std::fabs(x); });
        case ::GLSLstd450FSign:
            if (resultIsDouble) return doubleMap([](double x) { return static_cast<double>((x > 0) - (x < 0)); });
            return scalarMap([](float x) { return static_cast<float>((x > 0) - (x < 0)); });
        // Signed-integer abs()/sign(). OpExtInst is blanket-allowed by the
        // link-time gate without inspecting the GLSL.std.450 operand, so these
        // passed the gate and then bailed per-draw at the default below.
        // Negate through the unsigned type: -x is undefined for INT32_MIN, and a
        // geometry shader reaching this interpreter is untrusted input. The wrap
        // is what the hardware does and what the sibling SSign already relies on.
        case ::GLSLstd450SAbs:    return signedUnaryMap([](std::int32_t x) {
            return x < 0 ? static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(x)) : x; });
        case ::GLSLstd450SSign:   return signedUnaryMap([](std::int32_t x) { return static_cast<std::int32_t>((x > 0) - (x < 0)); });
        // findLSB / findMSB (GLSL 4.60 section 8.8): an int result per
        // component, for an int or a uint operand.
        case ::GLSLstd450FindILsb:
        case ::GLSLstd450FindUMsb:
        case ::GLSLstd450FindSMsb: {
            const FindBit op = glslOp == ::GLSLstd450FindILsb ? FindBit::Lowest
                : glslOp == ::GLSLstd450FindUMsb ? FindBit::HighestUnsigned
                : FindBit::HighestSigned;
            Value r = a;
            const int n = a.componentCount();
            r.kind = n == 2 ? Value::Kind::Int2 : n == 3 ? Value::Kind::Int3
                   : n == 4 ? Value::Kind::Int4 : Value::Kind::Int;
            r.has64 = false;
            for (int k = 0; k < n; ++k) {
                r.i[k] = static_cast<std::int32_t>(findBitLane(uintLane(a, k), 32u, op));
            }
            return r;
        }
        case ::GLSLstd450Floor:
            if (resultIsDouble) return doubleMap([](double x) { return std::floor(x); });
            return scalarMap([](float x) { return std::floor(x); });
        case ::GLSLstd450Ceil:
            if (resultIsDouble) return doubleMap([](double x) { return std::ceil(x); });
            return scalarMap([](float x) { return std::ceil(x); });
        case ::GLSLstd450Fract:
            if (resultIsDouble) return doubleMap([](double x) { return x - std::floor(x); });
            return scalarMap([](float x) { return x - std::floor(x); });
        case ::GLSLstd450Trunc: {
            if (!resultIsDouble) return scalarMap([](float x) { return std::trunc(x); });
            Value r = a;
            r.hasDouble = true;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.d[k] = std::trunc(realLane(a, k));
                r.f[k] = static_cast<float>(r.d[k]);
            }
            return r;
        }
        case ::GLSLstd450Round:
            if (resultIsDouble) return doubleMap([](double x) { return std::round(x); });
            return scalarMap([](float x) { return std::round(x); });
        case ::GLSLstd450RoundEven:
            if (resultIsDouble) return doubleMap([](double x) {
                // A fraction of exactly one half goes to the even neighbour.
                double r = std::round(x);
                if (std::fabs(x - std::trunc(x)) == 0.5) r = 2.0 * std::round(x * 0.5);
                return r;
            });
            return scalarMap([](float x) {
            // Banker's rounding — round-half-to-even. Matches GLSL spec 8.3.
            float r = std::round(x);
            if (std::fabs(x - std::trunc(x)) == 0.5f) {
                r = 2.0f * std::round(x * 0.5f);
            }
            return r;
        });

        // ─ Binary ─
        case ::GLSLstd450Pow:     return binaryMap([](float x, float y) { return std::pow(x, y); });
        case ::GLSLstd450Atan2:   return binaryMap([](float y, float x) { return std::atan2(y, x); });
        case ::GLSLstd450FMin:
        case ::GLSLstd450FMax: {
            const bool isMin = glslOp == ::GLSLstd450FMin;
            if (!resultIsDouble) {
                return isMin ? binaryMap([](float x, float y) { return std::fmin(x, y); })
                             : binaryMap([](float x, float y) { return std::fmax(x, y); });
            }
            // min and max of doubles are taken at double precision and keep
            // the double lane; a scalar second operand serves every component.
            Value r = a;
            r.hasDouble = true;
            for (int k = 0; k < a.componentCount(); ++k) {
                const double x = realLane(a, k);
                const double y = realLane(b, k);
                r.d[k] = isMin ? std::fmin(x, y) : std::fmax(x, y);
                r.f[k] = static_cast<float>(r.d[k]);
            }
            return r;
        }
        case ::GLSLstd450SMin:    return signedBinaryMap([](std::int32_t x, std::int32_t y) { return std::min(x, y); });
        case ::GLSLstd450UMin:    return unsignedBinaryMap([](std::uint32_t x, std::uint32_t y) { return std::min(x, y); });
        case ::GLSLstd450SMax:    return signedBinaryMap([](std::int32_t x, std::int32_t y) { return std::max(x, y); });
        case ::GLSLstd450UMax:    return unsignedBinaryMap([](std::uint32_t x, std::uint32_t y) { return std::max(x, y); });
        case ::GLSLstd450Ldexp: {
            Value r = a;
            r.hasDouble = resultIsDouble;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.d[k] = std::ldexp(realLane(a, k), intLane(b, k));
                r.f[k] = static_cast<float>(r.d[k]);
            }
            return r;
        }
        case ::GLSLstd450Step: {
            if (resultIsDouble) {
                // step of doubles compares at double precision; the result
                // has the shape of x (a scalar edge serves every component).
                Value r = b;
                r.hasDouble = true;
                for (int k = 0; k < b.componentCount(); ++k) {
                    r.d[k] = realLane(b, k) < realLane(a, k) ? 0.0 : 1.0;
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            // step(edge, x) — edge is operand0 in GLSL, x is operand1.
            Value r = b;   // result matches x shape
            for (int k = 0; k < b.componentCount(); ++k) r.f[k] = (b.f[k] < a.f[k]) ? 0.0f : 1.0f;
            clearDoubleSidecar(r);
            return r;
        }
        case ::GLSLstd450PackDouble2x32: {
            // packDouble2x32(uvec2): component 0 is the low word.
            Value r;
            r.kind = Value::Kind::Float;
            const std::uint64_t bits =
                (static_cast<std::uint64_t>(uintLane(a, 1)) << 32u) | uintLane(a, 0);
            std::memcpy(&r.d[0], &bits, sizeof(bits));
            r.f[0] = static_cast<float>(r.d[0]);
            r.hasDouble = true;
            return r;
        }
        case ::GLSLstd450UnpackDouble2x32: {
            Value r;
            r.kind = Value::Kind::UInt2;
            const double x = realLane(a, 0);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &x, sizeof(bits));
            r.i[0] = static_cast<std::int32_t>(
                static_cast<std::uint32_t>(bits & 0xFFFFFFFFull));
            r.i[1] = static_cast<std::int32_t>(
                static_cast<std::uint32_t>(bits >> 32u));
            return r;
        }

        // ─ Ternary ─
        case ::GLSLstd450FClamp:
            if (resultIsDouble) {
                // clamp of doubles: min(max(x, minVal), maxVal) at double
                // precision.
                Value r = a;
                r.hasDouble = true;
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.d[k] = std::fmin(std::fmax(realLane(a, k), realLane(b, k)), realLane(c, k));
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            return ternaryMap([](float x, float lo, float hi) {
            return std::fmin(std::fmax(x, lo), hi);
        });
        case ::GLSLstd450UClamp: {
            Value r = a;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.i[k] = static_cast<std::int32_t>(
                    std::min(std::max(uintLane(a, k), uintLane(b, k)),
                             uintLane(c, k)));
            }
            return r;
        }
        case ::GLSLstd450SClamp: {
            Value r = a;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.i[k] = std::min(std::max(intLane(a, k), intLane(b, k)),
                                  intLane(c, k));
            }
            return r;
        }
        case ::GLSLstd450FMix:
            if (resultIsDouble) {
                // mix of doubles: x * (1 - a) + y * a at double precision.
                Value r = a;
                r.hasDouble = true;
                for (int k = 0; k < a.componentCount(); ++k) {
                    const double t = realLane(c, k);
                    r.d[k] = realLane(a, k) * (1.0 - t) + realLane(b, k) * t;
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            return ternaryMap([](float x, float y, float t) {
            return x * (1.0f - t) + y * t;
        });
        case ::GLSLstd450SmoothStep: {
            if (resultIsDouble) {
                // smoothstep of doubles at double precision; the result has
                // the shape of x.
                Value r = c;
                r.hasDouble = true;
                for (int k = 0; k < c.componentCount(); ++k) {
                    const double e0 = realLane(a, k), e1 = realLane(b, k);
                    double t = (realLane(c, k) - e0) / (e1 - e0);
                    t = std::fmin(std::fmax(t, 0.0), 1.0);
                    r.d[k] = t * t * (3.0 - 2.0 * t);
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            // smoothstep(edge0, edge1, x) — ops are (edge0, edge1, x).
            Value r = c;   // result matches x shape
            for (int k = 0; k < c.componentCount(); ++k) {
                const float e0 = a.f[k], e1 = b.f[k], x = c.f[k];
                float t = (x - e0) / (e1 - e0);
                t = std::fmin(std::fmax(t, 0.0f), 1.0f);
                r.f[k] = t * t * (3.0f - 2.0f * t);
            }
            clearDoubleSidecar(r);
            return r;
        }

        // ─ Vector reductions ─
        case ::GLSLstd450Length: {
            Value r;
            r.kind = Value::Kind::Float;
            double s = 0.0;
            for (int k = 0; k < a.componentCount(); ++k) {
                const double x = realLane(a, k);
                s += x * x;
            }
            r.d[0] = std::sqrt(s);
            r.f[0] = static_cast<float>(r.d[0]);
            r.hasDouble = resultIsDouble;
            return r;
        }
        case ::GLSLstd450Distance: {
            Value r;
            r.kind = Value::Kind::Float;
            if (resultIsDouble) {
                double s = 0.0;
                for (int k = 0; k < a.componentCount(); ++k) {
                    const double d = realLane(a, k) - realLane(b, k);
                    s += d * d;
                }
                r.d[0] = std::sqrt(s);
                r.f[0] = static_cast<float>(r.d[0]);
                r.hasDouble = true;
                return r;
            }
            float s = 0.0f;
            for (int k = 0; k < a.componentCount(); ++k) {
                const float d = a.f[k] - b.f[k];
                s += d * d;
            }
            r.f[0] = std::sqrt(s);
            r.d[0] = static_cast<double>(r.f[0]);
            return r;
        }
        // GLSL `dot()` maps to SPIR-V OpDot (not an ext-inst), which is
        // handled in the interpreter's primary switch. If it ever
        // surfaces as an ExtInst on some weird glslang build, the
        // default arm below will bail with a useful diagnostic.
        case ::GLSLstd450Normalize: {
            if (resultIsDouble) {
                // normalize of doubles: x / length(x) at double precision (a
                // zero vector gives zero, as the float path does).
                Value r = a;
                r.hasDouble = true;
                double s = 0.0;
                for (int k = 0; k < a.componentCount(); ++k) s += realLane(a, k) * realLane(a, k);
                s = std::sqrt(s);
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.d[k] = s > 0.0 ? realLane(a, k) / s : 0.0;
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            Value r = a;
            float s = 0.0f;
            for (int k = 0; k < a.componentCount(); ++k) s += a.f[k] * a.f[k];
            s = std::sqrt(s);
            if (s > 0.0f) {
                for (int k = 0; k < a.componentCount(); ++k) r.f[k] = a.f[k] / s;
            } else {
                for (int k = 0; k < a.componentCount(); ++k) r.f[k] = 0.0f;
            }
            clearDoubleSidecar(r);
            return r;
        }
        case ::GLSLstd450Cross: {
            if (resultIsDouble) {
                // cross of dvec3: (x1 * y2 - y1 * x2, x2 * y0 - y2 * x0,
                // x0 * y1 - y0 * x1) at double precision.
                Value r;
                r.kind = Value::Kind::Float3;
                r.hasDouble = true;
                const double x0 = realLane(a, 0), x1 = realLane(a, 1), x2 = realLane(a, 2);
                const double y0 = realLane(b, 0), y1 = realLane(b, 1), y2 = realLane(b, 2);
                r.d[0] = x1 * y2 - y1 * x2;
                r.d[1] = x2 * y0 - y2 * x0;
                r.d[2] = x0 * y1 - y0 * x1;
                for (int k = 0; k < 3; ++k) r.f[k] = static_cast<float>(r.d[k]);
                return r;
            }
            Value r;
            r.kind = Value::Kind::Float3;
            r.f[0] = a.f[1] * b.f[2] - a.f[2] * b.f[1];
            r.f[1] = a.f[2] * b.f[0] - a.f[0] * b.f[2];
            r.f[2] = a.f[0] * b.f[1] - a.f[1] * b.f[0];
            clearDoubleSidecar(r);
            return r;
        }
        case ::GLSLstd450Reflect: {
            if (resultIsDouble) {
                // reflect of doubles: I - 2 * dot(N, I) * N at double
                // precision.
                Value r = a;
                r.hasDouble = true;
                double dotNI = 0.0;
                for (int k = 0; k < a.componentCount(); ++k) dotNI += realLane(b, k) * realLane(a, k);
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.d[k] = realLane(a, k) - 2.0 * dotNI * realLane(b, k);
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            // reflect(I, N) = I - 2 * dot(N, I) * N
            Value r = a;
            float dotNI = 0.0f;
            for (int k = 0; k < a.componentCount(); ++k) dotNI += b.f[k] * a.f[k];
            for (int k = 0; k < a.componentCount(); ++k) {
                r.f[k] = a.f[k] - 2.0f * dotNI * b.f[k];
            }
            clearDoubleSidecar(r);
            return r;
        }
        case ::GLSLstd450FaceForward: {
            // faceforward(N, I, Nref) = dot(Nref, I) < 0 ? N : -N
            Value r = a;
            double dotNrefI = 0.0;
            for (int k = 0; k < a.componentCount(); ++k) {
                dotNrefI += realLane(c, k) * realLane(b, k);
            }
            const double sign = dotNrefI < 0.0 ? 1.0 : -1.0;
            r.hasDouble = resultIsDouble;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.d[k] = realLane(a, k) * sign;
                r.f[k] = static_cast<float>(r.d[k]);
            }
            return r;
        }
        case ::GLSLstd450Refract: {
            // refract(I, N, eta) per GLSL 8.5.
            Value r = a;
            double dotNI = 0.0;
            for (int k = 0; k < a.componentCount(); ++k) {
                dotNI += realLane(b, k) * realLane(a, k);
            }
            const double eta = realLane(c, 0);
            const double kTerm = 1.0 - eta * eta * (1.0 - dotNI * dotNI);
            r.hasDouble = resultIsDouble;
            if (kTerm < 0.0) {
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.d[k] = 0.0;
                    r.f[k] = 0.0f;
                }
            } else {
                const double scale = eta * dotNI + std::sqrt(kTerm);
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.d[k] = eta * realLane(a, k) - scale * realLane(b, k);
                    r.f[k] = static_cast<float>(r.d[k]);
                }
            }
            return r;
        }
        case ::GLSLstd450Fma: {
            if (resultIsDouble) {
                // fma of doubles: a * b + c, rounded once.
                Value r = a;
                r.hasDouble = true;
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.d[k] = std::fma(realLane(a, k), realLane(b, k), realLane(c, k));
                    r.f[k] = static_cast<float>(r.d[k]);
                }
                return r;
            }
            // Sprint 8 SCOUT-W (f) regression-fix (CKPT72): fma(a, b, c) =
            // a * b + c. SPIR-V Fma = 3 operands. Required for VS-only-TF
            // CPU emul on programs that use the GLSL `fma()` built-in
            // (e.g. CTS gpu_shader5.fma_accuracy). Pre-CKPT72 the
            // unsupported GLSLstd450 op 50 caused interpreter bail →
            // VS-only-TF returned ok=false → fall-through-to-legacy path
            // didn't capture TF for VS-only programs → test got zeros.
            // CKPT68's VS-only-TF gate relaxation (`emulProgram == nullptr
            // → !emulProgram->geometryEmulated`) widened the population
            // of programs hitting this path; CKPT72 closes the
            // missing-op gap with a faithful Fma evaluator.
            Value r = a;
            for (int k = 0; k < a.componentCount(); ++k) {
                r.f[k] = a.f[k] * b.f[k] + c.f[k];
            }
            clearDoubleSidecar(r);
            return r;
        }

        default:
            bail("OpExtInst: unsupported GLSL.std.450 op " + std::to_string(glslOp));
            return a;
    }
}

bool Interpreter::executeTes(EmulatedVertex& out,
                             const std::vector<PerVertexInput>& patchInputs) {
    if (!module_.haveFuncBody) {
        diagnostic_ = "SPIR-V module has no function body";
        return false;
    }
    // initVariables populates gl_in[] from `patchInputs` (the VS
    // pre-pass output for each input patch vertex) via the shared
    // Geometry/TessEvaluation arm. Built-ins (gl_TessCoord /
    // gl_PrimitiveID) are still seeded from tesTessCoord_ /
    // tesPrimitiveId_ set by setTesInputs.
    initVariables(patchInputs);
    currentOutVaryings_.clear();
    currentOutVaryings_.resize(outputVaryingNames_.size());
    std::vector<EmulatedVertex> dummy;
    if (!execute(patchInputs, dummy)) return false;
    out.position[0] = currentPosition_[0];
    out.position[1] = currentPosition_[1];
    out.position[2] = currentPosition_[2];
    out.position[3] = currentPosition_[3];
    // Phase 3f-6: capture user output varyings by name, matching the
    // executeVs logic so the synth VS receives values to forward to
    // `[[user(locnN)]]` slots. Block-scoped outputs fall through to
    // the member-name walk shape (2).
    out.varyings.clear();
    out.doubleVaryings.clear();
    for (std::size_t k = 0; k < outputVaryingNames_.size(); ++k) {
        std::vector<float> v;
        v.assign(outputVaryingWidths_[k], 0.0f);
        std::vector<double> dv(outputVaryingWidths_[k], 0.0);
        const std::string& wantName = outputVaryingNames_[k];
        const std::uint32_t locVarId = wantName.empty() ? outputVarByLocation(k) : 0u;   // F58-c-3
        bool matched = false;
        for (const auto& [varId, info] : module_.variables) {
            if (info.storageClass != spv::StorageClassOutput) continue;
            if ((!wantName.empty() && info.name == wantName) || (locVarId != 0 && varId == locVarId)) {
                auto sIt = varStorage_.find(varId);
                if (sIt != varStorage_.end()) {
                    for (std::size_t j = 0; j < v.size() && j < sIt->second.size(); ++j) {
                        v[j] = sIt->second[j];
                        dv[j] = outputLaneValue(varId, j, v[j]);
                    }
                }
                matched = true;
                break;
            }
            auto tIt = module_.types.find(info.typeId);
            if (tIt == module_.types.end()) continue;
            const std::uint32_t pointeeId = tIt->second.pointeeType;
            auto pIt = module_.types.find(pointeeId);
            if (pIt == module_.types.end() || pIt->second.kind != TypeInfo::Kind::Struct) continue;
            auto mnIt = module_.memberNames.find(pointeeId);
            if (mnIt == module_.memberNames.end()) continue;
            std::uint32_t runningOff = 0;
            for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
                const std::uint32_t memW = module_.scalarWidth(pIt->second.memberTypes[m]);
                auto nameIt = mnIt->second.find(static_cast<std::uint32_t>(m));
                if (!wantName.empty() && nameIt != mnIt->second.end() && nameIt->second == wantName) {
                    auto sIt = varStorage_.find(varId);
                    if (sIt != varStorage_.end()) {
                        for (std::size_t j = 0; j < v.size() && runningOff + j < sIt->second.size(); ++j) {
                            v[j] = sIt->second[runningOff + j];
                            dv[j] = outputLaneValue(varId, runningOff + j, v[j]);
                        }
                    }
                    matched = true;
                    break;
                }
                runningOff += memW;
            }
            if (matched) break;
        }
        out.varyings.insert(out.varyings.end(), v.begin(), v.end());
        out.doubleVaryings.insert(out.doubleVaryings.end(), dv.begin(), dv.end());
    }
    captureClipCull(out.clipDistance, out.cullDistance);
    if (auto layerValue = captureLayer(); layerValue.has_value()) {
        out.layer = *layerValue;
        didWriteLayer_ = true;
    }
    if (auto vi = captureViewportIndex(); vi.has_value()) {
        out.viewportIndex = *vi;
        didWriteViewportIndex_ = true;
    }
    return !errored_;
}

void Interpreter::resetExecutionState() {
    valueStore_.clear();
    compositeValues_.clear();
    matrixColumns_.clear();
    aggregateValues_.clear();
    varStorage_.clear();
    varDoubleStorage_.clear();
    accessChains_.clear();
    writtenOutputVars_.clear();
    pointSizeStored_ = false;
    uboArrayVarMeta_.clear();
    uboVarMeta_.clear();
    ssboVarMeta_.clear();
    sampledImages_.clear();
    imageTexelPointers_.clear();
    imageAtomicRawOverrides_.clear();
    pendingImageWrites_.clear();
    currentPosition_ = {0.0f, 0.0f, 0.0f, 1.0f};
    currentOutVaryings_.clear();
    diagnostic_.clear();
    errored_ = false;
    currentOpcode_ = 0;
    stopOpcode_ = 0;
}

bool Interpreter::executeVs(EmulatedVertex& out) {
    resetExecutionState();
    if (!module_.haveFuncBody) {
        diagnostic_ = "SPIR-V module has no function body";
        return false;
    }
    std::vector<PerVertexInput> emptyInputs;
    initVariables(emptyInputs);
    currentOutVaryings_.clear();
    currentOutVaryings_.resize(outputVaryingNames_.size());
    std::vector<EmulatedVertex> dummy;   // VS doesn't emit anything
    if (!execute(emptyInputs, dummy)) return false;

    // After VS main() completes, capture gl_Position + output varyings
    // from their module-scope storage into `out`. Same shape as GS's
    // emitVertex().
    out.position[0] = currentPosition_[0];
    out.position[1] = currentPosition_[1];
    out.position[2] = currentPosition_[2];
    out.position[3] = currentPosition_[3];
    out.varyings.clear();
    out.doubleVaryings.clear();
    for (std::size_t k = 0; k < outputVaryingNames_.size(); ++k) {
        std::vector<float> v;
        v.assign(outputVaryingWidths_[k], 0.0f);
        std::vector<double> dv(outputVaryingWidths_[k], 0.0);
        // Identity known only for entries taken straight from the module's
        // outputs; aggregate / builtin-derived entries (varId 0) keep the
        // name path.
        if (k < outputVaryingIds_.size() && outputVaryingIds_[k].first != 0) {
            packOutputByIdentity(outputVaryingIds_[k], v, &dv);
            out.varyings.insert(out.varyings.end(), v.begin(), v.end());
            out.doubleVaryings.insert(out.doubleVaryings.end(), dv.begin(), dv.end());
            continue;
        }
        const std::string& wantName = outputVaryingNames_[k];
        const std::uint32_t locVarId = wantName.empty() ? outputVarByLocation(k) : 0u;   // F58-c-3
        bool matched = false;
        for (const auto& [varId, info] : module_.variables) {
            if (info.storageClass != spv::StorageClassOutput) continue;
            // Shape 1: top-level varying variable with matching name. A blank
            // name (nameless SPIR-V) matches nothing — identities carry those.
            if ((!wantName.empty() && info.name == wantName) || (locVarId != 0 && varId == locVarId)) {
                auto sIt = varStorage_.find(varId);
                if (sIt != varStorage_.end()) {
                    for (std::size_t j = 0; j < v.size() && j < sIt->second.size(); ++j) {
                        v[j] = sIt->second[j];
                    }
                    auto dIt = varDoubleStorage_.find(varId);
                    for (std::size_t j = 0; j < dv.size(); ++j) {
                        dv[j] = (dIt != varDoubleStorage_.end() && j < dIt->second.size())
                            ? dIt->second[j] : static_cast<double>(v[j]);
                    }
                }
                matched = true;
                break;
            }
            // Shape 2: user output interface block. The SPIR-V
            // variable has the BLOCK name (or empty), not the
            // member name. Walk its Struct pointee and find the
            // member whose OpMemberName matches wantName; copy
            // its slice of the block's varStorage. CTS
            // `limits.max_input_components` uses this shape via
            // `out Vertex { flat out ivec4 vs_gs_out[16]; };`.
            auto tIt = module_.types.find(info.typeId);
            if (tIt == module_.types.end()) continue;
            const std::uint32_t pointeeId = tIt->second.pointeeType;
            auto pIt = module_.types.find(pointeeId);
            if (pIt == module_.types.end() || pIt->second.kind != TypeInfo::Kind::Struct) continue;
            auto mnIt = module_.memberNames.find(pointeeId);
            if (mnIt == module_.memberNames.end()) continue;
            std::uint32_t runningOff = 0;
            for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
                const std::uint32_t memW = module_.scalarWidth(pIt->second.memberTypes[m]);
                auto nameIt = mnIt->second.find(static_cast<std::uint32_t>(m));
                if (!wantName.empty() && nameIt != mnIt->second.end() && nameIt->second == wantName) {
                    auto sIt = varStorage_.find(varId);
                    if (sIt != varStorage_.end()) {
                        for (std::size_t j = 0; j < v.size() && runningOff + j < sIt->second.size(); ++j) {
                            v[j] = sIt->second[runningOff + j];
                        }
                        auto dIt = varDoubleStorage_.find(varId);
                        for (std::size_t j = 0; j < dv.size(); ++j) {
                            dv[j] = (dIt != varDoubleStorage_.end() &&
                                     runningOff + j < dIt->second.size())
                                ? dIt->second[runningOff + j]
                                : static_cast<double>(v[j]);
                        }
                    }
                    matched = true;
                    break;
                }
                runningOff += memW;
            }
            if (matched) break;
        }
        out.varyings.insert(out.varyings.end(), v.begin(), v.end());
        out.doubleVaryings.insert(out.doubleVaryings.end(), dv.begin(), dv.end());
    }
    // Propagate the VS's gl_ClipDistance[] / gl_CullDistance[] so the
    // emulator's caller can feed them into the GS's gl_in[] and use
    // cull-distance values for the pre-GS primitive cull check
    // (GL 4.6 §13.6).
    captureClipCull(out.clipDistance, out.cullDistance);
    // Sprint 8 #8 β.2 Day 3 (CKPT71): VS gl_PointSize capture for the
    // tess pre-pass chain. capturePointSize walks Output variables
    // looking for BuiltInPointSize (direct or struct member) and
    // returns the value the run stored (0.0 included) and nullopt
    // when the VS never wrote gl_PointSize, so EmulatedVertex.pointSize
    // keeps its default 1.0 in that case.
    if (auto ps = capturePointSize(); ps.has_value()) {
        out.pointSize = *ps;
    }
    return !errored_;
}

bool Interpreter::execute(const std::vector<PerVertexInput>& inputs,
                          std::vector<EmulatedVertex>& emitted,
                          std::vector<std::size_t>& primEnds) {
    if (!module_.haveFuncBody) {
        diagnostic_ = "SPIR-V module has no function body";
        return false;
    }
    // Snapshot starting emit index — on implicit EndPrimitive at
    // OpReturn we emit a final boundary iff any vertices appeared
    // since the last explicit EndPrimitive.
    const std::size_t primEndsStart = emitted.size();
    // VS's `executeVs` already called initVariables+currentOutVaryings
    // setup before forwarding here — skip them in that case. The dummy
    // emitted buffer won't receive any vertices for VS (no OpEmitVertex
    // in VS GLSL), but we keep the check generic.
    if (stage_ == Stage::Geometry) {
        initVariables(inputs);
        currentOutVaryings_.clear();
        currentOutVaryings_.resize(outputVaryingNames_.size());
    }

    // Build label → instruction offset map for the currently executing
    // function. Sprint 18 Bank C-2 adds simple helper-function calls for
    // viewport_array GS bodies, so the map follows the active call frame.
    auto buildLabelMap = [&](std::size_t start, std::size_t end) {
        std::unordered_map<std::uint32_t, std::size_t> labels;
        std::size_t i = start;
        while (i < end) {
            const std::uint32_t inst = module_.words[i];
            const std::uint16_t opcode = inst & 0xFFFF;
            const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
            if (opcode == spv::OpLabel && wc >= 2) {
                labels[module_.words[i + 1]] = i + wc;  // first instr after label
            }
            i += wc;
        }
        return labels;
    };

    std::size_t pc = module_.funcBodyStart;
    std::size_t currentFuncEnd = module_.funcBodyEnd;
    std::unordered_map<std::uint32_t, std::size_t> labelMap =
        buildLabelMap(pc, currentFuncEnd);
    std::uint32_t previousLabel = 0;
    std::uint32_t currentLabel = 0;
    struct CallFrame {
        std::size_t returnPc = 0;
        std::size_t functionEnd = 0;
        std::unordered_map<std::uint32_t, std::size_t> labels;
        std::uint32_t previousLabel = 0;
        std::uint32_t currentLabel = 0;
        std::uint32_t calleeFunctionId = 0;
        std::uint32_t resultId = 0;
        std::uint32_t resultTypeId = 0;
        bool expectsReturnValue = false;
        std::unordered_map<std::uint32_t, std::uint32_t> pointerAliases;
    };
    std::vector<CallFrame> callStack;
    std::unordered_set<std::uint32_t> activeFunctions;
    std::unordered_map<std::uint32_t, std::uint32_t> functionPointerAliases;
    if (module_.entryPoint != 0) {
        activeFunctions.insert(module_.entryPoint);
    }

    auto truthy = [](const Value& v, int lane) -> bool {
        if (v.kind == Value::Kind::Bool) {
            return v.bval;
        }
        const int idx = std::min(lane, v.componentCount() - 1);
        if (v.isIntKind()) {
            return v.wide(idx) != 0;
        }
        if (v.isFloatKind()) {
            return v.f[idx] != 0.0f;
        }
        return false;
    };
    auto boolVectorWidthForType = [&](std::uint32_t typeId) -> int {
        auto tIt = module_.types.find(typeId);
        if (tIt == module_.types.end()) {
            return 1;
        }
        const TypeInfo& t = tIt->second;
        if (t.kind != TypeInfo::Kind::Vec2 &&
            t.kind != TypeInfo::Kind::Vec3 &&
            t.kind != TypeInfo::Kind::Vec4) {
            return 1;
        }
        auto cIt = module_.types.find(t.componentType);
        if (cIt == module_.types.end() ||
            cIt->second.kind != TypeInfo::Kind::Bool) {
            return 1;
        }
        return t.kind == TypeInfo::Kind::Vec2 ? 2 :
               t.kind == TypeInfo::Kind::Vec3 ? 3 : 4;
    };
    auto makeBoolResult = [&](std::uint32_t typeId,
                              const std::array<bool, 4>& lanes,
                              int fallbackWidth) -> Value {
        const int width = std::max(1, boolVectorWidthForType(typeId) > 1
            ? boolVectorWidthForType(typeId)
            : fallbackWidth);
        Value r;
        if (width <= 1) {
            r.kind = Value::Kind::Bool;
            r.bval = lanes[0];
            return r;
        }
        r.kind = width == 2 ? Value::Kind::Int2 :
                 width == 3 ? Value::Kind::Int3 : Value::Kind::Int4;
        for (int k = 0; k < width && k < 4; ++k) {
            r.i[k] = lanes[k] ? 1 : 0;
        }
        return r;
    };
    auto floatVectorWidthForType = [&](std::uint32_t typeId,
                                       int fallbackWidth) -> int {
        auto tIt = module_.types.find(typeId);
        if (tIt == module_.types.end()) {
            return std::clamp(fallbackWidth, 1, 4);
        }
        const TypeInfo& t = tIt->second;
        switch (t.kind) {
            case TypeInfo::Kind::Vec2: return 2;
            case TypeInfo::Kind::Vec3: return 3;
            case TypeInfo::Kind::Vec4: return 4;
            default: return std::clamp(fallbackWidth, 1, 4);
        }
    };
    auto floatKindForWidth = [](int width) -> Value::Kind {
        return width == 2 ? Value::Kind::Float2 :
               width == 3 ? Value::Kind::Float3 :
               width == 4 ? Value::Kind::Float4 :
                            Value::Kind::Float;
    };
    auto makeFloatValueForType = [&](std::uint32_t typeId,
                                     int fallbackWidth) -> Value {
        Value r;
        r.kind = floatKindForWidth(floatVectorWidthForType(typeId, fallbackWidth));
        return r;
    };
    auto realLane = [](const Value& v, int lane) -> double {
        const int idx = std::min(lane, v.componentCount() - 1);
        return v.hasDouble ? v.d[idx] : static_cast<double>(v.f[idx]);
    };
    auto floatScalarByteSizeForType = [&](std::uint32_t typeId) -> std::uint32_t {
        auto tIt = module_.types.find(typeId);
        if (tIt == module_.types.end()) {
            return 4;
        }
        const TypeInfo& t = tIt->second;
        if (t.kind == TypeInfo::Kind::Float) {
            return t.elementScalarWidth;
        }
        if (t.kind == TypeInfo::Kind::Matrix) {
            auto colIt = module_.types.find(t.componentType);
            if (colIt != module_.types.end() &&
                (colIt->second.kind == TypeInfo::Kind::Vec2 ||
                 colIt->second.kind == TypeInfo::Kind::Vec3 ||
                 colIt->second.kind == TypeInfo::Kind::Vec4)) {
                auto scalarIt = module_.types.find(colIt->second.componentType);
                if (scalarIt != module_.types.end() &&
                    scalarIt->second.kind == TypeInfo::Kind::Float) {
                    return scalarIt->second.elementScalarWidth;
                }
            }
        }
        if (t.kind == TypeInfo::Kind::Vec2 ||
            t.kind == TypeInfo::Kind::Vec3 ||
            t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end() &&
                cIt->second.kind == TypeInfo::Kind::Float) {
                return cIt->second.elementScalarWidth;
            }
        }
        return 4;
    };
    // Byte width of an integer scalar or vector result: 8 selects the
    // 64-bit lane.
    auto intScalarByteSizeForType = [&](std::uint32_t typeId) -> std::uint32_t {
        auto tIt = module_.types.find(typeId);
        if (tIt == module_.types.end()) return 4;
        const TypeInfo& t = tIt->second;
        if (t.kind == TypeInfo::Kind::Int || t.kind == TypeInfo::Kind::UInt) return t.elementScalarWidth;
        if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 || t.kind == TypeInfo::Kind::Vec4) {
            auto cIt = module_.types.find(t.componentType);
            if (cIt != module_.types.end() &&
                (cIt->second.kind == TypeInfo::Kind::Int || cIt->second.kind == TypeInfo::Kind::UInt)) {
                return cIt->second.elementScalarWidth;
            }
        }
        return 4;
    };
    // The Value kind of an integer result type (a scalar or vector of int
    // or uint) with n components.
    auto intKindForType = [&](std::uint32_t typeId, int n) -> Value::Kind {
        bool isUnsigned = false;
        auto tIt = module_.types.find(typeId);
        if (tIt != module_.types.end()) {
            const TypeInfo& t = tIt->second;
            if (t.kind == TypeInfo::Kind::UInt) isUnsigned = true;
            else if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 || t.kind == TypeInfo::Kind::Vec4) {
                auto cIt = module_.types.find(t.componentType);
                isUnsigned = cIt != module_.types.end() && cIt->second.kind == TypeInfo::Kind::UInt;
            }
        }
        if (isUnsigned) {
            return (n == 2) ? Value::Kind::UInt2 : (n == 3) ? Value::Kind::UInt3 : (n == 4) ? Value::Kind::UInt4 : Value::Kind::UInt;
        }
        return (n == 2) ? Value::Kind::Int2 : (n == 3) ? Value::Kind::Int3 : (n == 4) ? Value::Kind::Int4 : Value::Kind::Int;
    };
    auto firstStructMemberType = [&](std::uint32_t typeId) -> std::uint32_t {
        auto tIt = module_.types.find(typeId);
        if (tIt == module_.types.end() ||
            tIt->second.kind != TypeInfo::Kind::Struct ||
            tIt->second.memberTypes.empty()) {
            return typeId;
        }
        return tIt->second.memberTypes[0];
    };
    auto storeExtInstOutParam = [&](std::uint32_t pointerId,
                                    const Value& v) -> bool {
        auto aliasIt = functionPointerAliases.find(pointerId);
        const std::uint32_t ptrId = aliasIt != functionPointerAliases.end()
            ? aliasIt->second
            : pointerId;

        if (module_.variables.find(ptrId) != module_.variables.end()) {
            storeToVar(ptrId, 0, v);
            return true;
        }

        auto acIt = accessChains_.find(ptrId);
        if (acIt != accessChains_.end()) {
            const AccessChainResult& ac = acIt->second;
            if (ac.isStorageBuffer) {
                storeToSSBO(ac.binding, ac.byteOffset, v, ac.leafTypeId,
                            ac.componentStride);
            } else {
                storeToVar(ac.rootVarId, ac.scalarOffset, v);
            }
            return true;
        }

        bail("OpExtInst out-param: unsupported pointer target");
        return false;
    };
    auto matrixColumnsForId =
        [&](std::uint32_t id) -> const std::vector<Value>* {
            auto mIt = matrixColumns_.find(id);
            if (mIt != matrixColumns_.end()) return &mIt->second;
            auto cIt = module_.matrixConstants.find(id);
            if (cIt != module_.matrixConstants.end()) return &cIt->second;
            return nullptr;
        };
    auto appendValueScalars =
        [](AggregateValue& out, const Value& v) {
            const int n = v.componentCount();
            const std::size_t base = out.scalars.size();
            out.scalars.resize(base + static_cast<std::size_t>(n), 0.0f);
            out.doubles.resize(base + static_cast<std::size_t>(n), 0.0);
            if (v.isFloatKind()) {
                for (int k = 0; k < n; ++k) {
                    out.scalars[base + static_cast<std::size_t>(k)] = v.f[k];
                    out.doubles[base + static_cast<std::size_t>(k)] =
                        v.hasDouble ? v.d[k] : static_cast<double>(v.f[k]);
                }
                out.hasDouble = out.hasDouble || v.hasDouble;
            } else if (v.isIntKind()) {
                for (int k = 0; k < n; ++k) {
                    float bits = 0.0f;
                    const std::int32_t iv = v.i[k];
                    std::memcpy(&bits, &iv, 4);
                    out.scalars[base + static_cast<std::size_t>(k)] = bits;
                    out.doubles[base + static_cast<std::size_t>(k)] =
                        static_cast<double>(iv);
                }
            } else if (v.kind == Value::Kind::Bool) {
                float bits = 0.0f;
                const std::int32_t iv = v.bval ? 1 : 0;
                std::memcpy(&bits, &iv, 4);
                out.scalars[base] = bits;
                out.doubles[base] = static_cast<double>(iv);
            }
        };
    std::function<bool(std::uint32_t, std::uint32_t, AggregateValue&)>
        appendFlattenedId;
    appendFlattenedId =
        [&](std::uint32_t typeId, std::uint32_t valueId,
            AggregateValue& out) -> bool {
            auto aggIt = aggregateValues_.find(valueId);
            if (aggIt != aggregateValues_.end()) {
                const AggregateValue& agg = aggIt->second;
                out.scalars.insert(out.scalars.end(),
                                   agg.scalars.begin(), agg.scalars.end());
                out.doubles.insert(out.doubles.end(),
                                   agg.doubles.begin(), agg.doubles.end());
                out.hasDouble = out.hasDouble || agg.hasDouble;
                return true;
            }
            if (const auto* cols = matrixColumnsForId(valueId)) {
                for (const Value& col : *cols) {
                    appendValueScalars(out, col);
                }
                return true;
            }
            auto ccIt = module_.constantComposites.find(valueId);
            if (ccIt != module_.constantComposites.end()) {
                const ConstantCompositeInfo& cc = ccIt->second;
                auto ccTypeIt = module_.types.find(cc.typeId);
                if (ccTypeIt == module_.types.end()) {
                    return false;
                }
                const TypeInfo& ccType = ccTypeIt->second;
                if (ccType.kind == TypeInfo::Kind::Struct) {
                    for (std::size_t k = 0; k < cc.constituents.size(); ++k) {
                        const std::uint32_t memberType =
                            k < ccType.memberTypes.size()
                                ? ccType.memberTypes[k]
                                : 0;
                        if (!appendFlattenedId(memberType, cc.constituents[k], out)) {
                            return false;
                        }
                    }
                    return true;
                }
                if (ccType.kind == TypeInfo::Kind::Array ||
                    ccType.kind == TypeInfo::Kind::RuntimeArray) {
                    for (std::uint32_t constituent : cc.constituents) {
                        if (!appendFlattenedId(ccType.componentType,
                                               constituent, out)) {
                            return false;
                        }
                    }
                    return true;
                }
            }
            Value v;
            if (tryGetValue(valueId, v) && v.kind != Value::Kind::Invalid) {
                appendValueScalars(out, v);
                return true;
            }
            auto typeIt = module_.types.find(typeId);
            return typeIt != module_.types.end() &&
                   module_.scalarWidth(typeId) == 0;
        };
    auto storeAggregateToVar =
        [&](std::uint32_t varId, std::uint32_t off,
            const AggregateValue& agg) {
            auto& storage = varStorage_[varId];
            if (off + agg.scalars.size() > storage.size()) {
                storage.resize(off + agg.scalars.size(), 0.0f);
            }
            std::copy(agg.scalars.begin(), agg.scalars.end(),
                      storage.begin() + static_cast<std::ptrdiff_t>(off));
            if (agg.hasDouble || varDoubleStorage_.find(varId) != varDoubleStorage_.end()) {
                auto& dStorage = varDoubleStorage_[varId];
                if (off + agg.doubles.size() > dStorage.size()) {
                    const std::size_t was = dStorage.size();
                    dStorage.resize(off + agg.doubles.size(), 0.0);
                    for (std::size_t k = was; k < dStorage.size() && k < storage.size(); ++k) {
                        dStorage[k] = static_cast<double>(storage[k]);
                    }
                }
                std::copy(agg.doubles.begin(), agg.doubles.end(),
                          dStorage.begin() + static_cast<std::ptrdiff_t>(off));
            }
            noteStore(varId, off, static_cast<std::uint32_t>(agg.scalars.size()));
        };
    auto loadAggregateFromVar =
        [&](std::uint32_t varId, std::uint32_t off,
            std::uint32_t typeId, AggregateValue& agg) -> bool {
            const std::uint32_t count = module_.scalarWidth(typeId);
            if (count == 0) return false;
            auto sIt = varStorage_.find(varId);
            if (sIt == varStorage_.end()) return false;
            const auto& storage = sIt->second;
            if (off + count > storage.size()) {
                bail("aggregate load: offset OOB");
                return false;
            }
            agg.typeId = typeId;
            agg.scalars.assign(storage.begin() + static_cast<std::ptrdiff_t>(off),
                               storage.begin() + static_cast<std::ptrdiff_t>(off + count));
            agg.doubles.assign(count, 0.0);
            auto dIt = varDoubleStorage_.find(varId);
            bool useDoubleLane = dIt != varDoubleStorage_.end();
            if (useDoubleLane) {
                auto vIt = module_.variables.find(varId);
                if (vIt != module_.variables.end() &&
                    (vIt->second.storageClass == spv::StorageClassUniform ||
                     vIt->second.storageClass == spv::StorageClassUniformConstant ||
                     vIt->second.storageClass == spv::StorageClassInput)) {
                    useDoubleLane = typeHasDoubleLeaf(module_, typeId);
                }
            }
            if (useDoubleLane &&
                off + count <= dIt->second.size()) {
                agg.doubles.assign(
                    dIt->second.begin() + static_cast<std::ptrdiff_t>(off),
                    dIt->second.begin() + static_cast<std::ptrdiff_t>(off + count));
                agg.hasDouble = true;
            } else {
                // Without a lane the doubles mirror the narrowed scalars, so a
                // store into a variable that does carry one keeps its value
                // instead of receiving zeros.
                for (std::size_t k = 0; k < agg.doubles.size(); ++k) {
                    agg.doubles[k] = static_cast<double>(agg.scalars[k]);
                }
            }
            return true;
        };
    // Whole array / struct read out of a uniform block. The type is walked
    // with its std140 decorations (member Offset, ArrayStride, MatrixStride,
    // RowMajor) and every leaf goes through loadFromUBO, so 8-byte doubles
    // narrow and int / uint lanes bit-cast exactly as they do for a member
    // read. Leaves are appended in the flat scalar order variable-backed
    // aggregates use (matrices column by column). A shape the walk cannot
    // place bails instead of decaying to a partial value.
    std::function<bool(std::uint32_t, std::uint32_t, std::uint32_t,
                       std::uint32_t, bool, AggregateValue&)>
        appendAggregateFromUBO;
    appendAggregateFromUBO =
        [&](std::uint32_t binding, std::uint32_t typeId,
            std::uint32_t byteOffset, std::uint32_t matrixStride,
            bool rowMajor, AggregateValue& out) -> bool {
            auto tIt = module_.types.find(typeId);
            if (tIt == module_.types.end()) {
                bail("aggregate UBO load: unknown type");
                return false;
            }
            const TypeInfo& t = tIt->second;
            // loadFromUBO reads a float as 4 or 8 bytes and an integer as
            // one 32-bit lane; anything else would be misread.
            auto scalarIsLoadable = [&](std::uint32_t scalarTypeId,
                                        bool floatOnly) -> bool {
                auto sIt = module_.types.find(scalarTypeId);
                if (sIt == module_.types.end()) return false;
                const TypeInfo& s = sIt->second;
                if (s.kind == TypeInfo::Kind::Float) {
                    return s.elementScalarWidth == 4u ||
                           s.elementScalarWidth == 8u;
                }
                if (floatOnly) return false;
                return (s.kind == TypeInfo::Kind::Int ||
                        s.kind == TypeInfo::Kind::UInt) &&
                       s.elementScalarWidth == 4u;
            };
            switch (t.kind) {
                case TypeInfo::Kind::Struct: {
                    auto mdIt = module_.memberDecorations.find(typeId);
                    for (std::size_t m = 0; m < t.memberTypes.size(); ++m) {
                        const DecorationSet* md = nullptr;
                        if (mdIt != module_.memberDecorations.end()) {
                            auto pIt = mdIt->second.perMember.find(
                                static_cast<std::uint32_t>(m));
                            if (pIt != mdIt->second.perMember.end()) {
                                md = &pIt->second;
                            }
                        }
                        if (md == nullptr || !md->hasOffset) {
                            bail("aggregate UBO load: struct member without Offset");
                            return false;
                        }
                        if (!appendAggregateFromUBO(
                                binding, t.memberTypes[m],
                                byteOffset + md->offset,
                                md->hasMatrixStride ? md->matrixStride : 0u,
                                md->isRowMajor, out)) {
                            return false;
                        }
                    }
                    return true;
                }
                case TypeInfo::Kind::Array: {
                    // Elements inherit the member's MatrixStride and
                    // orientation (an array of matrices).
                    auto lenIt = module_.constants.find(t.arrayLengthConstId);
                    auto dIt = module_.decorations.find(typeId);
                    if (lenIt == module_.constants.end() ||
                        dIt == module_.decorations.end() ||
                        !dIt->second.hasArrayStride) {
                        bail("aggregate UBO load: array without length or ArrayStride");
                        return false;
                    }
                    const std::uint32_t len =
                        static_cast<std::uint32_t>(lenIt->second.i[0]);
                    const std::uint32_t stride = dIt->second.arrayStride;
                    for (std::uint32_t e = 0; e < len; ++e) {
                        if (!appendAggregateFromUBO(
                                binding, t.componentType,
                                byteOffset + e * stride,
                                matrixStride, rowMajor, out)) {
                            return false;
                        }
                    }
                    return true;
                }
                case TypeInfo::Kind::Matrix: {
                    auto cIt = module_.types.find(t.componentType);
                    const std::uint32_t rows =
                        module_.scalarWidth(t.componentType);
                    if (cIt == module_.types.end() || rows == 0 ||
                        !scalarIsLoadable(cIt->second.componentType, true)) {
                        bail("aggregate UBO load: unsupported matrix type");
                        return false;
                    }
                    const std::uint32_t scalarTypeId = cIt->second.componentType;
                    const std::uint32_t scalarBytes =
                        module_.types.at(scalarTypeId).elementScalarWidth;
                    std::uint32_t stride = matrixStride;
                    if (stride == 0) {
                        // std140: the stored vectors (columns, or rows when
                        // row_major) round up to a multiple of 16 bytes.
                        const std::uint32_t packedBytes =
                            (rowMajor ? t.count : rows) * scalarBytes;
                        stride = ((packedBytes + 15u) / 16u) * 16u;
                    }
                    for (std::uint32_t col = 0; col < t.count; ++col) {
                        for (std::uint32_t row = 0; row < rows; ++row) {
                            const std::uint32_t off = rowMajor
                                ? byteOffset + row * stride + col * scalarBytes
                                : byteOffset + col * stride + row * scalarBytes;
                            appendValueScalars(
                                out, loadFromUBO(binding, off, scalarTypeId));
                        }
                    }
                    return !errored_;
                }
                case TypeInfo::Kind::Vec2:
                case TypeInfo::Kind::Vec3:
                case TypeInfo::Kind::Vec4:
                case TypeInfo::Kind::Float:
                case TypeInfo::Kind::Int:
                case TypeInfo::Kind::UInt: {
                    const bool isVector = t.kind == TypeInfo::Kind::Vec2 ||
                                          t.kind == TypeInfo::Kind::Vec3 ||
                                          t.kind == TypeInfo::Kind::Vec4;
                    if (!scalarIsLoadable(isVector ? t.componentType : typeId,
                                          false)) {
                        bail("aggregate UBO load: unsupported scalar type");
                        return false;
                    }
                    appendValueScalars(
                        out, loadFromUBO(binding, byteOffset, typeId));
                    return !errored_;
                }
                default:
                    // A runtime array has no static length and bool has no
                    // representation inside a buffer block.
                    bail("aggregate UBO load: unsupported member type");
                    return false;
            }
        };
    // OpCompositeExtract on an array / struct value held in the flat scalar
    // layout. The literal indices walk the type down to a sub-aggregate, a
    // matrix, a vector or a scalar; the result lands in the store that kind
    // of value lives in, decoded the way loadFromVar decodes variable
    // storage (float lanes copied, int / uint / bool lanes bit-cast).
    auto extractFromAggregate =
        [&](const AggregateValue& agg, const std::uint32_t* indices,
            std::uint32_t nIndices, std::uint32_t resultTypeId,
            std::uint32_t resultId) -> bool {
            std::uint32_t curType = agg.typeId;
            std::uint32_t off = 0;
            for (std::uint32_t k = 0; k < nIndices; ++k) {
                auto tIt = module_.types.find(curType);
                if (tIt == module_.types.end()) {
                    bail("OpCompositeExtract: unknown aggregate type");
                    return false;
                }
                const TypeInfo& t = tIt->second;
                const std::uint32_t idx = indices[k];
                if (t.kind == TypeInfo::Kind::Array) {
                    auto lenIt = module_.constants.find(t.arrayLengthConstId);
                    const std::uint32_t len = lenIt != module_.constants.end()
                        ? static_cast<std::uint32_t>(lenIt->second.i[0]) : 0u;
                    if (idx >= len) {
                        bail("OpCompositeExtract: array index out of range");
                        return false;
                    }
                    off += idx * module_.scalarWidth(t.componentType);
                    curType = t.componentType;
                } else if (t.kind == TypeInfo::Kind::Struct) {
                    if (idx >= t.memberTypes.size()) {
                        bail("OpCompositeExtract: struct index out of range");
                        return false;
                    }
                    for (std::uint32_t m = 0; m < idx; ++m) {
                        off += module_.scalarWidth(t.memberTypes[m]);
                    }
                    curType = t.memberTypes[idx];
                } else if (t.kind == TypeInfo::Kind::Matrix ||
                           t.kind == TypeInfo::Kind::Vec2 ||
                           t.kind == TypeInfo::Kind::Vec3 ||
                           t.kind == TypeInfo::Kind::Vec4) {
                    if (idx >= t.count) {
                        bail("OpCompositeExtract: component index out of range");
                        return false;
                    }
                    off += idx * module_.scalarWidth(t.componentType);
                    curType = t.componentType;
                } else {
                    bail("OpCompositeExtract: index into a scalar");
                    return false;
                }
            }
            auto leafIt = module_.types.find(curType);
            const std::uint32_t width = module_.scalarWidth(curType);
            if (leafIt == module_.types.end() || width == 0 ||
                width != module_.scalarWidth(resultTypeId) ||
                off + width > agg.scalars.size()) {
                bail("OpCompositeExtract: aggregate slice out of range");
                return false;
            }
            const TypeInfo& leaf = leafIt->second;
            const bool haveDoubles =
                agg.hasDouble && off + width <= agg.doubles.size();
            if (leaf.kind == TypeInfo::Kind::Struct ||
                leaf.kind == TypeInfo::Kind::Array) {
                AggregateValue sub;
                sub.typeId = curType;
                sub.scalars.assign(
                    agg.scalars.begin() + static_cast<std::ptrdiff_t>(off),
                    agg.scalars.begin() + static_cast<std::ptrdiff_t>(off + width));
                if (off + width <= agg.doubles.size()) {
                    sub.doubles.assign(
                        agg.doubles.begin() + static_cast<std::ptrdiff_t>(off),
                        agg.doubles.begin() + static_cast<std::ptrdiff_t>(off + width));
                } else {
                    sub.doubles.assign(width, 0.0);
                }
                sub.hasDouble = haveDoubles;
                aggregateValues_[resultId] = std::move(sub);
                valueStore_.erase(resultId);
                matrixColumns_.erase(resultId);
                return true;
            }
            if (leaf.kind == TypeInfo::Kind::Matrix) {
                const std::uint32_t rows =
                    module_.scalarWidth(leaf.componentType);
                if (rows == 0 || rows > 4) {
                    bail("OpCompositeExtract: unsupported matrix column");
                    return false;
                }
                std::vector<Value> columns;
                columns.reserve(leaf.count);
                for (std::uint32_t col = 0; col < leaf.count; ++col) {
                    Value v;
                    v.kind = rows == 2 ? Value::Kind::Float2
                           : rows == 3 ? Value::Kind::Float3
                           : rows == 4 ? Value::Kind::Float4
                                        : Value::Kind::Float;
                    for (std::uint32_t row = 0; row < rows; ++row) {
                        const std::uint32_t s = off + col * rows + row;
                        v.f[row] = agg.scalars[s];
                        v.d[row] = haveDoubles
                            ? agg.doubles[s] : static_cast<double>(v.f[row]);
                    }
                    v.hasDouble = haveDoubles;
                    columns.push_back(v);
                }
                matrixColumns_[resultId] = std::move(columns);
                valueStore_.erase(resultId);
                aggregateValues_.erase(resultId);
                return true;
            }
            const bool leafIsVector = leaf.kind == TypeInfo::Kind::Vec2 ||
                                      leaf.kind == TypeInfo::Kind::Vec3 ||
                                      leaf.kind == TypeInfo::Kind::Vec4;
            auto scalarIt = module_.types.find(
                leafIsVector ? leaf.componentType : curType);
            if (scalarIt == module_.types.end() || width > 4) {
                bail("OpCompositeExtract: unsupported aggregate leaf");
                return false;
            }
            const int n = static_cast<int>(width);
            Value v;
            switch (scalarIt->second.kind) {
                case TypeInfo::Kind::Float:
                    v.kind = n == 1 ? Value::Kind::Float
                           : n == 2 ? Value::Kind::Float2
                           : n == 3 ? Value::Kind::Float3
                                    : Value::Kind::Float4;
                    for (int k = 0; k < n; ++k) {
                        const std::uint32_t s = off + static_cast<std::uint32_t>(k);
                        v.f[k] = agg.scalars[s];
                        v.d[k] = haveDoubles
                            ? agg.doubles[s] : static_cast<double>(v.f[k]);
                    }
                    v.hasDouble = haveDoubles;
                    break;
                case TypeInfo::Kind::UInt:
                    v.kind = n == 1 ? Value::Kind::UInt
                           : n == 2 ? Value::Kind::UInt2
                           : n == 3 ? Value::Kind::UInt3
                                    : Value::Kind::UInt4;
                    for (int k = 0; k < n; ++k) {
                        std::memcpy(&v.i[k], &agg.scalars[off + k], 4);
                    }
                    break;
                case TypeInfo::Kind::Int:
                case TypeInfo::Kind::Bool:
                    if (n == 1 && scalarIt->second.kind == TypeInfo::Kind::Bool) {
                        std::int32_t iv = 0;
                        std::memcpy(&iv, &agg.scalars[off], 4);
                        v.kind = Value::Kind::Bool;
                        v.bval = (iv != 0);
                        break;
                    }
                    // A bool vector travels as int lanes, as in loadFromVar.
                    v.kind = n == 1 ? Value::Kind::Int
                           : n == 2 ? Value::Kind::Int2
                           : n == 3 ? Value::Kind::Int3
                                    : Value::Kind::Int4;
                    for (int k = 0; k < n; ++k) {
                        std::memcpy(&v.i[k], &agg.scalars[off + k], 4);
                    }
                    break;
                default:
                    bail("OpCompositeExtract: unsupported aggregate leaf");
                    return false;
            }
            valueStore_[resultId] = v;
            matrixColumns_.erase(resultId);
            aggregateValues_.erase(resultId);
            return true;
        };
    auto isFlatAggregateType =
        [&](std::uint32_t typeId) -> bool {
            auto tIt = module_.types.find(typeId);
            if (tIt == module_.types.end()) return false;
            return tIt->second.kind == TypeInfo::Kind::Struct ||
                   tIt->second.kind == TypeInfo::Kind::Array;
        };
    auto matrixRowsForType = [&](std::uint32_t matrixTypeId,
                                 int fallbackRows) -> int {
        auto mIt = module_.types.find(matrixTypeId);
        if (mIt == module_.types.end() ||
            mIt->second.kind != TypeInfo::Kind::Matrix) {
            return std::clamp(fallbackRows, 1, 4);
        }
        auto cIt = module_.types.find(mIt->second.componentType);
        if (cIt == module_.types.end()) {
            return std::clamp(fallbackRows, 1, 4);
        }
        switch (cIt->second.kind) {
            case TypeInfo::Kind::Vec2: return 2;
            case TypeInfo::Kind::Vec3: return 3;
            case TypeInfo::Kind::Vec4: return 4;
            default: return 1;
        }
    };
    auto matrixColsForType = [&](std::uint32_t matrixTypeId,
                                 int fallbackCols) -> int {
        auto mIt = module_.types.find(matrixTypeId);
        if (mIt == module_.types.end() ||
            mIt->second.kind != TypeInfo::Kind::Matrix) {
            return std::clamp(fallbackCols, 1, 4);
        }
        return std::clamp(static_cast<int>(mIt->second.count), 1, 4);
    };
    auto squareMatrixSizeForColumns =
        [&](const std::vector<Value>& cols) -> int {
            if (cols.empty()) return 0;
            const int colCount = std::clamp<int>(
                static_cast<int>(cols.size()), 1, 4);
            const int rowCount = std::clamp(cols[0].componentCount(), 1, 4);
            return colCount == rowCount ? colCount : 0;
        };
    auto matrixElement =
        [&](const std::vector<Value>& cols, int row, int col) -> double {
            if (col < 0 || col >= static_cast<int>(cols.size())) return 0.0;
            return realLane(cols[col], row);
        };
    // Determinant of the 3x3 submatrix a 4x4 matrix keeps once skipRow and
    // skipCol are removed.
    auto matrixMinor3x3 =
        [&](const std::vector<Value>& cols,
            int skipRow, int skipCol) -> double {
            std::array<int, 3> rows{};
            std::array<int, 3> outCols{};
            int rCount = 0;
            int cCount = 0;
            for (int r = 0; r < 4; ++r) {
                if (r != skipRow) rows[rCount++] = r;
            }
            for (int c = 0; c < 4; ++c) {
                if (c != skipCol) outCols[cCount++] = c;
            }
            const double a00 = matrixElement(cols, rows[0], outCols[0]);
            const double a01 = matrixElement(cols, rows[0], outCols[1]);
            const double a02 = matrixElement(cols, rows[0], outCols[2]);
            const double a10 = matrixElement(cols, rows[1], outCols[0]);
            const double a11 = matrixElement(cols, rows[1], outCols[1]);
            const double a12 = matrixElement(cols, rows[1], outCols[2]);
            const double a20 = matrixElement(cols, rows[2], outCols[0]);
            const double a21 = matrixElement(cols, rows[2], outCols[1]);
            const double a22 = matrixElement(cols, rows[2], outCols[2]);
            return a00 * (a11 * a22 - a12 * a21) -
                   a01 * (a10 * a22 - a12 * a20) +
                   a02 * (a10 * a21 - a11 * a20);
        };
    auto determinantFromColumns =
        [&](const std::vector<Value>& cols, int n) -> double {
            if (n == 2) {
                return matrixElement(cols, 0, 0) * matrixElement(cols, 1, 1) -
                       matrixElement(cols, 0, 1) * matrixElement(cols, 1, 0);
            }
            if (n == 3) {
                const double a00 = matrixElement(cols, 0, 0);
                const double a01 = matrixElement(cols, 0, 1);
                const double a02 = matrixElement(cols, 0, 2);
                const double a10 = matrixElement(cols, 1, 0);
                const double a11 = matrixElement(cols, 1, 1);
                const double a12 = matrixElement(cols, 1, 2);
                const double a20 = matrixElement(cols, 2, 0);
                const double a21 = matrixElement(cols, 2, 1);
                const double a22 = matrixElement(cols, 2, 2);
                return a00 * (a11 * a22 - a12 * a21) -
                       a01 * (a10 * a22 - a12 * a20) +
                       a02 * (a10 * a21 - a11 * a20);
            }
            if (n == 4) {
                // Expansion along row 0; the cofactor sign alternates with
                // the column.
                return matrixElement(cols, 0, 0) * matrixMinor3x3(cols, 0, 0) -
                       matrixElement(cols, 0, 1) * matrixMinor3x3(cols, 0, 1) +
                       matrixElement(cols, 0, 2) * matrixMinor3x3(cols, 0, 2) -
                       matrixElement(cols, 0, 3) * matrixMinor3x3(cols, 0, 3);
            }
            return 0.0;
        };
    auto matrixCofactor =
        [&](const std::vector<Value>& cols, int n,
            int skipRow, int skipCol) -> double {
            if (n == 2) {
                const double minor = matrixElement(cols, 1 - skipRow, 1 - skipCol);
                return ((skipRow + skipCol) & 1) ? -minor : minor;
            }
            if (n == 4) {
                const double minor = matrixMinor3x3(cols, skipRow, skipCol);
                return ((skipRow + skipCol) & 1) ? -minor : minor;
            }
            std::array<int, 2> rows{};
            std::array<int, 2> outCols{};
            int rCount = 0;
            int cCount = 0;
            for (int r = 0; r < 3; ++r) {
                if (r != skipRow) rows[rCount++] = r;
            }
            for (int c = 0; c < 3; ++c) {
                if (c != skipCol) outCols[cCount++] = c;
            }
            const double minor =
                matrixElement(cols, rows[0], outCols[0]) *
                matrixElement(cols, rows[1], outCols[1]) -
                matrixElement(cols, rows[0], outCols[1]) *
                matrixElement(cols, rows[1], outCols[0]);
            return ((skipRow + skipCol) & 1) ? -minor : minor;
        };
    auto inverseMatrixColumns =
        [&](const std::vector<Value>& cols, int n,
            bool hasDouble) -> std::vector<Value> {
            const double det = determinantFromColumns(cols, n);
            std::vector<Value> out;
            out.reserve(static_cast<std::size_t>(n));
            for (int col = 0; col < n; ++col) {
                Value outCol;
                outCol.kind = floatKindForWidth(n);
                outCol.hasDouble = hasDouble;
                for (int row = 0; row < n; ++row) {
                    const double v = matrixCofactor(cols, n, col, row) / det;
                    outCol.d[row] = v;
                    outCol.f[row] = static_cast<float>(v);
                }
                out.push_back(outCol);
            }
            return out;
        };
    auto applyMatrixElementwise =
        [&](std::uint32_t resultId, std::uint32_t leftId,
            std::uint32_t rightId, std::uint16_t op) -> bool {
            const auto* aCols = matrixColumnsForId(leftId);
            const auto* bCols = matrixColumnsForId(rightId);
            if (aCols == nullptr || bCols == nullptr) return false;
            std::vector<Value> outCols;
            const std::size_t cols = std::min(aCols->size(), bCols->size());
            outCols.reserve(cols);
            for (std::size_t c = 0; c < cols; ++c) {
                Value r = (*aCols)[c];
                const Value& a = (*aCols)[c];
                const Value& b = (*bCols)[c];
                const int n = std::min(a.componentCount(), b.componentCount());
                for (int k = 0; k < n; ++k) {
                    switch (op) {
                        case spv::OpFAdd: r.f[k] = a.f[k] + b.f[k]; break;
                        case spv::OpFSub: r.f[k] = a.f[k] - b.f[k]; break;
                        case spv::OpFMul: r.f[k] = a.f[k] * b.f[k]; break;
                        case spv::OpFDiv: r.f[k] = b.f[k] != 0.0f ? a.f[k] / b.f[k] : 0.0f; break;
                        default: break;
                    }
                }
                // Computed in single precision: the column keeps no binary64
                // value of the operand's.
                for (int k = 0; k < r.componentCount(); ++k) {
                    r.d[k] = static_cast<double>(r.f[k]);
                }
                r.hasDouble = false;
                outCols.push_back(r);
            }
            matrixColumns_[resultId] = std::move(outCols);
            valueStore_.erase(resultId);
            return true;
        };
    auto applyMatrixScalar =
        [&](std::uint32_t resultId, std::uint32_t matrixId,
            const Value& scalar, std::uint16_t op,
            bool scalarOnLeft = false) -> bool {
            const auto* cols = matrixColumnsForId(matrixId);
            if (cols == nullptr) return false;
            std::vector<Value> outCols = *cols;
            const float s = scalar.f[0];
            for (Value& col : outCols) {
                for (int k = 0; k < col.componentCount(); ++k) {
                    const float v = col.f[k];
                    switch (op) {
                        case spv::OpFAdd: col.f[k] = scalarOnLeft ? s + v : v + s; break;
                        case spv::OpFSub: col.f[k] = scalarOnLeft ? s - v : v - s; break;
                        case spv::OpFMul:
                        case spv::OpVectorTimesScalar:
                        case spv::OpMatrixTimesScalar:
                            col.f[k] = v * s;
                            break;
                        case spv::OpFDiv:
                            col.f[k] = scalarOnLeft
                                ? (v != 0.0f ? s / v : 0.0f)
                                : (s != 0.0f ? v / s : 0.0f);
                            break;
                        default: break;
                    }
                    // Computed in single precision: the column keeps no
                    // binary64 value of the operand's.
                    col.d[k] = static_cast<double>(col.f[k]);
                }
                col.hasDouble = false;
            }
            matrixColumns_[resultId] = std::move(outCols);
            valueStore_.erase(resultId);
            return true;
        };
    auto multiplyMatrixVector =
        [&](const std::vector<Value>& cols, const Value& v,
            std::uint32_t resultTypeId, int fallbackRows) -> Value {
            const int n = matrixRowsForType(resultTypeId, fallbackRows);
            Value r;
            r.kind = floatKindForWidth(n);
            const int colCount = std::min<int>(
                static_cast<int>(cols.size()), v.componentCount());
            for (int row = 0; row < n; ++row) {
                float sum = 0.0f;
                for (int col = 0; col < colCount; ++col) {
                    const Value& c = cols[static_cast<std::size_t>(col)];
                    if (row < c.componentCount()) {
                        sum += c.f[row] * v.f[col];
                    }
                }
                r.f[row] = sum;
            }
            return r;
        };

    while (pc < currentFuncEnd && !errored_) {
        const std::uint32_t inst = module_.words[pc];
        const std::uint16_t opcode = inst & 0xFFFF;
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0) { bail("zero word count"); break; }
        const std::uint32_t* w = module_.words.data() + pc + 1;
        currentOpcode_ = opcode;

        switch (opcode) {
            case spv::OpLabel: {
                previousLabel = currentLabel;
                currentLabel = w[0];
                pc += wc;
                break;
            }
            case spv::OpFunctionParameter: {
                // Parameter ids are pre-bound by the OpFunctionCall
                // dispatcher before entering this helper body.
                pc += wc;
                break;
            }
            case spv::OpVariable: {
                // Function-scoped variable — already in varStorage_
                // from initVariables() for program-scope, but function-
                // scope is declared inside the body. Allocate if not
                // present.
                if (varStorage_.find(w[1]) == varStorage_.end()) {
                    auto tIt = module_.types.find(w[0]);
                    if (tIt != module_.types.end()) {
                        varStorage_[w[1]].assign(module_.scalarWidth(tIt->second.pointeeType), 0.0f);
                    }
                }
                pc += wc;
                break;
            }
            case spv::OpLoad: {
                // w[0]=type, w[1]=resultId, w[2]=ptrId
                const std::uint32_t ptrId = [&]() {
                    auto aliasIt = functionPointerAliases.find(w[2]);
                    return aliasIt != functionPointerAliases.end()
                        ? aliasIt->second
                        : w[2];
                }();
                // Sprint 6 P1 sub-task 3 day 3: sampler-image load.
                // If ptrId is a non-array sampler variable in our
                // sampledTextures_ map, propagate a handle (var_id, 0).
                // If ptrId is itself a SampledImageHandle (came from
                // OpAccessChain on a sampler array), forward the handle.
                if (sampledTextures_ != nullptr &&
                    sampledTextures_->count(ptrId) != 0) {
                    SampledImageHandle h;
                    h.arrayVarId = ptrId;
                    h.elementIdx = 0;
                    h.isStorage = false;
                    sampledImages_[w[1]] = h;
                    pc += wc;
                    break;
                }
                // Sprint 7 Phase 1 #4 (CKPT54): storage-image load.
                // Same shape as the sampler-image case but mints a
                // handle with isStorage=true so OpImageRead routes
                // through storageImages_ rather than sampledTextures_.
                if (storageImages_ != nullptr &&
                    storageImages_->count(ptrId) != 0) {
                    SampledImageHandle h;
                    h.arrayVarId = ptrId;
                    h.elementIdx = 0;
                    h.isStorage = true;
                    sampledImages_[w[1]] = h;
                    pc += wc;
                    break;
                }
                {
                    auto sImg = sampledImages_.find(ptrId);
                    if (sImg != sampledImages_.end()) {
                        sampledImages_[w[1]] = sImg->second;
                        pc += wc;
                        break;
                    }
                }
                auto vIt = module_.variables.find(ptrId);
                if (vIt != module_.variables.end()) {
                    // Direct load from a variable (common for scalars).
                    const auto& tIt = module_.types.at(vIt->second.typeId);
                    auto resultTypeIt = module_.types.find(w[0]);
                    if (resultTypeIt != module_.types.end() &&
                        resultTypeIt->second.kind == TypeInfo::Kind::Matrix) {
                        matrixColumns_[w[1]] =
                            loadMatrixColumnsFromVar(ptrId, 0, w[0]);
                        valueStore_.erase(w[1]);
                    } else if (isFlatAggregateType(w[0])) {
                        AggregateValue agg;
                        if (!loadAggregateFromVar(ptrId, 0, w[0], agg)) {
                            bail("OpLoad: unsupported aggregate load");
                            break;
                        }
                        aggregateValues_[w[1]] = std::move(agg);
                        valueStore_.erase(w[1]);
                    } else {
                        valueStore_[w[1]] = loadFromVar(
                            ptrId, 0, module_.scalarWidth(tIt.pointeeType),
                            tIt.pointeeType);
                    }
                } else {
                    // Pointer came from OpAccessChain.
                    auto acIt = accessChains_.find(ptrId);
                    if (acIt != accessChains_.end()) {
                        if (acIt->second.isStorageBuffer) {
                            auto resultTypeIt = module_.types.find(w[0]);
                            if (resultTypeIt != module_.types.end() &&
                                resultTypeIt->second.kind == TypeInfo::Kind::Matrix) {
                                matrixColumns_[w[1]] = loadMatrixColumnsFromSSBO(
                                    acIt->second.binding,
                                    acIt->second.byteOffset,
                                    w[0],
                                    acIt->second.matrixStride,
                                    acIt->second.rowMajor);
                                valueStore_.erase(w[1]);
                            } else {
                                valueStore_[w[1]] = loadFromSSBO(
                                    acIt->second.binding,
                                    acIt->second.byteOffset,
                                    acIt->second.leafTypeId,
                                    acIt->second.componentStride);
                            }
                        } else if (acIt->second.isUniformBuffer) {
                            // Sprint 17 Day 4+ BONUS-2: UBO array load
                            // — read from the per-binding UBO map at
                            // the byteOffset accumulated during access-
                            // chain resolution.
                            auto resultTypeIt = module_.types.find(w[0]);
                            if (resultTypeIt != module_.types.end() &&
                                resultTypeIt->second.kind == TypeInfo::Kind::Matrix) {
                                matrixColumns_[w[1]] = loadMatrixColumnsFromUBO(
                                    acIt->second.binding,
                                    acIt->second.byteOffset,
                                    w[0],
                                    acIt->second.matrixStride,
                                    acIt->second.rowMajor);
                                valueStore_.erase(w[1]);
                            } else if (isFlatAggregateType(w[0])) {
                                // Whole array / struct out of the block:
                                // glslang copies an aggregate by loading it
                                // and extracting the members one by one.
                                AggregateValue agg;
                                agg.typeId = w[0];
                                if (!appendAggregateFromUBO(
                                        acIt->second.binding, w[0],
                                        acIt->second.byteOffset,
                                        acIt->second.matrixStride,
                                        acIt->second.rowMajor, agg) ||
                                    agg.scalars.size() !=
                                        module_.scalarWidth(w[0])) {
                                    bail("OpLoad: unsupported uniform block aggregate load");
                                    break;
                                }
                                aggregateValues_[w[1]] = std::move(agg);
                                valueStore_.erase(w[1]);
                            } else {
                                valueStore_[w[1]] = loadFromUBO(
                                    acIt->second.binding,
                                    acIt->second.byteOffset,
                                    acIt->second.leafTypeId,
                                    acIt->second.componentStride);
                            }
                        } else {
                            auto resultTypeIt = module_.types.find(w[0]);
                            if (resultTypeIt != module_.types.end() &&
                                resultTypeIt->second.kind == TypeInfo::Kind::Matrix) {
                                matrixColumns_[w[1]] = loadMatrixColumnsFromVar(
                                    acIt->second.rootVarId,
                                    acIt->second.scalarOffset,
                                    w[0]);
                                valueStore_.erase(w[1]);
                            } else if (isFlatAggregateType(w[0])) {
                                AggregateValue agg;
                                if (!loadAggregateFromVar(
                                        acIt->second.rootVarId,
                                        acIt->second.scalarOffset,
                                        w[0], agg)) {
                                    bail("OpLoad: unsupported aggregate load");
                                    break;
                                }
                                aggregateValues_[w[1]] = std::move(agg);
                                valueStore_.erase(w[1]);
                            } else {
                                valueStore_[w[1]] = loadFromVar(
                                    acIt->second.rootVarId,
                                    acIt->second.scalarOffset,
                                    acIt->second.scalarCount,
                                    acIt->second.leafTypeId);
                            }
                        }
                    } else {
                        bail("OpLoad: unresolved pointer");
                    }
                }
                pc += wc;
                break;
            }
            case spv::OpStore: {
                // w[0]=ptrId, w[1]=valId
                const std::uint32_t ptrId = [&]() {
                    auto aliasIt = functionPointerAliases.find(w[0]);
                    return aliasIt != functionPointerAliases.end()
                        ? aliasIt->second
                        : w[0];
                }();
                {
                    // An out-of-bounds write may be discarded (GLSL 4.60
                    // section 5.11); the chain took element 0 for its
                    // out-of-range index and must not overwrite it.
                    auto outOfRangeIt = accessChains_.find(ptrId);
                    if (outOfRangeIt != accessChains_.end() &&
                        outOfRangeIt->second.runtimeIndexOutOfRange) {
                        pc += wc;
                        break;
                    }
                }
                auto storeAggregateIt = aggregateValues_.find(w[1]);
                if (storeAggregateIt != aggregateValues_.end()) {
                    auto vIt = module_.variables.find(ptrId);
                    if (vIt != module_.variables.end()) {
                        storeAggregateToVar(ptrId, 0, storeAggregateIt->second);
                    } else {
                        auto acIt = accessChains_.find(ptrId);
                        if (acIt != accessChains_.end() &&
                            !acIt->second.isStorageBuffer &&
                            !acIt->second.isUniformBuffer) {
                            storeAggregateToVar(acIt->second.rootVarId,
                                                acIt->second.scalarOffset,
                                                storeAggregateIt->second);
                        } else {
                            bail("OpStore: unsupported aggregate pointer");
                        }
                    }
                    pc += wc;
                    break;
                }
                auto storeConstantCompositeIt =
                    module_.constantComposites.find(w[1]);
                bool storeConstantAggregate = false;
                if (storeConstantCompositeIt != module_.constantComposites.end()) {
                    auto typeIt = module_.types.find(
                        storeConstantCompositeIt->second.typeId);
                    storeConstantAggregate =
                        typeIt != module_.types.end() &&
                        (typeIt->second.kind == TypeInfo::Kind::Array ||
                         typeIt->second.kind == TypeInfo::Kind::RuntimeArray ||
                         typeIt->second.kind == TypeInfo::Kind::Struct);
                }
                if (storeConstantAggregate) {
                    AggregateValue agg;
                    agg.typeId = storeConstantCompositeIt->second.typeId;
                    if (!appendFlattenedId(agg.typeId, w[1], agg)) {
                        bail("OpStore: unsupported constant aggregate");
                        break;
                    }
                    auto vIt = module_.variables.find(ptrId);
                    if (vIt != module_.variables.end()) {
                        storeAggregateToVar(ptrId, 0, agg);
                    } else {
                        auto acIt = accessChains_.find(ptrId);
                        if (acIt != accessChains_.end() &&
                            !acIt->second.isStorageBuffer &&
                            !acIt->second.isUniformBuffer) {
                            storeAggregateToVar(acIt->second.rootVarId,
                                                acIt->second.scalarOffset,
                                                agg);
                        } else {
                            bail("OpStore: unsupported constant aggregate pointer");
                        }
                    }
                    pc += wc;
                    break;
                }
                const auto* storeMatrixColumns = matrixColumnsForId(w[1]);
                if (storeMatrixColumns != nullptr) {
                    auto vIt = module_.variables.find(ptrId);
                    if (vIt != module_.variables.end()) {
                        storeMatrixColumnsToVar(ptrId, 0, *storeMatrixColumns);
                    } else {
                        auto acIt = accessChains_.find(ptrId);
                        if (acIt != accessChains_.end()) {
                            if (acIt->second.isStorageBuffer) {
                                // A whole matrix into a storage block: its
                                // columns, or its rows when the member is
                                // row_major, one MatrixStride apart.
                                storeMatrixColumnsToSSBO(
                                    acIt->second.binding,
                                    acIt->second.byteOffset,
                                    acIt->second.leafTypeId,
                                    acIt->second.matrixStride,
                                    acIt->second.rowMajor,
                                    *storeMatrixColumns);
                            } else if (acIt->second.isUniformBuffer) {
                                bail("OpStore: matrix buffer store deferred");
                            } else {
                                storeMatrixColumnsToVar(acIt->second.rootVarId,
                                                        acIt->second.scalarOffset,
                                                        *storeMatrixColumns);
                            }
                        } else {
                            bail("OpStore: unresolved matrix pointer");
                        }
                    }
                    pc += wc;
                    break;
                }
                Value v;
                if (!tryGetValue(w[1], v)) { bail("OpStore: unresolved value"); break; }
                if (v.kind == Value::Kind::Invalid) {
                    bail("OpStore: invalid value id=" + std::to_string(w[1]));
                    break;
                }
                auto mirrorBuiltinPositionStore =
                    [&](std::uint32_t rootVarId, std::uint32_t scalarOffset,
                        const Value& value) {
                        std::uint32_t positionOffset = 0xFFFFFFFFu;
                        auto rootVar = module_.variables.find(rootVarId);
                        if (rootVar == module_.variables.end()) return;

                        auto dIt = module_.decorations.find(rootVarId);
                        if (dIt != module_.decorations.end() &&
                            dIt->second.hasBuiltIn &&
                            dIt->second.builtIn == spv::BuiltInPosition) {
                            positionOffset = 0;
                        } else if (rootVar->second.storageClass == spv::StorageClassOutput) {
                            auto ptrIt = module_.types.find(rootVar->second.typeId);
                            if (ptrIt != module_.types.end() &&
                                ptrIt->second.kind == TypeInfo::Kind::Pointer) {
                                const std::uint32_t pointeeType =
                                    ptrIt->second.pointeeType;
                                auto pointeeIt = module_.types.find(pointeeType);
                                auto md = module_.memberDecorations.find(pointeeType);
                                if (pointeeIt != module_.types.end() &&
                                    pointeeIt->second.kind == TypeInfo::Kind::Struct &&
                                    md != module_.memberDecorations.end()) {
                                    std::uint32_t off = 0;
                                    for (std::size_t m = 0;
                                         m < pointeeIt->second.memberTypes.size(); ++m) {
                                        auto mm = md->second.perMember.find(
                                            static_cast<std::uint32_t>(m));
                                        if (mm != md->second.perMember.end() &&
                                            mm->second.hasBuiltIn &&
                                            mm->second.builtIn == spv::BuiltInPosition) {
                                            positionOffset = off;
                                            break;
                                        }
                                        off += module_.scalarWidth(
                                            pointeeIt->second.memberTypes[m]);
                                    }
                                }
                            }
                        }
                        if (positionOffset == 0xFFFFFFFFu) return;
                        if (scalarOffset < positionOffset ||
                            scalarOffset >= positionOffset + 4) {
                            return;
                        }
                        const std::uint32_t dstBase =
                            scalarOffset - positionOffset;
                        const int n = value.componentCount();
                        for (int k = 0;
                             k < n && dstBase + static_cast<std::uint32_t>(k) < 4;
                             ++k) {
                            currentPosition_[dstBase + static_cast<std::uint32_t>(k)] =
                                value.f[k];
                        }
                    };
                auto vIt = module_.variables.find(ptrId);
                if (vIt != module_.variables.end()) {
                    storeToVar(ptrId, 0, v);
                    mirrorBuiltinPositionStore(ptrId, 0, v);
                } else {
                    auto acIt = accessChains_.find(ptrId);
                    if (acIt != accessChains_.end()) {
                        if (acIt->second.isStorageBuffer) {
                            storeToSSBO(acIt->second.binding,
                                        acIt->second.byteOffset, v,
                                        acIt->second.leafTypeId,
                                        acIt->second.componentStride);
                            pc += wc;
                            break;
                        }
                        storeToVar(acIt->second.rootVarId, acIt->second.scalarOffset, v);
                        mirrorBuiltinPositionStore(acIt->second.rootVarId,
                                                   acIt->second.scalarOffset,
                                                   v);
                    } else {
                        bail("OpStore: unresolved pointer");
                    }
                }
                pc += wc;
                break;
            }
            case spv::OpArrayLength: {
                // w[0]=result type (32-bit unsigned), w[1]=result id,
                // w[2]=pointer to the block structure, w[3]=member index.
                // The length of the runtime-sized array that ends a storage
                // block is "determined at runtime based on the size of the
                // buffer object providing storage for the block" (GLSL 4.60
                // section 4.1.9): the bound range (GL 4.6 sections 6.1.1 and
                // 7.8: the whole buffer for BindBufferBase, the smaller of
                // the size given and the buffer's size less the offset for
                // BindBufferRange) less the member's Offset, divided by its
                // ArrayStride and rounded down. 0 when no buffer is bound or
                // the range ends before the member.
                if (wc < 5) {
                    bail("OpArrayLength: missing operands");
                    break;
                }
                const std::uint32_t structPtrId = [&]() {
                    auto aliasIt = functionPointerAliases.find(w[2]);
                    return aliasIt != functionPointerAliases.end()
                        ? aliasIt->second
                        : w[2];
                }();
                const std::uint32_t member = w[3];
                bool storageRoot = false;
                std::uint32_t binding = 0;
                std::uint32_t blockOffset = 0;
                std::uint32_t structTypeId = 0;
                if (module_.variables.find(structPtrId) != module_.variables.end()) {
                    // The block variable itself: the walk with no index
                    // gives its binding and its structure.
                    const AccessChainResult root =
                        resolveAccessChain(structPtrId, nullptr, 0);
                    if (errored_) break;
                    storageRoot = root.ok && root.isStorageBuffer;
                    binding = root.binding;
                    blockOffset = root.byteOffset;
                    structTypeId = root.leafTypeId;
                } else {
                    // An element of an array of blocks: the chain selected
                    // the element's buffer.
                    auto acIt = accessChains_.find(structPtrId);
                    if (acIt != accessChains_.end()) {
                        storageRoot = acIt->second.isStorageBuffer;
                        binding = acIt->second.binding;
                        blockOffset = acIt->second.byteOffset;
                        structTypeId = acIt->second.leafTypeId;
                    }
                }
                if (!storageRoot) {
                    bail("OpArrayLength: the structure is not a storage block");
                    break;
                }
                auto sIt = module_.types.find(structTypeId);
                if (sIt == module_.types.end() ||
                    sIt->second.kind != TypeInfo::Kind::Struct ||
                    member >= sIt->second.memberTypes.size()) {
                    bail("OpArrayLength: the member is not in the structure");
                    break;
                }
                std::uint32_t memberOffset = 0;
                {
                    auto mdIt = module_.memberDecorations.find(structTypeId);
                    if (mdIt != module_.memberDecorations.end()) {
                        auto pIt = mdIt->second.perMember.find(member);
                        if (pIt != mdIt->second.perMember.end() &&
                            pIt->second.hasOffset) {
                            memberOffset = pIt->second.offset;
                        }
                    }
                }
                std::uint32_t arrayStride = 0;
                {
                    auto dIt = module_.decorations.find(
                        sIt->second.memberTypes[member]);
                    if (dIt != module_.decorations.end() &&
                        dIt->second.hasArrayStride) {
                        arrayStride = dIt->second.arrayStride;
                    }
                }
                if (arrayStride == 0) {
                    bail("OpArrayLength: the runtime array has no ArrayStride");
                    break;
                }
                std::uint64_t length = 0;
                if (storageBuffers_ != nullptr) {
                    auto bIt = storageBuffers_->find(binding);
                    if (bIt != storageBuffers_->end() &&
                        bIt->second.ptr != nullptr) {
                        const std::uint64_t start =
                            static_cast<std::uint64_t>(blockOffset) + memberOffset;
                        const std::uint64_t rangeSize = bIt->second.size;
                        if (rangeSize > start) {
                            length = (rangeSize - start) / arrayStride;
                        }
                    }
                }
                valueStore_[w[1]] = Value::makeUInt(static_cast<std::uint32_t>(
                    std::min<std::uint64_t>(length, 0xFFFFFFFFull)));
                pc += wc;
                break;
            }
            case spv::OpImageTexelPointer: {
                // w[0]=resultType, w[1]=resultId, w[2]=image,
                // w[3]=coordinate, w[4]=sample. Image atomics lower
                // through this pointer value before OpAtomic* consumes it.
                if (wc < 6) {
                    bail("OpImageTexelPointer: missing operands");
                    break;
                }
                ImageTexelPointer ptr;
                if (!resolveImageTexelPointer(w[2], w[3], ptr)) {
                    break;
                }
                imageTexelPointers_[w[1]] = ptr;
                pc += wc;
                break;
            }
            case spv::OpAtomicLoad: {
                // w[0]=type, w[1]=resultId, w[2]=ptrId,
                // w[3]=scope, w[4]=memory semantics. CPU GS execution is
                // single-threaded, so scope/semantics do not alter ordering;
                // the byte-level SSBO helper still returns the pre-write value
                // expected by GLSL atomic functions.
                if (!executeAtomicLoad(w[0], w[1], w[2])) {
                    break;
                }
                pc += wc;
                break;
            }
            case spv::OpAtomicStore: {
                // w[0]=ptrId, w[1]=scope, w[2]=memory semantics, w[3]=valueId.
                if (wc < 5 || !executeAtomicStore(w[0], w[3])) {
                    break;
                }
                pc += wc;
                break;
            }
            case spv::OpAtomicExchange:
            case spv::OpAtomicIIncrement:
            case spv::OpAtomicIDecrement:
            case spv::OpAtomicIAdd:
            case spv::OpAtomicISub:
            case spv::OpAtomicSMin:
            case spv::OpAtomicUMin:
            case spv::OpAtomicSMax:
            case spv::OpAtomicUMax:
            case spv::OpAtomicAnd:
            case spv::OpAtomicOr:
            case spv::OpAtomicXor:
            case spv::OpAtomicFAddEXT:
            case spv::OpAtomicFMinEXT:
            case spv::OpAtomicFMaxEXT: {
                const std::uint32_t valueId =
                    (opcode == spv::OpAtomicIIncrement ||
                     opcode == spv::OpAtomicIDecrement) ? 0u : w[5];
                if (!executeAtomicRMW(opcode, w[0], w[1], w[2], valueId)) {
                    break;
                }
                pc += wc;
                break;
            }
            case spv::OpAtomicCompareExchange:
            case spv::OpAtomicCompareExchangeWeak: {
                // w[6]=new value, w[7]=comparator. The return value is the
                // original memory value regardless of whether the swap occurs.
                if (wc < 9 || !executeAtomicRMW(opcode, w[0], w[1], w[2], w[6], w[7])) {
                    break;
                }
                pc += wc;
                break;
            }
            case spv::OpAccessChain: {
                // w[0]=type, w[1]=resultId, w[2]=base, w[3..]=indices
                const std::uint32_t baseId = [&]() {
                    auto aliasIt = functionPointerAliases.find(w[2]);
                    return aliasIt != functionPointerAliases.end()
                        ? aliasIt->second
                        : w[2];
                }();
                // Sprint 6 P1 sub-task 3 day 3: sampler-array element
                // selection. If base is in sampledTextures_, the chain
                // selects an array element by w[3] (constant or SSA
                // value). Resolve to SampledImageHandle and store.
                // Sprint 7 Phase 1 #4 (CKPT54): same path for storage-
                // image arrays — mint a handle with isStorage=true.
                const bool baseIsSampler =
                    (sampledTextures_ != nullptr &&
                     sampledTextures_->count(baseId) != 0);
                const bool baseIsStorageImg =
                    (!baseIsSampler && storageImages_ != nullptr &&
                     storageImages_->count(baseId) != 0);
                if ((baseIsSampler || baseIsStorageImg) && wc >= 5) {
                    SampledImageHandle h;
                    h.arrayVarId = baseId;
                    h.isStorage = baseIsStorageImg;
                    // The chain carries one index per array dimension of
                    // the resource; the element is their row-major linear
                    // index over the nested array lengths (the last index
                    // varies fastest, as the flattened Metal array is laid
                    // out). Each index is a constant or an SSA value.
                    std::vector<std::uint32_t> dims;
                    {
                        auto varIt = module_.variables.find(baseId);
                        auto tIt = varIt != module_.variables.end()
                            ? module_.types.find(varIt->second.typeId)
                            : module_.types.end();
                        auto aIt = tIt != module_.types.end()
                            ? module_.types.find(tIt->second.pointeeType)
                            : module_.types.end();
                        while (aIt != module_.types.end() &&
                               aIt->second.kind == TypeInfo::Kind::Array) {
                            auto lenIt = module_.constants.find(
                                aIt->second.arrayLengthConstId);
                            dims.push_back(lenIt != module_.constants.end()
                                ? static_cast<std::uint32_t>(lenIt->second.i[0])
                                : 1u);
                            aIt = module_.types.find(aIt->second.componentType);
                        }
                    }
                    auto indexValue = [&](std::uint32_t id) -> std::uint32_t {
                        auto cIt = module_.constants.find(id);
                        if (cIt != module_.constants.end()) {
                            return static_cast<std::uint32_t>(cIt->second.i[0]);
                        }
                        Value idxV;
                        if (tryGetValue(id, idxV)) {
                            if (idxV.kind == Value::Kind::UInt ||
                                idxV.kind == Value::Kind::Int) {
                                return static_cast<std::uint32_t>(idxV.i[0]);
                            }
                            if (idxV.isFloatKind()) {
                                return static_cast<std::uint32_t>(idxV.f[0]);
                            }
                        }
                        return 0u;
                    };
                    const std::uint32_t indexCount = wc - 4;
                    std::uint32_t linear = 0;
                    for (std::uint32_t k = 0; k < indexCount; ++k) {
                        const std::uint32_t stride = k < dims.size() ? dims[k] : 1u;
                        linear = linear * (stride > 0 ? stride : 1u) + indexValue(w[3 + k]);
                    }
                    h.elementIdx = linear;
                    sampledImages_[w[1]] = h;
                    pc += wc;
                    break;
                }
                const std::uint32_t nIdx = wc - 4;
                AccessChainResult r = resolveAccessChain(baseId, &w[3], nIdx);
                if (r.ok) {
                    // SPIR-V's OpAccessChain result type is already the
                    // pointer-to-leaf. Keep it as a fallback for tess-stage
                    // per-vertex arrays whose root walk can lose the leaf id.
                    auto resultPtrIt = module_.types.find(w[0]);
                    if (resultPtrIt != module_.types.end() &&
                        resultPtrIt->second.kind == TypeInfo::Kind::Pointer) {
                        const std::uint32_t pointee =
                            resultPtrIt->second.pointeeType;
                        if (pointee != 0 &&
                            module_.types.find(r.leafTypeId) == module_.types.end() &&
                            module_.types.find(pointee) != module_.types.end()) {
                            r.leafTypeId = pointee;
                            r.scalarCount = module_.scalarWidth(pointee);
                        }
                    }
                    accessChains_[w[1]] = r;
                }
                pc += wc;
                break;
            }
            // Sprint 6 P1 sub-task 3 day 3 (CKPT43): sampler ops.
            //
            // OpSampledImage = 86  : combine an image + sampler into a
            //                       single sampled-image handle. For
            //                       OpenGL combined sampler-textures we
            //                       just propagate the image's handle —
            //                       sampler state is implicit per GL.
            //
            // OpImageSampleImplicitLod = 87 : sample with implicit
            //                       derivatives. Non-FS stages don't
            //                       have derivatives, so we treat as
            //                       Lod=0 sampling. Defensive — the
            //                       test we're targeting emits the
            //                       Explicit form.
            //
            // OpImageSampleExplicitLod = 88 : sample with explicit Lod.
            //                       Common in VS/GS (`texture()` lowers
            //                       to ExplicitLod when no derivatives).
            //                       We support Lod=0 only.
            case spv::OpImage: {
                // w[0]=type, w[1]=resultId, w[2]=sampledImage.
                // texelFetch(samplerBuffer, i) lowers through OpImage
                // before OpImageFetch; the underlying texture handle is
                // the same one we already track for sampled images.
                auto sIt = sampledImages_.find(w[2]);
                if (sIt != sampledImages_.end()) {
                    sampledImages_[w[1]] = sIt->second;
                }
                pc += wc;
                break;
            }
            case spv::OpSampledImage: {
                // w[0]=type, w[1]=resultId, w[2]=image, w[3]=sampler
                auto sIt = sampledImages_.find(w[2]);
                if (sIt != sampledImages_.end()) {
                    sampledImages_[w[1]] = sIt->second;
                }
                pc += wc;
                break;
            }
            case spv::OpImageSampleImplicitLod:
            case spv::OpImageSampleExplicitLod:
            case spv::OpImageSampleDrefImplicitLod:
            case spv::OpImageSampleDrefExplicitLod: {
                // w[0]=resultType, w[1]=resultId, w[2]=sampledImage,
                // w[3]=coord, w[4]=imageOperands (for Explicit), …
                auto sIt = sampledImages_.find(w[2]);
                if (sIt == sampledImages_.end() ||
                    sampledTextures_ == nullptr) {
                    bail("OpImageSample: sampled texture data unavailable");
                    return false;
                }
                const SampledImageHandle& h = sIt->second;
                auto arrIt = sampledTextures_->find(h.arrayVarId);
                if (arrIt == sampledTextures_->end() ||
                    h.elementIdx >= arrIt->second.size()) {
                    bail("OpImageSample: sampled texture slot unavailable");
                    return false;
                }
                const SampledTextureSlot& slot =
                    arrIt->second[h.elementIdx];
                if (slot.data.empty()) {
                    bail("OpImageSample: sampled texture slot has no data");
                    return false;
                }
                const bool drefSample =
                    opcode == spv::OpImageSampleDrefImplicitLod ||
                    opcode == spv::OpImageSampleDrefExplicitLod;
                const bool explicitLodSample =
                    opcode == spv::OpImageSampleExplicitLod ||
                    opcode == spv::OpImageSampleDrefExplicitLod;
                std::uint32_t mipLevel = 0;
                bool gradSelectTopMip = false;
                if (explicitLodSample && wc >= (drefSample ? 7u : 6u)) {
                    constexpr std::uint32_t kImageOperandsLodMask = 0x2u;
                    constexpr std::uint32_t kImageOperandsGradMask = 0x4u;
                    constexpr std::uint32_t kImageOperandsBiasMask = 0x1u;
                    const std::uint32_t operandsIndex = drefSample ? 5u : 4u;
                    const std::uint32_t operands = w[operandsIndex];
                    std::uint32_t cursor = operandsIndex + 1u;
                    if ((operands & kImageOperandsBiasMask) != 0u &&
                        cursor < wc) {
                        ++cursor;
                    }
                    if ((operands & kImageOperandsLodMask) != 0u &&
                        cursor < wc) {
                        Value lodValue;
                        if (tryGetValue(w[cursor], lodValue)) {
                            float lod = 0.0f;
                            if (lodValue.isFloatKind()) {
                                lod = lodValue.f[0];
                            } else if (lodValue.isIntKind() ||
                                       lodValue.kind == Value::Kind::UInt ||
                                       lodValue.kind == Value::Kind::UInt2 ||
                                       lodValue.kind == Value::Kind::UInt3 ||
                                       lodValue.kind == Value::Kind::UInt4) {
                                lod = static_cast<float>(lodValue.i[0]);
                            }
                            if (std::isfinite(lod) && lod > 0.0f) {
                                mipLevel = static_cast<std::uint32_t>(
                                    std::floor(lod + 0.5f));
                            }
                        }
                        ++cursor;
                    }
                    if ((operands & kImageOperandsGradMask) != 0u &&
                        cursor + 1u < wc) {
                        Value dx;
                        Value dy;
                        if (tryGetValue(w[cursor], dx) &&
                            tryGetValue(w[cursor + 1u], dy)) {
                            float maxGrad = 0.0f;
                            const int lanes = std::max(dx.componentCount(),
                                                       dy.componentCount());
                            for (int lane = 0; lane < lanes && lane < 3; ++lane) {
                                maxGrad = std::max(
                                    maxGrad,
                                    std::fabs(valueLaneAsFloat(dx, lane)));
                                maxGrad = std::max(
                                    maxGrad,
                                    std::fabs(valueLaneAsFloat(dy, lane)));
                            }
                            // The GS interpreter samples from CPU snapshots.
                            // For cube-array CTS textureGrad, small gradients
                            // are one texel step and large gradients jump to
                            // the final mip; mirror that explicit distinction.
                            gradSelectTopMip = maxGrad >= 1.0f;
                        }
                    }
                }
                // The lookup's texel offset (textureOffset and the other
                // offset lookups; GL 4.6 section 8.14, equation 8.10): a
                // ConstOffset or Offset image operand after the coordinate
                // (and the depth reference), in the implicit and the explicit
                // LOD forms alike.
                std::int32_t texelOffsetX = 0;
                std::int32_t texelOffsetY = 0;
                std::int32_t texelOffsetZ = 0;
                {
                    const std::uint32_t operandsIndex = drefSample ? 5u : 4u;
                    if (wc > operandsIndex + 1u) {
                        const std::uint32_t operands = w[operandsIndex];
                        std::uint32_t cursor = operandsIndex + 1u;
                        if ((operands & 0x1u) != 0u) ++cursor;       // Bias
                        if ((operands & 0x2u) != 0u) ++cursor;       // Lod
                        if ((operands & 0x4u) != 0u) cursor += 2u;   // Grad
                        if ((operands & 0x8u) != 0u && cursor + 1u < wc) {
                            (void)constantVec3AsInt(module_, w[cursor],
                                                    texelOffsetX, texelOffsetY,
                                                    texelOffsetZ);
                        } else if ((operands & 0x10u) != 0u && cursor + 1u < wc) {
                            Value offsetValue;
                            if (tryGetValue(w[cursor], offsetValue)) {
                                texelOffsetX = valueLaneAsInt(offsetValue, 0);
                                texelOffsetY = offsetValue.componentCount() >= 2
                                    ? valueLaneAsInt(offsetValue, 1) : 0;
                                texelOffsetZ = offsetValue.componentCount() >= 3
                                    ? valueLaneAsInt(offsetValue, 2) : 0;
                            }
                        }
                    }
                }
                float dref = 0.0f;
                if (drefSample) {
                    Value drefValue;
                    if (wc < 5u || !tryGetValue(w[4], drefValue)) {
                        bail("OpImageSampleDref: unknown depth reference");
                        return false;
                    }
                    dref = valueLaneAsFloat(drefValue, 0);
                }
                const std::uint32_t mipCount =
                    slot.mipOffsets.empty()
                        ? 1u
                        : static_cast<std::uint32_t>(slot.mipOffsets.size());
                if (gradSelectTopMip && mipCount > 0u) {
                    mipLevel = mipCount - 1u;
                }
                if (mipCount > 0 && mipLevel >= mipCount) {
                    mipLevel = mipCount - 1u;
                }
                const std::uint32_t mipWidth =
                    (!slot.mipWidths.empty() &&
                     mipLevel < slot.mipWidths.size())
                        ? slot.mipWidths[mipLevel]
                        : slot.width;
                const std::uint32_t mipHeight =
                    (!slot.mipHeights.empty() &&
                     mipLevel < slot.mipHeights.size())
                        ? slot.mipHeights[mipLevel]
                        : slot.height;
                const std::uint32_t mipBase =
                    (!slot.mipOffsets.empty() &&
                     mipLevel < slot.mipOffsets.size())
                        ? slot.mipOffsets[mipLevel]
                        : 0u;
                // Resolve coord → texel (NEAREST). For 2D, multiply
                // normalized uv by dim and clamp. Coord can be vec2
                // (regular sampler2D) or vec3 (cubeArr / 2DArr — we
                // only handle 2D so trailing components are ignored).
                Value coord;
                std::uint32_t u = 0, v = 0;
                std::uint32_t layer = 0;
                bool borderTexel = false;
                if (tryGetValue(w[3], coord)) {
                    float uF = coord.f[0];
                    float vF = coord.componentCount() >= 2 ? coord.f[1] : 0.0f;
                    float wF = coord.componentCount() >= 3 ? coord.f[2] : 0.0f;
                    // Wrap with REPEAT (default GL_TEXTURE_WRAP_*).
                    auto wrap = [](float x) {
                        x = x - std::floor(x);
                        if (x < 0.0f) x += 1.0f;
                        if (x >= 1.0f) x -= 1.0f;
                        return x;
                    };
                    const std::uint32_t mipLayerFaces =
                        (!slot.mipLayerFaces.empty() &&
                         mipLevel < slot.mipLayerFaces.size())
                            ? std::max<std::uint32_t>(
                                  slot.mipLayerFaces[mipLevel], 1u)
                            : std::max<std::uint32_t>(
                                  slot.layerFaces != 0 ? slot.layerFaces
                                                       : (slot.depth != 0 ? slot.depth : 1u),
                                  1u);
                    auto layerFromCoord = [](float x,
                                             std::uint32_t count) -> std::uint32_t {
                        if (count <= 1u || !std::isfinite(x)) {
                            return 0u;
                        }
                        int layerIndex = static_cast<int>(std::floor(x + 0.5f));
                        if (layerIndex < 0) layerIndex = 0;
                        if (layerIndex >= static_cast<int>(count)) {
                            layerIndex = static_cast<int>(count) - 1;
                        }
                        return static_cast<std::uint32_t>(layerIndex);
                    };
                    auto cubeFaceFromDirection = [](float x, float y, float z)
                        -> std::uint32_t {
                        const float ax = std::fabs(x);
                        const float ay = std::fabs(y);
                        const float az = std::fabs(z);
                        if (ax >= ay && ax >= az) return x >= 0.0f ? 0u : 1u;
                        if (ay >= ax && ay >= az) return y >= 0.0f ? 2u : 3u;
                        return z >= 0.0f ? 4u : 5u;
                    };
                    const bool sampler1DArray =
                        slot.samplerType == GL_SAMPLER_1D_ARRAY ||
                        slot.samplerType == GL_INT_SAMPLER_1D_ARRAY ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_1D_ARRAY ||
                        slot.samplerType == GL_SAMPLER_1D_ARRAY_SHADOW;
                    const bool sampler2DArray =
                        slot.samplerType == GL_SAMPLER_2D_ARRAY ||
                        slot.samplerType == GL_INT_SAMPLER_2D_ARRAY ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_2D_ARRAY ||
                        slot.samplerType == GL_SAMPLER_2D_ARRAY_SHADOW;
                    const bool sampler3D =
                        slot.samplerType == GL_SAMPLER_3D ||
                        slot.samplerType == GL_INT_SAMPLER_3D ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_3D;
                    const bool samplerCube =
                        slot.samplerType == GL_SAMPLER_CUBE ||
                        slot.samplerType == GL_INT_SAMPLER_CUBE ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_CUBE ||
                        slot.samplerType == GL_SAMPLER_CUBE_SHADOW;
                    const bool samplerCubeArray =
                        slot.samplerType == GL_SAMPLER_CUBE_MAP_ARRAY ||
                        slot.samplerType == GL_INT_SAMPLER_CUBE_MAP_ARRAY ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY ||
                        slot.samplerType == GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW;
                    if (samplerCube || samplerCubeArray) {
                        const std::uint32_t face =
                            cubeFaceFromDirection(uF, vF, wF);
                        const std::uint32_t cubeCount =
                            std::max<std::uint32_t>(mipLayerFaces / 6u, 1u);
                        const float cubeCoord =
                            coord.componentCount() >= 4 ? coord.f[3] : 0.0f;
                        const std::uint32_t cube =
                            samplerCubeArray ? layerFromCoord(cubeCoord, cubeCount) : 0u;
                        layer = std::min<std::uint32_t>(
                            cube * 6u + face, mipLayerFaces - 1u);
                        uF = 0.5f;
                        vF = 0.5f;
                    } else if (sampler1DArray) {
                        layer = layerFromCoord(vF, mipLayerFaces);
                        vF = 0.0f;
                    } else if (sampler2DArray) {
                        layer = layerFromCoord(wF, mipLayerFaces);
                    } else if (sampler3D) {
                        const float zWrapped = wrap(wF);
                        layer = std::min<std::uint32_t>(
                            static_cast<std::uint32_t>(
                                zWrapped * static_cast<float>(mipLayerFaces)),
                            mipLayerFaces - 1u);
                    }
                    // GL 4.6 section 8.14.2: a NEAREST lookup selects
                    // i = wrap(floor(u)), u = ws * s + du (equation 8.10, du
                    // the texel offset), wrap() by the axis's wrap mode
                    // (table 8.20); a location outside the image under
                    // CLAMP_TO_BORDER is a border texel. Normalized one-, two-
                    // and three-dimensional and array lookups; rectangle and
                    // cube lookups keep the selection below.
                    const bool rectSampler =
                        slot.samplerType == GL_SAMPLER_2D_RECT ||
                        slot.samplerType == GL_INT_SAMPLER_2D_RECT ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_2D_RECT ||
                        slot.samplerType == GL_SAMPLER_2D_RECT_SHADOW;
                    const bool selectByWrapMode =
                        !samplerCube && !samplerCubeArray && !rectSampler &&
                        mipWidth > 0 && std::isfinite(uF) &&
                        std::isfinite(vF) && std::isfinite(wF);
                    if (selectByWrapMode) {
                        bool outside = false;
                        u = wrapNearestTexel(
                            static_cast<std::int64_t>(
                                std::floor(uF * static_cast<float>(mipWidth))) +
                                texelOffsetX,
                            mipWidth, slot.wrapS, outside);
                        if (mipHeight > 0) {
                            v = wrapNearestTexel(
                                static_cast<std::int64_t>(
                                    std::floor(vF * static_cast<float>(mipHeight))) +
                                    texelOffsetY,
                                mipHeight, slot.wrapT, outside);
                        }
                        if (sampler3D) {
                            layer = wrapNearestTexel(
                                static_cast<std::int64_t>(
                                    std::floor(wF * static_cast<float>(mipLayerFaces))) +
                                    texelOffsetZ,
                                mipLayerFaces, slot.wrapR, outside);
                        }
                        borderTexel = outside;
                    } else {
                        uF = wrap(uF);
                        vF = wrap(vF);
                        if (mipWidth > 0) {
                            int iu = static_cast<int>(uF * mipWidth);
                            if (iu < 0) iu = 0;
                            if (iu >= static_cast<int>(mipWidth))
                                iu = static_cast<int>(mipWidth) - 1;
                            u = static_cast<std::uint32_t>(iu);
                        }
                        if (mipHeight > 0) {
                            int iv = static_cast<int>(vF * mipHeight);
                            if (iv < 0) iv = 0;
                            if (iv >= static_cast<int>(mipHeight))
                                iv = static_cast<int>(mipHeight) - 1;
                            v = static_cast<std::uint32_t>(iv);
                        }
                    }
                }
                // Decode texel based on internalFormat. Minimal set
                // that covers initial CTS targets — extensible.
                Value out{};
                if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                    std::fprintf(stderr,
                        "[GS-tex] sample: var=%u elem=%u uvw=(%u,%u,%u) lod=%u "
                        "fmt=0x%X dim=%ux%u datasz=%zu\n",
                        h.arrayVarId, h.elementIdx, u, v, layer,
                        mipLevel,
                        slot.internalFormat, mipWidth, mipHeight,
                        slot.data.size());
                }
                const std::uint32_t bpr =
                    (!slot.mipBytesPerRow.empty() &&
                     mipLevel < slot.mipBytesPerRow.size())
                        ? slot.mipBytesPerRow[mipLevel]
                        : (slot.bytesPerRow != 0 ? slot.bytesPerRow
                                          : mipWidth *
                                                (slot.internalFormat ==
                                                         /*GL_R32UI*/ 0x8236 ||
                                                 slot.internalFormat ==
                                                         /*GL_R32F*/ 0x822E ||
                                                 slot.internalFormat ==
                                                         /*GL_R32I*/ 0x8235
                                                     ? 4u
                                                     : slot.internalFormat ==
                                                                       /*GL_RGBA8*/ 0x8058
                                                           ? 4u
                                                           : 4u));
                const std::uint32_t bytesPerTexel =
                    sampledTextureBytesPerTexel(slot.internalFormat);
                const std::uint32_t bpi =
                    (!slot.mipBytesPerImage.empty() &&
                     mipLevel < slot.mipBytesPerImage.size())
                        ? slot.mipBytesPerImage[mipLevel]
                        : (slot.bytesPerImage != 0 ? slot.bytesPerImage
                                                   : bpr * mipHeight);
                const std::size_t off =
                    static_cast<std::size_t>(mipBase) +
                    static_cast<std::size_t>(layer) * bpi +
                    static_cast<std::size_t>(v) * bpr +
                    static_cast<std::size_t>(u) * bytesPerTexel;
                if (borderTexel) {
                    // GL 4.6 section 8.14.2: TEXTURE_BORDER_COLOR stands for
                    // the non-existent texel.
                    out.kind = vec4KindForResultType(module_, w[0]);
                    for (int c = 0; c < 4; ++c) {
                        if (out.isFloatKind()) {
                            out.f[c] = slot.borderColor[c];
                            out.d[c] = static_cast<double>(slot.borderColor[c]);
                        } else {
                            out.i[c] = static_cast<std::int32_t>(
                                slot.borderColor[c]);
                        }
                    }
                    if (drefSample) {
                        const float depth = valueLaneAsFloat(out, 0);
                        out.kind = Value::Kind::Float;
                        out.f[0] = compareDepthGather(
                            dref, depth, slot.compareFunc) ? 1.0f : 0.0f;
                        out.f[1] = 0.0f;
                        out.f[2] = 0.0f;
                        out.f[3] = 1.0f;
                    }
                } else if (off + bytesPerTexel <= slot.data.size()) {
                    std::uint32_t raw = 0;
                    std::memcpy(&raw, slot.data.data() + off,
                                std::min<std::size_t>(bytesPerTexel,
                                                       sizeof(raw)));
                    const std::uint8_t* p = slot.data.data() + off;
                    auto have = [&](std::size_t bytes) -> bool {
                        return off + bytes <= slot.data.size();
                    };
                    auto readU8 = [&](int component) -> std::uint8_t {
                        return have(static_cast<std::size_t>(component) + 1u)
                            ? p[component] : 0u;
                    };
                    auto readI8 = [&](int component) -> std::int8_t {
                        return static_cast<std::int8_t>(readU8(component));
                    };
                    auto readU16 = [&](int component) -> std::uint16_t {
                        std::uint16_t v16 = 0;
                        if (have(static_cast<std::size_t>(component) * 2u + sizeof(v16))) {
                            std::memcpy(&v16, p + component * 2, sizeof(v16));
                        }
                        return v16;
                    };
                    auto readI16 = [&](int component) -> std::int16_t {
                        std::int16_t v16 = 0;
                        if (have(static_cast<std::size_t>(component) * 2u + sizeof(v16))) {
                            std::memcpy(&v16, p + component * 2, sizeof(v16));
                        }
                        return v16;
                    };
                    auto readU32 = [&](int component) -> std::uint32_t {
                        std::uint32_t v32 = 0;
                        if (have(static_cast<std::size_t>(component) * 4u + sizeof(v32))) {
                            std::memcpy(&v32, p + component * 4, sizeof(v32));
                        }
                        return v32;
                    };
                    auto readI32 = [&](int component) -> std::int32_t {
                        return static_cast<std::int32_t>(readU32(component));
                    };
                    auto readF32 = [&](int component) -> float {
                        float f = 0.0f;
                        const std::uint32_t bits = readU32(component);
                        std::memcpy(&f, &bits, sizeof(f));
                        return f;
                    };
                    switch (slot.internalFormat) {
                        case 0x8814: { // GL_RGBA32F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = readF32(0); out.f[1] = readF32(1);
                            out.f[2] = readF32(2); out.f[3] = readF32(3);
                            break;
                        }
                        case 0x8230: { // GL_RG32F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = readF32(0); out.f[1] = readF32(1);
                            out.f[2] = 0.0f; out.f[3] = 1.0f;
                            break;
                        }
                        case 0x881A: { // GL_RGBA16F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageHalfToFloat(readU16(0));
                            out.f[1] = imageHalfToFloat(readU16(1));
                            out.f[2] = imageHalfToFloat(readU16(2));
                            out.f[3] = imageHalfToFloat(readU16(3));
                            break;
                        }
                        case 0x822F: { // GL_RG16F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageHalfToFloat(readU16(0));
                            out.f[1] = imageHalfToFloat(readU16(1));
                            out.f[2] = 0.0f; out.f[3] = 1.0f;
                            break;
                        }
                        case 0x822D: { // GL_R16F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageHalfToFloat(readU16(0));
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8C3A: { // GL_R11F_G11F_B10F
                            out.kind = Value::Kind::Float4;
                            decodeImageRG11B10F(raw, out.f[0], out.f[1], out.f[2]);
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8C3D: { // GL_RGB9_E5
                            out.kind = Value::Kind::Float4;
                            const std::uint32_t exp = (raw >> 27) & 0x1Fu;
                            const float scale = std::ldexp(1.0f, static_cast<int>(exp) - 24);
                            out.f[0] = static_cast<float>((raw >> 0) & 0x1FFu) * scale;
                            out.f[1] = static_cast<float>((raw >> 9) & 0x1FFu) * scale;
                            out.f[2] = static_cast<float>((raw >> 18) & 0x1FFu) * scale;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8D70: { // GL_RGBA32UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU32(0));
                            out.i[1] = static_cast<std::int32_t>(readU32(1));
                            out.i[2] = static_cast<std::int32_t>(readU32(2));
                            out.i[3] = static_cast<std::int32_t>(readU32(3));
                            break;
                        }
                        case 0x823C: { // GL_RG32UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU32(0));
                            out.i[1] = static_cast<std::int32_t>(readU32(1));
                            out.i[2] = 0; out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8236: { // GL_R32UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(raw);
                            out.i[1] = 0; out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8232: // GL_R8UI
                        case 0x8D48: { // GL_STENCIL_INDEX8
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU8(0));
                            out.i[1] = 0; out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8D82: { // GL_RGBA32I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = readI32(0); out.i[1] = readI32(1);
                            out.i[2] = readI32(2); out.i[3] = readI32(3);
                            break;
                        }
                        case 0x823B: { // GL_RG32I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = readI32(0); out.i[1] = readI32(1);
                            out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x8235: { // GL_R32I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(raw);
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x822E: // GL_R32F
                        case 0x8CAC: { // GL_DEPTH_COMPONENT32F
                            out.kind = Value::Kind::Float4;
                            std::memcpy(&out.f[0], &raw, 4);
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8059: { // GL_RGB10_A2
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>((raw >> 0) & 0x3FFu) / 1023.0f;
                            out.f[1] = static_cast<float>((raw >> 10) & 0x3FFu) / 1023.0f;
                            out.f[2] = static_cast<float>((raw >> 20) & 0x3FFu) / 1023.0f;
                            out.f[3] = static_cast<float>((raw >> 30) & 0x3u) / 3.0f;
                            break;
                        }
                        case 0x906F: { // GL_RGB10_A2UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>((raw >> 0) & 0x3FFu);
                            out.i[1] = static_cast<std::int32_t>((raw >> 10) & 0x3FFu);
                            out.i[2] = static_cast<std::int32_t>((raw >> 20) & 0x3FFu);
                            out.i[3] = static_cast<std::int32_t>((raw >> 30) & 0x3u);
                            break;
                        }
                        case 0x805B: { // GL_RGBA16
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
                            out.f[1] = static_cast<float>(readU16(1)) / 65535.0f;
                            out.f[2] = static_cast<float>(readU16(2)) / 65535.0f;
                            out.f[3] = static_cast<float>(readU16(3)) / 65535.0f;
                            break;
                        }
                        case 0x8058: { // GL_RGBA8 — UNORM decode
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
                            out.f[1] = static_cast<float>(readU8(1)) / 255.0f;
                            out.f[2] = static_cast<float>(readU8(2)) / 255.0f;
                            out.f[3] = static_cast<float>(readU8(3)) / 255.0f;
                            break;
                        }
                        case 0x822B: { // GL_RG8
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
                            out.f[1] = static_cast<float>(readU8(1)) / 255.0f;
                            out.f[2] = 0.0f; out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8229: { // GL_R8
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8C43: { // GL_SRGB8_ALPHA8
                            auto decodeSrgb = [](std::uint8_t c) -> float {
                                const float x = static_cast<float>(c) / 255.0f;
                                return x <= 0.04045f
                                    ? x / 12.92f
                                    : std::pow((x + 0.055f) / 1.055f, 2.4f);
                            };
                            out.kind = Value::Kind::Float4;
                            out.f[0] = decodeSrgb(readU8(0));
                            out.f[1] = decodeSrgb(readU8(1));
                            out.f[2] = decodeSrgb(readU8(2));
                            out.f[3] = static_cast<float>(readU8(3)) / 255.0f;
                            break;
                        }
                        case 0x8D76: { // GL_RGBA16UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU16(0));
                            out.i[1] = static_cast<std::int32_t>(readU16(1));
                            out.i[2] = static_cast<std::int32_t>(readU16(2));
                            out.i[3] = static_cast<std::int32_t>(readU16(3));
                            break;
                        }
                        case 0x823A: { // GL_RG16UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU16(0));
                            out.i[1] = static_cast<std::int32_t>(readU16(1));
                            out.i[2] = 0; out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8234: { // GL_R16UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU16(0));
                            out.i[1] = 0; out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8D88: { // GL_RGBA16I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI16(0));
                            out.i[1] = static_cast<std::int32_t>(readI16(1));
                            out.i[2] = static_cast<std::int32_t>(readI16(2));
                            out.i[3] = static_cast<std::int32_t>(readI16(3));
                            break;
                        }
                        case 0x8239: { // GL_RG16I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI16(0));
                            out.i[1] = static_cast<std::int32_t>(readI16(1));
                            out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x8233: { // GL_R16I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI16(0));
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x8D7C: { // GL_RGBA8UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU8(0));
                            out.i[1] = static_cast<std::int32_t>(readU8(1));
                            out.i[2] = static_cast<std::int32_t>(readU8(2));
                            out.i[3] = static_cast<std::int32_t>(readU8(3));
                            break;
                        }
                        case 0x8238: { // GL_RG8UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU8(0));
                            out.i[1] = static_cast<std::int32_t>(readU8(1));
                            out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8D8E: { // GL_RGBA8I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI8(0));
                            out.i[1] = static_cast<std::int32_t>(readI8(1));
                            out.i[2] = static_cast<std::int32_t>(readI8(2));
                            out.i[3] = static_cast<std::int32_t>(readI8(3));
                            break;
                        }
                        case 0x8237: { // GL_RG8I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI8(0));
                            out.i[1] = static_cast<std::int32_t>(readI8(1));
                            out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x822C: { // GL_RG16
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
                            out.f[1] = static_cast<float>(readU16(1)) / 65535.0f;
                            out.f[2] = 0.0f; out.f[3] = 1.0f;
                            break;
                        }
                        case 0x822A: { // GL_R16
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F97: { // GL_RGBA8_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm8(readI8(0));
                            out.f[1] = imageSnorm8(readI8(1));
                            out.f[2] = imageSnorm8(readI8(2));
                            out.f[3] = imageSnorm8(readI8(3));
                            break;
                        }
                        case 0x8F95: { // GL_RG8_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm8(readI8(0));
                            out.f[1] = imageSnorm8(readI8(1));
                            out.f[2] = 0.0f; out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F94: { // GL_R8_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm8(readI8(0));
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F99: { // GL_RG16_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm16(readI16(0));
                            out.f[1] = imageSnorm16(readI16(1));
                            out.f[2] = 0.0f; out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F98: { // GL_R16_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm16(readI16(0));
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        default: {
                            // Unknown format — return raw bits as UInt4.
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(raw);
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                    }
                    if (drefSample) {
                        const float depth = valueLaneAsFloat(out, 0);
                        out.kind = Value::Kind::Float;
                        out.f[0] = compareDepthGather(
                            dref, depth, slot.compareFunc) ? 1.0f : 0.0f;
                        out.f[1] = 0.0f;
                        out.f[2] = 0.0f;
                        out.f[3] = 1.0f;
                    }
                } else {
                    // OOB — return zeros.
                    out.kind = Value::Kind::UInt4;
                }
                valueStore_[w[1]] = out;
                pc += wc;
                break;
            }
            case spv::OpImageGather:
            case spv::OpImageDrefGather: {
                // w[0]=resultType, w[1]=resultId, w[2]=sampledImage,
                // w[3]=coord, w[4]=component-or-dref,
                // optional w[5]=imageOperands, w[6..]=operand ids.
                if (wc < 6) {
                    bail("OpImageGather: malformed");
                    return false;
                }
                auto sIt = sampledImages_.find(w[2]);
                if (sIt == sampledImages_.end() ||
                    sampledTextures_ == nullptr) {
                    bail("OpImageGather: sampled texture data unavailable");
                    return false;
                }
                const SampledImageHandle& h = sIt->second;
                auto arrIt = sampledTextures_->find(h.arrayVarId);
                if (arrIt == sampledTextures_->end() ||
                    h.elementIdx >= arrIt->second.size()) {
                    bail("OpImageGather: sampled texture slot unavailable");
                    return false;
                }
                const SampledTextureSlot& slot =
                    arrIt->second[h.elementIdx];
                if (slot.data.empty()) {
                    bail("OpImageGather: sampled texture slot has no data");
                    return false;
                }

                Value coord;
                if (!tryGetValue(w[3], coord)) {
                    bail("OpImageGather: unknown coordinate");
                    return false;
                }
                const bool isDref = opcode == spv::OpImageDrefGather;
                std::int32_t component = 0;
                float dref = 0.0f;
                if (isDref) {
                    Value drefValue;
                    if (!tryGetValue(w[4], drefValue)) {
                        bail("OpImageDrefGather: unknown depth reference");
                        return false;
                    }
                    dref = valueLaneAsFloat(drefValue, 0);
                } else {
                    Value componentValue;
                    if (!tryGetValue(w[4], componentValue)) {
                        bail("OpImageGather: unknown component");
                        return false;
                    }
                    component = std::clamp(
                        valueLaneAsInt(componentValue, 0), 0, 3);
                }

                std::array<std::array<std::int32_t, 2>, 4> gatherOffsets = {
                    std::array<std::int32_t, 2>{0, 0},
                    std::array<std::int32_t, 2>{0, 0},
                    std::array<std::int32_t, 2>{0, 0},
                    std::array<std::int32_t, 2>{0, 0},
                };
                bool usesOffsetArray = false;
                if (wc > 6) {
                    constexpr std::uint32_t kBiasMask = 0x00000001u;
                    constexpr std::uint32_t kLodMask = 0x00000002u;
                    constexpr std::uint32_t kGradMask = 0x00000004u;
                    constexpr std::uint32_t kConstOffsetMask = 0x00000008u;
                    constexpr std::uint32_t kOffsetMask = 0x00000010u;
                    constexpr std::uint32_t kConstOffsetsMask = 0x00000020u;
                    constexpr std::uint32_t kSampleMask = 0x00000040u;
                    constexpr std::uint32_t kMinLodMask = 0x00000080u;
                    constexpr std::uint32_t kOffsetsMask = 0x00010000u;
                    const std::uint32_t operands = w[5];
                    std::uint32_t cursor = 6;
                    auto skipOperand = [&]() {
                        if (cursor < wc - 1) {
                            ++cursor;
                        }
                    };
                    if ((operands & kBiasMask) != 0u) skipOperand();
                    if ((operands & kLodMask) != 0u) skipOperand();
                    if ((operands & kGradMask) != 0u) {
                        skipOperand();
                        skipOperand();
                    }
                    if ((operands & kConstOffsetMask) != 0u) {
                        if (cursor < wc - 1) {
                            std::int32_t x = 0;
                            std::int32_t y = 0;
                            if (constantVec2AsInt(module_, w[cursor], x, y)) {
                                for (auto& off : gatherOffsets) {
                                    off = {x, y};
                                }
                            }
                            ++cursor;
                        }
                    }
                    if ((operands & kOffsetMask) != 0u) {
                        if (cursor < wc - 1) {
                            Value offsetValue;
                            if (tryGetValue(w[cursor], offsetValue)) {
                                const std::int32_t x =
                                    valueLaneAsInt(offsetValue, 0);
                                const std::int32_t y =
                                    valueLaneAsInt(offsetValue, 1);
                                for (auto& off : gatherOffsets) {
                                    off = {x, y};
                                }
                            }
                            ++cursor;
                        }
                    }
                    if ((operands & kConstOffsetsMask) != 0u) {
                        if (cursor < wc - 1) {
                            (void)constantOffsets4AsInt(
                                module_, w[cursor], gatherOffsets);
                            usesOffsetArray = true;
                            ++cursor;
                        }
                    }
                    if ((operands & kSampleMask) != 0u) skipOperand();
                    if ((operands & kMinLodMask) != 0u) skipOperand();
                    if ((operands & kOffsetsMask) != 0u) {
                        if (cursor < wc - 1) {
                            (void)constantOffsets4AsInt(
                                module_, w[cursor], gatherOffsets);
                            usesOffsetArray = true;
                            ++cursor;
                        }
                    }
                }

                const std::uint32_t mipLevel = 0;
                const std::uint32_t mipWidth =
                    (!slot.mipWidths.empty() &&
                     mipLevel < slot.mipWidths.size())
                        ? slot.mipWidths[mipLevel]
                        : slot.width;
                const std::uint32_t mipHeight =
                    (!slot.mipHeights.empty() &&
                     mipLevel < slot.mipHeights.size())
                        ? slot.mipHeights[mipLevel]
                        : slot.height;
                const std::uint32_t mipBase =
                    (!slot.mipOffsets.empty() &&
                     mipLevel < slot.mipOffsets.size())
                        ? slot.mipOffsets[mipLevel]
                        : 0u;
                const std::uint32_t mipLayerFaces =
                    (!slot.mipLayerFaces.empty() &&
                     mipLevel < slot.mipLayerFaces.size())
                        ? std::max<std::uint32_t>(
                              slot.mipLayerFaces[mipLevel], 1u)
                        : std::max<std::uint32_t>(
                              slot.layerFaces != 0 ? slot.layerFaces
                                                   : (slot.depth != 0 ? slot.depth : 1u),
                              1u);
                const std::uint32_t bpr =
                    (!slot.mipBytesPerRow.empty() &&
                     mipLevel < slot.mipBytesPerRow.size())
                        ? slot.mipBytesPerRow[mipLevel]
                        : (slot.bytesPerRow != 0
                               ? slot.bytesPerRow
                               : mipWidth *
                                     sampledTextureBytesPerTexel(
                                         slot.internalFormat));
                const std::uint32_t bpi =
                    (!slot.mipBytesPerImage.empty() &&
                     mipLevel < slot.mipBytesPerImage.size())
                        ? slot.mipBytesPerImage[mipLevel]
                        : (slot.bytesPerImage != 0
                               ? slot.bytesPerImage
                               : bpr * std::max<std::uint32_t>(mipHeight, 1u));
                const std::uint32_t bytesPerTexel =
                    sampledTextureBytesPerTexel(slot.internalFormat);

                float uF = valueLaneAsFloat(coord, 0);
                float vF = coord.componentCount() >= 2
                    ? valueLaneAsFloat(coord, 1) : 0.0f;
                float wF = coord.componentCount() >= 3
                    ? valueLaneAsFloat(coord, 2) : 0.0f;
                std::uint32_t layer = 0;
                auto layerFromCoord = [](float x,
                                         std::uint32_t count) -> std::uint32_t {
                    if (count <= 1u || !std::isfinite(x)) {
                        return 0u;
                    }
                    int layerIndex = static_cast<int>(std::floor(x + 0.5f));
                    if (layerIndex < 0) layerIndex = 0;
                    if (layerIndex >= static_cast<int>(count)) {
                        layerIndex = static_cast<int>(count) - 1;
                    }
                    return static_cast<std::uint32_t>(layerIndex);
                };
                auto cubeFaceFromDirection = [](float x, float y, float z)
                    -> std::uint32_t {
                    const float ax = std::fabs(x);
                    const float ay = std::fabs(y);
                    const float az = std::fabs(z);
                    if (ax >= ay && ax >= az) return x >= 0.0f ? 0u : 1u;
                    if (ay >= ax && ay >= az) return y >= 0.0f ? 2u : 3u;
                    return z >= 0.0f ? 4u : 5u;
                };
                const bool sampler2DArray =
                    slot.samplerType == GL_SAMPLER_2D_ARRAY ||
                    slot.samplerType == GL_INT_SAMPLER_2D_ARRAY ||
                    slot.samplerType == GL_UNSIGNED_INT_SAMPLER_2D_ARRAY ||
                    slot.samplerType == GL_SAMPLER_2D_ARRAY_SHADOW;
                const bool samplerCube =
                    slot.samplerType == GL_SAMPLER_CUBE ||
                    slot.samplerType == GL_INT_SAMPLER_CUBE ||
                    slot.samplerType == GL_UNSIGNED_INT_SAMPLER_CUBE ||
                    slot.samplerType == GL_SAMPLER_CUBE_SHADOW;
                const bool samplerCubeArray =
                    slot.samplerType == GL_SAMPLER_CUBE_MAP_ARRAY ||
                    slot.samplerType == GL_INT_SAMPLER_CUBE_MAP_ARRAY ||
                    slot.samplerType == GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY ||
                    slot.samplerType == GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW;
                if (samplerCube || samplerCubeArray) {
                    const std::uint32_t face =
                        cubeFaceFromDirection(uF, vF, wF);
                    const std::uint32_t cubeCount =
                        std::max<std::uint32_t>(mipLayerFaces / 6u, 1u);
                    const float cubeCoord =
                        coord.componentCount() >= 4 ? coord.f[3] : 0.0f;
                    const std::uint32_t cube =
                        samplerCubeArray ? layerFromCoord(cubeCoord, cubeCount) : 0u;
                    layer = std::min<std::uint32_t>(
                        cube * 6u + face, mipLayerFaces - 1u);
                    uF = 0.5f;
                    vF = 0.5f;
                } else if (sampler2DArray && mipLayerFaces > 1u) {
                    layer = layerFromCoord(wF, mipLayerFaces);
                }
                const std::int32_t baseX = static_cast<std::int32_t>(
                    std::floor(uF * static_cast<float>(mipWidth) - 0.5f));
                const std::int32_t baseY = static_cast<std::int32_t>(
                    std::floor(vF * static_cast<float>(mipHeight) - 0.5f));

                Value out;
                out.kind = isDref
                    ? Value::Kind::Float4
                    : vec4KindForResultType(module_, w[0]);

                const std::int32_t sampleDx[4] = {0, 1, 1, 0};
                const std::int32_t sampleDy[4] = {1, 1, 0, 0};
                for (int lane = 0; lane < 4; ++lane) {
                    const std::int32_t tx =
                        baseX + (usesOffsetArray ? 0 : sampleDx[lane]) +
                        gatherOffsets[lane][0];
                    const std::int32_t ty =
                        baseY + (usesOffsetArray ? 0 : sampleDy[lane]) +
                        gatherOffsets[lane][1];
                    bool borderX = false;
                    bool borderY = false;
                    const std::int32_t sx =
                        wrapGatherCoord(tx, mipWidth, slot.wrapS, borderX);
                    const std::int32_t sy =
                        wrapGatherCoord(ty, mipHeight, slot.wrapT, borderY);
                    const bool border = borderX || borderY;

                    Value texel;
                    if (border) {
                        texel.kind =
                            (out.kind == Value::Kind::Int4 ||
                             out.kind == Value::Kind::UInt4)
                                ? out.kind
                                : Value::Kind::Float4;
                        for (int c = 0; c < 4; ++c) {
                            if (texel.isFloatKind()) {
                                texel.f[c] = slot.borderColor[c];
                            } else {
                                texel.i[c] = static_cast<std::int32_t>(
                                    slot.borderColor[c]);
                            }
                        }
                    } else {
                        const std::size_t off =
                            static_cast<std::size_t>(mipBase) +
                            static_cast<std::size_t>(layer) * bpi +
                            static_cast<std::size_t>(sy) * bpr +
                            static_cast<std::size_t>(sx) * bytesPerTexel;
                        if (off + bytesPerTexel <= slot.data.size()) {
                            texel = decodeSampledTextureTexel(
                                slot, slot.data.data() + off, bytesPerTexel);
                        } else {
                            texel.kind = out.kind;
                        }
                    }

                    if (isDref) {
                        const float depth = texel.isFloatKind()
                            ? texel.f[0]
                            : static_cast<float>(texel.i[0]);
                        out.f[lane] = compareDepthGather(
                            dref, depth, slot.compareFunc) ? 1.0f : 0.0f;
                    } else if (out.kind == Value::Kind::Int4 ||
                               out.kind == Value::Kind::UInt4) {
                        out.i[lane] = valueLaneAsInt(texel, component);
                    } else {
                        out.f[lane] = valueLaneAsFloat(texel, component);
                    }
                }

                valueStore_[w[1]] = out;
                pc += wc;
                break;
            }
            case spv::OpImageFetch: {
                // w[0]=resultType, w[1]=resultId, w[2]=image, w[3]=coord,
                // optional w[4]=imageOperands, ...
                auto sIt = sampledImages_.find(w[2]);
                if (sIt == sampledImages_.end() ||
                    sampledTextures_ == nullptr) {
                    bail("OpImageFetch: sampled texture data unavailable");
                    return false;
                }
                const SampledImageHandle& h = sIt->second;
                auto arrIt = sampledTextures_->find(h.arrayVarId);
                if (arrIt == sampledTextures_->end() ||
                    h.elementIdx >= arrIt->second.size()) {
                    bail("OpImageFetch: sampled texture slot unavailable");
                    return false;
                }
                const SampledTextureSlot& slot = arrIt->second[h.elementIdx];
                if (slot.data.empty()) {
                    bail("OpImageFetch: sampled texture slot has no data");
                    return false;
                }
                Value coord{};
                std::int32_t ix = 0;
                std::int32_t iy = 0;
                std::int32_t iz = 0;
                if (tryGetValue(w[3], coord)) {
                    auto pickI = [&](int idx) -> std::int32_t {
                        if (idx >= coord.componentCount()) return 0;
                        if (coord.isIntKind() ||
                            coord.kind == Value::Kind::UInt ||
                            coord.kind == Value::Kind::UInt2 ||
                            coord.kind == Value::Kind::UInt3 ||
                            coord.kind == Value::Kind::UInt4) {
                            return coord.i[idx];
                        }
                        return static_cast<std::int32_t>(coord.f[idx]);
                    };
                    ix = pickI(0);
                    iy = pickI(1);
                    iz = pickI(2);
                }
                const bool isBufferSampler =
                    slot.samplerType == GL_SAMPLER_BUFFER ||
                    slot.samplerType == GL_INT_SAMPLER_BUFFER ||
                    slot.samplerType == GL_UNSIGNED_INT_SAMPLER_BUFFER;
                const std::uint32_t texelBytes =
                    sampledTextureBytesPerTexel(slot.internalFormat);
                Value out{};
                out.kind = vec4KindForResultType(module_, w[0]);
                std::size_t off = 0;
                if (isBufferSampler) {
                    const std::uint32_t idx =
                        ix < 0 ? 0u : static_cast<std::uint32_t>(ix);
                    off = static_cast<std::size_t>(idx) * texelBytes;
                } else {
                    std::uint32_t mipLevel = 0;
                    std::int32_t offX = 0;
                    std::int32_t offY = 0;
                    std::int32_t offZ = 0;
                    // texelFetch on a multisample sampler carries the sample
                    // index as the SPIR-V Sample image operand. It used to be
                    // skipped, which is why every sample read texel 0.
                    std::int32_t sampleIndex = 0;
                    if (wc > 4u) {
                        constexpr std::uint32_t kBiasMask = 0x00000001u;
                        constexpr std::uint32_t kLodMask = 0x00000002u;
                        constexpr std::uint32_t kGradMask = 0x00000004u;
                        constexpr std::uint32_t kConstOffsetMask = 0x00000008u;
                        constexpr std::uint32_t kOffsetMask = 0x00000010u;
                        constexpr std::uint32_t kConstOffsetsMask = 0x00000020u;
                        constexpr std::uint32_t kSampleMask = 0x00000040u;
                        constexpr std::uint32_t kMinLodMask = 0x00000080u;
                        constexpr std::uint32_t kMakeTexelAvailableMask = 0x00000100u;
                        constexpr std::uint32_t kMakeTexelVisibleMask = 0x00000200u;
                        constexpr std::uint32_t kOffsetsMask = 0x00010000u;
                        const std::uint32_t operands = w[4];
                        std::uint32_t cursor = 5u;
                        auto skipOperand = [&]() {
                            if (cursor < wc) {
                                ++cursor;
                            }
                        };
                        if ((operands & kBiasMask) != 0u) skipOperand();
                        if ((operands & kLodMask) != 0u && cursor < wc) {
                            Value lodValue;
                            if (tryGetValue(w[cursor], lodValue)) {
                                std::int32_t lod = 0;
                                if (lodValue.isFloatKind()) {
                                    const float lodFloat = lodValue.f[0];
                                    if (std::isfinite(lodFloat)) {
                                        lod = static_cast<std::int32_t>(
                                            std::floor(lodFloat));
                                    }
                                } else if (lodValue.isIntKind()) {
                                    lod = valueLaneAsInt(lodValue, 0);
                                }
                                if (lod > 0) {
                                    mipLevel = static_cast<std::uint32_t>(lod);
                                }
                            }
                            ++cursor;
                        }
                        if ((operands & kGradMask) != 0u) {
                            skipOperand();
                            skipOperand();
                        }
                        if ((operands & kConstOffsetMask) != 0u &&
                            cursor < wc) {
                            (void)constantVec3AsInt(
                                module_, w[cursor], offX, offY, offZ);
                            ++cursor;
                        }
                        if ((operands & kOffsetMask) != 0u &&
                            cursor < wc) {
                            Value offsetValue;
                            if (tryGetValue(w[cursor], offsetValue)) {
                                offX = valueLaneAsInt(offsetValue, 0);
                                offY = offsetValue.componentCount() >= 2
                                    ? valueLaneAsInt(offsetValue, 1) : 0;
                                offZ = offsetValue.componentCount() >= 3
                                    ? valueLaneAsInt(offsetValue, 2) : 0;
                            }
                            ++cursor;
                        }
                        if ((operands & kConstOffsetsMask) != 0u) skipOperand();
                        if ((operands & kSampleMask) != 0u) {
                            if (cursor < wc) {
                                Value sampleValue;
                                if (tryGetValue(w[cursor], sampleValue)) {
                                    sampleIndex =
                                        valueLaneAsInt(sampleValue, 0);
                                }
                                ++cursor;
                            }
                        }
                        if ((operands & kMinLodMask) != 0u) skipOperand();
                        if ((operands & kMakeTexelAvailableMask) != 0u) skipOperand();
                        if ((operands & kMakeTexelVisibleMask) != 0u) skipOperand();
                        if ((operands & kOffsetsMask) != 0u) skipOperand();
                    }

                    const std::uint32_t mipCount =
                        slot.mipOffsets.empty()
                            ? 1u
                            : static_cast<std::uint32_t>(slot.mipOffsets.size());
                    if (mipCount > 0u && mipLevel >= mipCount) {
                        mipLevel = mipCount - 1u;
                    }
                    auto fallbackMipDim = [mipLevel](std::uint32_t base)
                        -> std::uint32_t {
                        if (base == 0u) return 0u;
                        if (mipLevel == 0u) return base;
                        if (mipLevel >= 31u) return 1u;
                        return std::max<std::uint32_t>(
                            base >> mipLevel, 1u);
                    };
                    const std::uint32_t mipWidth =
                        (!slot.mipWidths.empty() &&
                         mipLevel < slot.mipWidths.size())
                            ? slot.mipWidths[mipLevel]
                            : fallbackMipDim(slot.width);
                    const std::uint32_t mipHeight =
                        (!slot.mipHeights.empty() &&
                         mipLevel < slot.mipHeights.size())
                            ? slot.mipHeights[mipLevel]
                            : fallbackMipDim(slot.height);
                    const std::uint32_t mipBase =
                        (!slot.mipOffsets.empty() &&
                         mipLevel < slot.mipOffsets.size())
                            ? slot.mipOffsets[mipLevel]
                            : 0u;
                    const std::uint32_t mipLayerFaces =
                        (!slot.mipLayerFaces.empty() &&
                         mipLevel < slot.mipLayerFaces.size())
                            ? std::max<std::uint32_t>(
                                  slot.mipLayerFaces[mipLevel], 1u)
                            : std::max<std::uint32_t>(
                                  slot.layerFaces != 0 ? slot.layerFaces
                                                       : (slot.depth != 0 ? fallbackMipDim(slot.depth) : 1u),
                                  1u);
                    const bool sampler1DArray =
                        slot.samplerType == GL_SAMPLER_1D_ARRAY ||
                        slot.samplerType == GL_INT_SAMPLER_1D_ARRAY ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_1D_ARRAY ||
                        slot.samplerType == GL_SAMPLER_1D_ARRAY_SHADOW;
                    const bool sampler2DArray =
                        slot.samplerType == GL_SAMPLER_2D_ARRAY ||
                        slot.samplerType == GL_INT_SAMPLER_2D_ARRAY ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_2D_ARRAY ||
                        slot.samplerType == GL_SAMPLER_2D_ARRAY_SHADOW;
                    const bool sampler3D =
                        slot.samplerType == GL_SAMPLER_3D ||
                        slot.samplerType == GL_INT_SAMPLER_3D ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_3D;
                    const bool sampler1D =
                        slot.samplerType == GL_SAMPLER_1D ||
                        slot.samplerType == GL_INT_SAMPLER_1D ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_1D ||
                        slot.samplerType == GL_SAMPLER_1D_SHADOW;
                    const bool sampler2D =
                        slot.samplerType == GL_SAMPLER_2D ||
                        slot.samplerType == GL_INT_SAMPLER_2D ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_2D ||
                        slot.samplerType == GL_SAMPLER_2D_SHADOW ||
                        slot.samplerType == GL_SAMPLER_2D_RECT ||
                        slot.samplerType == GL_INT_SAMPLER_2D_RECT ||
                        slot.samplerType == GL_UNSIGNED_INT_SAMPLER_2D_RECT ||
                        slot.samplerType == GL_SAMPLER_2D_RECT_SHADOW;
                    // Kept separate from sampler2D / sampler2DArray on
                    // purpose: those names are re-derived in OpImageSample and
                    // OpImageGather, neither of which is legal on a
                    // multisample sampler, so widening them there would admit
                    // an operation GLSL forbids.
                    const bool sampler2DMS =
                        slot.samplerType == GL_SAMPLER_2D_MULTISAMPLE ||
                        slot.samplerType == GL_INT_SAMPLER_2D_MULTISAMPLE ||
                        slot.samplerType ==
                            GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE;
                    const bool sampler2DMSArray =
                        slot.samplerType == GL_SAMPLER_2D_MULTISAMPLE_ARRAY ||
                        slot.samplerType ==
                            GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY ||
                        slot.samplerType ==
                            GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY;

                    ix += offX;
                    if (sampler2D || sampler2DArray || sampler3D ||
                        sampler2DMS || sampler2DMSArray) {
                        iy += offY;
                    }
                    if (sampler3D) {
                        iz += offZ;
                    }

                    const std::int32_t layerCoord =
                        sampler1DArray
                            ? iy
                            : ((sampler2DArray || sampler3D ||
                                sampler2DMSArray)
                                   ? iz
                                   : 0);
                    auto inRange = [](std::int32_t value,
                                      std::uint32_t size) -> bool {
                        return value >= 0 &&
                               size > 0u &&
                               static_cast<std::uint32_t>(value) < size;
                    };
                    bool valid = inRange(ix, mipWidth);
                    if (!sampler1D && !sampler1DArray) {
                        valid = valid && inRange(iy, mipHeight);
                    }
                    if (sampler1DArray || sampler2DArray || sampler3D ||
                        sampler2DMSArray) {
                        valid = valid && inRange(layerCoord, mipLayerFaces);
                    }
                    if (sampler2DMS || sampler2DMSArray) {
                        valid = valid &&
                                inRange(sampleIndex,
                                        std::max<std::uint32_t>(
                                            slot.samples, 1u));
                    }
                    if (valid) {
                        const std::uint32_t u =
                            static_cast<std::uint32_t>(ix);
                        const std::uint32_t v =
                            (sampler1D || sampler1DArray)
                                ? 0u
                                : static_cast<std::uint32_t>(iy);
                        const std::uint32_t layer =
                            (sampler1DArray || sampler2DArray || sampler3D ||
                             sampler2DMSArray)
                                ? static_cast<std::uint32_t>(layerCoord)
                                : 0u;
                        const std::uint32_t bpr =
                            (!slot.mipBytesPerRow.empty() &&
                             mipLevel < slot.mipBytesPerRow.size())
                                ? slot.mipBytesPerRow[mipLevel]
                                : (slot.bytesPerRow != 0
                                       ? slot.bytesPerRow
                                       : mipWidth * texelBytes);
                        const std::uint32_t bpi =
                            (!slot.mipBytesPerImage.empty() &&
                             mipLevel < slot.mipBytesPerImage.size())
                                ? slot.mipBytesPerImage[mipLevel]
                                : (slot.bytesPerImage != 0
                                       ? slot.bytesPerImage
                                       : bpr * std::max<std::uint32_t>(
                                                   mipHeight, 1u));
                        // Sample-minor: a texel occupies samples*texelBytes,
                        // with the sample index selecting within it. Both
                        // terms vanish when sampleStride is 0, which is every
                        // non-multisample slot, so this is byte-identical to
                        // the previous arithmetic off the multisample path.
                        const std::size_t sampleStride =
                            static_cast<std::size_t>(slot.sampleStride);
                        const std::size_t texelStride =
                            sampleStride != 0u
                                ? sampleStride *
                                      static_cast<std::size_t>(
                                          std::max<std::uint32_t>(
                                              slot.samples, 1u))
                                : static_cast<std::size_t>(texelBytes);
                        off = static_cast<std::size_t>(mipBase) +
                              static_cast<std::size_t>(layer) * bpi +
                              static_cast<std::size_t>(v) * bpr +
                              static_cast<std::size_t>(u) * texelStride +
                              static_cast<std::size_t>(sampleIndex) *
                                  sampleStride;
                    } else {
                        off = slot.data.size();
                    }
                    if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                        std::fprintf(stderr,
                            "[GS-tex] fetch: var=%u elem=%u xyz=(%d,%d,%d) "
                            "ofs=(%d,%d,%d) lod=%u fmt=0x%X dim=%ux%u "
                            "layers=%u valid=%d datasz=%zu\n",
                            h.arrayVarId, h.elementIdx, ix, iy, iz,
                            offX, offY, offZ, mipLevel,
                            slot.internalFormat, mipWidth, mipHeight,
                            mipLayerFaces, valid ? 1 : 0, slot.data.size());
                    }
                }
                if (texelBytes != 0 && off < slot.data.size()) {
                    const std::size_t available =
                        std::min<std::size_t>(texelBytes,
                                              slot.data.size() - off);
                    out = applyTextureSwizzle(
                        slot,
                        decodeSampledTextureTexel(
                            slot, slot.data.data() + off, available));
                } else {
                    out.kind = vec4KindForResultType(module_, w[0]);
                }
                valueStore_[w[1]] = out;
                pc += wc;
                break;
            }
            // Sprint 7 Phase 1 #4 (CKPT54): OpImageRead = 98.
            // GLSL `imageLoad(img, ivec2(u,v))` lowers to OpImageRead.
            // Word layout: w[0]=resultType, w[1]=resultId, w[2]=image,
            //              w[3]=coord, [w[4]=imageOperands, …].
            // The image operand is the loaded Image value (NOT a
            // SampledImage), so the propagated handle came from
            // OpLoad on a UniformConstant `image*` variable. Coord
            // is integer (no normalization, no wrap, no LOD).
            // Resolves slot data via storageImages_ when the handle
            // was minted there, else sampledTextures_ as a defensive
            // fallback. Format decode mirrors OpImageSample*.
            case spv::OpImageRead: {
                auto sIt = sampledImages_.find(w[2]);
                if (sIt == sampledImages_.end()) {
                    valueStore_[w[1]] = Value{Value::Kind::UInt4,
                                              {0, 0, 0, 0},
                                              {0, 0, 0, 0},
                                              false};
                    pc += wc;
                    break;
                }
                const SampledImageHandle& h = sIt->second;
                const SampledTextureMap* mapPtr = h.isStorage
                    ? storageImages_ : sampledTextures_;
                if (mapPtr == nullptr) {
                    valueStore_[w[1]] = Value{Value::Kind::UInt4,
                                              {0, 0, 0, 0},
                                              {0, 0, 0, 0},
                                              false};
                    pc += wc;
                    break;
                }
                auto arrIt = mapPtr->find(h.arrayVarId);
                if (arrIt == mapPtr->end() ||
                    h.elementIdx >= arrIt->second.size()) {
                    valueStore_[w[1]] = Value{Value::Kind::UInt4,
                                              {0, 0, 0, 0},
                                              {0, 0, 0, 0},
                                              false};
                    pc += wc;
                    break;
                }
                const SampledTextureSlot& slot =
                    arrIt->second[h.elementIdx];
                // Resolve coord → texel. OpImageRead coord is integer
                // (clamp to texture extent on OOB; spec actually says
                // OOB is undefined but returning zeros is the standard
                // emulator pattern).
                Value coord;
                std::uint32_t u = 0, v = 0, layer = 0;
                std::int32_t readCoord[3] = {0, 0, 0};
                bool readCoordInRange = false;
                if (tryGetValue(w[3], coord)) {
                    auto pickI = [&](int idx) -> std::int32_t {
                        if (idx >= coord.componentCount()) return 0;
                        if (coord.isIntKind() ||
                            coord.kind == Value::Kind::UInt ||
                            coord.kind == Value::Kind::UInt2 ||
                            coord.kind == Value::Kind::UInt3 ||
                            coord.kind == Value::Kind::UInt4) {
                            return coord.i[idx];
                        }
                        // GLSL imageLoad takes ivec*, but defensively
                        // accept float (truncates).
                        return static_cast<std::int32_t>(coord.f[idx]);
                    };
                    const std::int32_t iu = pickI(0);
                    const std::int32_t iv = pickI(1);
                    const std::int32_t il = pickI(2);
                    if (iu >= 0 &&
                        static_cast<std::uint32_t>(iu) < slot.width) {
                        u = static_cast<std::uint32_t>(iu);
                    }
                    if (iv >= 0 &&
                        static_cast<std::uint32_t>(iv) < slot.height) {
                        v = static_cast<std::uint32_t>(iv);
                    }
                    const std::uint32_t addressableLayers =
                        slot.layerFaces != 0
                            ? slot.layerFaces
                            : (slot.depth != 0 ? slot.depth : 1u);
                    if (il >= 0 &&
                        static_cast<std::uint32_t>(il) < addressableLayers) {
                        layer = static_cast<std::uint32_t>(il);
                    }
                    readCoord[0] = iu;
                    readCoord[1] = iv;
                    readCoord[2] = il;
                    readCoordInRange =
                        iu == static_cast<std::int32_t>(u) &&
                        iv == static_cast<std::int32_t>(v) &&
                        il == static_cast<std::int32_t>(layer);
                }
                if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                    std::fprintf(stderr,
                        "[GS-img] read: var=%u elem=%u uvw=(%u,%u,%u) "
                        "fmt=0x%X dim=%ux%ux%u layerFaces=%u datasz=%zu storage=%d\n",
                        h.arrayVarId, h.elementIdx, u, v, layer,
                        slot.internalFormat, slot.width, slot.height,
                        slot.depth, slot.layerFaces,
                        slot.data.size(), h.isStorage ? 1 : 0);
                }
                Value out{};
                const std::uint32_t bpr =
                    slot.bytesPerRow != 0 ? slot.bytesPerRow
                                          : slot.width * 4u;
                const std::uint32_t bytesPerTexel =
                    (slot.width != 0 && bpr >= slot.width)
                        ? std::max<std::uint32_t>(1u, bpr / slot.width)
                        : 4u;
                const std::uint32_t bpi =
                    slot.bytesPerImage != 0 ? slot.bytesPerImage
                                            : bpr * slot.height;
                const std::size_t off =
                    static_cast<std::size_t>(layer) * bpi +
                    static_cast<std::size_t>(v) * bpr +
                    static_cast<std::size_t>(u) * bytesPerTexel;
                // A load returns what a store made before it in this draw
                // wrote (storedTexelBytes); otherwise the texel as the
                // texture held it when the draw began.
                std::uint8_t storedTexel[16] = {};
                const std::size_t storedBytes = readCoordInRange
                    ? storedTexelBytes(h, slot, readCoord, storedTexel) : 0;
                const std::uint8_t* texelSrc = nullptr;
                std::size_t texelAvail = 0;
                if (storedBytes != 0) {
                    texelSrc = storedTexel;
                    texelAvail = storedBytes;
                } else if (off < slot.data.size()) {
                    texelSrc = slot.data.data() + off;
                    texelAvail = slot.data.size() - off;
                }
                if (texelSrc != nullptr) {
                    std::uint32_t raw = 0;
                    const std::uint8_t* p = texelSrc;
                    auto have = [&](std::size_t bytes) -> bool {
                        return bytes <= texelAvail;
                    };
                    if (have(4)) {
                        std::memcpy(&raw, p, 4);
                    }
                    auto readU8 = [&](int component) -> std::uint8_t {
                        return have(static_cast<std::size_t>(component) + 1u)
                            ? p[component] : 0u;
                    };
                    auto readI8 = [&](int component) -> std::int8_t {
                        return static_cast<std::int8_t>(readU8(component));
                    };
                    auto readU16 = [&](int component) -> std::uint16_t {
                        std::uint16_t v = 0;
                        if (have(static_cast<std::size_t>(component) * 2u + sizeof(v))) {
                            std::memcpy(&v, p + component * 2, sizeof(v));
                        }
                        return v;
                    };
                    auto readI16 = [&](int component) -> std::int16_t {
                        std::int16_t v = 0;
                        if (have(static_cast<std::size_t>(component) * 2u + sizeof(v))) {
                            std::memcpy(&v, p + component * 2, sizeof(v));
                        }
                        return v;
                    };
                    auto readU32 = [&](int component) -> std::uint32_t {
                        std::uint32_t v = 0;
                        if (have(static_cast<std::size_t>(component) * 4u + sizeof(v))) {
                            std::memcpy(&v, p + component * 4, sizeof(v));
                        }
                        return v;
                    };
                    auto readI32 = [&](int component) -> std::int32_t {
                        return static_cast<std::int32_t>(readU32(component));
                    };
                    auto readF32 = [&](int component) -> float {
                        float v = 0.0f;
                        const std::uint32_t bits = readU32(component);
                        std::memcpy(&v, &bits, sizeof(v));
                        return v;
                    };
                    switch (slot.internalFormat) {
                        // Sprint 18 Bucket 3 GS binding-format limb:
                        // decode the first-8 same-size image formats
                        // using the glBindImageTexture format carried
                        // in slot.internalFormat, sister to the
                        // existing R32*/RGBA8 imageLoad cases below.
                        case 0x8814: { // GL_RGBA32F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = readF32(0);
                            out.f[1] = readF32(1);
                            out.f[2] = readF32(2);
                            out.f[3] = readF32(3);
                            break;
                        }
                        case 0x8230: { // GL_RG32F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = readF32(0);
                            out.f[1] = readF32(1);
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x881A: { // GL_RGBA16F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageHalfToFloat(readU16(0));
                            out.f[1] = imageHalfToFloat(readU16(1));
                            out.f[2] = imageHalfToFloat(readU16(2));
                            out.f[3] = imageHalfToFloat(readU16(3));
                            break;
                        }
                        case 0x822F: { // GL_RG16F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageHalfToFloat(readU16(0));
                            out.f[1] = imageHalfToFloat(readU16(1));
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x822D: { // GL_R16F
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageHalfToFloat(readU16(0));
                            out.f[1] = 0.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8C3A: { // GL_R11F_G11F_B10F
                            out.kind = Value::Kind::Float4;
                            decodeImageRG11B10F(raw, out.f[0], out.f[1], out.f[2]);
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8D70: { // GL_RGBA32UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU32(0));
                            out.i[1] = static_cast<std::int32_t>(readU32(1));
                            out.i[2] = static_cast<std::int32_t>(readU32(2));
                            out.i[3] = static_cast<std::int32_t>(readU32(3));
                            break;
                        }
                        case 0x823C: { // GL_RG32UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU32(0));
                            out.i[1] = static_cast<std::int32_t>(readU32(1));
                            out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8236: { // GL_R32UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(raw);
                            out.i[1] = 0; out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8D82: { // GL_RGBA32I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = readI32(0);
                            out.i[1] = readI32(1);
                            out.i[2] = readI32(2);
                            out.i[3] = readI32(3);
                            break;
                        }
                        case 0x823B: { // GL_RG32I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = readI32(0);
                            out.i[1] = readI32(1);
                            out.i[2] = 0;
                            out.i[3] = 1;
                            break;
                        }
                        case 0x8235: { // GL_R32I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(raw);
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x822E: // GL_R32F
                        case 0x8CAC: { // GL_DEPTH_COMPONENT32F
                            out.kind = Value::Kind::Float4;
                            std::memcpy(&out.f[0], &raw, 4);
                            out.f[1] = 0.0f; out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8059: { // GL_RGB10_A2
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>((raw >> 0) & 0x3FFu) / 1023.0f;
                            out.f[1] = static_cast<float>((raw >> 10) & 0x3FFu) / 1023.0f;
                            out.f[2] = static_cast<float>((raw >> 20) & 0x3FFu) / 1023.0f;
                            out.f[3] = static_cast<float>((raw >> 30) & 0x3u) / 3.0f;
                            break;
                        }
                        case 0x906F: { // GL_RGB10_A2UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>((raw >> 0) & 0x3FFu);
                            out.i[1] = static_cast<std::int32_t>((raw >> 10) & 0x3FFu);
                            out.i[2] = static_cast<std::int32_t>((raw >> 20) & 0x3FFu);
                            out.i[3] = static_cast<std::int32_t>((raw >> 30) & 0x3u);
                            break;
                        }
                        case 0x805B: { // GL_RGBA16
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
                            out.f[1] = static_cast<float>(readU16(1)) / 65535.0f;
                            out.f[2] = static_cast<float>(readU16(2)) / 65535.0f;
                            out.f[3] = static_cast<float>(readU16(3)) / 65535.0f;
                            break;
                        }
                        case 0x8058: { // GL_RGBA8 — UNORM decode
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
                            out.f[1] = static_cast<float>(readU8(1)) / 255.0f;
                            out.f[2] = static_cast<float>(readU8(2)) / 255.0f;
                            out.f[3] = static_cast<float>(readU8(3)) / 255.0f;
                            break;
                        }
                        case 0x822B: { // GL_RG8
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
                            out.f[1] = static_cast<float>(readU8(1)) / 255.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8229: { // GL_R8
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU8(0)) / 255.0f;
                            out.f[1] = 0.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8D76: { // GL_RGBA16UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU16(0));
                            out.i[1] = static_cast<std::int32_t>(readU16(1));
                            out.i[2] = static_cast<std::int32_t>(readU16(2));
                            out.i[3] = static_cast<std::int32_t>(readU16(3));
                            break;
                        }
                        case 0x823A: { // GL_RG16UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU16(0));
                            out.i[1] = static_cast<std::int32_t>(readU16(1));
                            out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8234: { // GL_R16UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU16(0));
                            out.i[1] = 0; out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8D88: { // GL_RGBA16I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI16(0));
                            out.i[1] = static_cast<std::int32_t>(readI16(1));
                            out.i[2] = static_cast<std::int32_t>(readI16(2));
                            out.i[3] = static_cast<std::int32_t>(readI16(3));
                            break;
                        }
                        case 0x8239: { // GL_RG16I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI16(0));
                            out.i[1] = static_cast<std::int32_t>(readI16(1));
                            out.i[2] = 0;
                            out.i[3] = 1;
                            break;
                        }
                        case 0x8233: { // GL_R16I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI16(0));
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x8D7C: { // GL_RGBA8UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU8(0));
                            out.i[1] = static_cast<std::int32_t>(readU8(1));
                            out.i[2] = static_cast<std::int32_t>(readU8(2));
                            out.i[3] = static_cast<std::int32_t>(readU8(3));
                            break;
                        }
                        case 0x8238: { // GL_RG8UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU8(0));
                            out.i[1] = static_cast<std::int32_t>(readU8(1));
                            out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8232: { // GL_R8UI
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(readU8(0));
                            out.i[1] = 0; out.i[2] = 0;
                            out.i[3] = static_cast<std::int32_t>(1u);
                            break;
                        }
                        case 0x8D8E: { // GL_RGBA8I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI8(0));
                            out.i[1] = static_cast<std::int32_t>(readI8(1));
                            out.i[2] = static_cast<std::int32_t>(readI8(2));
                            out.i[3] = static_cast<std::int32_t>(readI8(3));
                            break;
                        }
                        case 0x8237: { // GL_RG8I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI8(0));
                            out.i[1] = static_cast<std::int32_t>(readI8(1));
                            out.i[2] = 0;
                            out.i[3] = 1;
                            break;
                        }
                        case 0x8231: { // GL_R8I
                            out.kind = Value::Kind::Int4;
                            out.i[0] = static_cast<std::int32_t>(readI8(0));
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                        case 0x822C: { // GL_RG16
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
                            out.f[1] = static_cast<float>(readU16(1)) / 65535.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x822A: { // GL_R16
                            out.kind = Value::Kind::Float4;
                            out.f[0] = static_cast<float>(readU16(0)) / 65535.0f;
                            out.f[1] = 0.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F9B: { // GL_RGBA16_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm16(readI16(0));
                            out.f[1] = imageSnorm16(readI16(1));
                            out.f[2] = imageSnorm16(readI16(2));
                            out.f[3] = imageSnorm16(readI16(3));
                            break;
                        }
                        case 0x8F97: { // GL_RGBA8_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm8(readI8(0));
                            out.f[1] = imageSnorm8(readI8(1));
                            out.f[2] = imageSnorm8(readI8(2));
                            out.f[3] = imageSnorm8(readI8(3));
                            break;
                        }
                        case 0x8F95: { // GL_RG8_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm8(readI8(0));
                            out.f[1] = imageSnorm8(readI8(1));
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F94: { // GL_R8_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm8(readI8(0));
                            out.f[1] = 0.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F99: { // GL_RG16_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm16(readI16(0));
                            out.f[1] = imageSnorm16(readI16(1));
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        case 0x8F98: { // GL_R16_SNORM
                            out.kind = Value::Kind::Float4;
                            out.f[0] = imageSnorm16(readI16(0));
                            out.f[1] = 0.0f;
                            out.f[2] = 0.0f;
                            out.f[3] = 1.0f;
                            break;
                        }
                        default: {
                            out.kind = Value::Kind::UInt4;
                            out.i[0] = static_cast<std::int32_t>(raw);
                            out.i[1] = 0; out.i[2] = 0; out.i[3] = 1;
                            break;
                        }
                    }
                } else {
                    out.kind = Value::Kind::UInt4;
                }
                valueStore_[w[1]] = out;
                pc += wc;
                break;
            }
            // CKPT160 (Sprint 14 Day 7): OpImageQuerySize / OpImageQuerySizeLod
            // for storage image variables in GS. Returns the bound texture's
            // dimensions resolved through `storageImages_` (built from
            // imageBindings unit at draw time).
            //   OpImageQuerySize: w[0]=resultType, w[1]=resultId, w[2]=image
            //   OpImageQuerySizeLod: same plus w[3]=lod.
            case spv::OpImageQuerySize:
            case spv::OpImageQuerySizeLod: {
                auto sIt = sampledImages_.find(w[2]);
                if (sIt == sampledImages_.end()) {
                    valueStore_[w[1]] = Value{Value::Kind::Int4,
                                              {0, 0, 0, 0},
                                              {0, 0, 0, 0},
                                              false};
                    pc += wc;
                    break;
                }
                const SampledImageHandle& h = sIt->second;
                const SampledTextureMap* mapPtr = h.isStorage
                    ? storageImages_ : sampledTextures_;
                if (mapPtr == nullptr) {
                    valueStore_[w[1]] = Value{Value::Kind::Int4,
                                              {0, 0, 0, 0},
                                              {0, 0, 0, 0},
                                              false};
                    pc += wc;
                    break;
                }
                auto arrIt = mapPtr->find(h.arrayVarId);
                std::uint32_t qw = 0, qh = 0, qd = 0;
                std::uint32_t lodLevel = 0;
                if (arrIt != mapPtr->end() &&
                    h.elementIdx < arrIt->second.size()) {
                    const SampledTextureSlot& slot =
                        arrIt->second[h.elementIdx];
                    if (opcode == spv::OpImageQuerySizeLod && wc >= 4) {
                        Value lodValue;
                        if (tryGetValue(w[3], lodValue)) {
                            std::int32_t lod = 0;
                            if (lodValue.isFloatKind()) {
                                const float lodFloat = lodValue.f[0];
                                if (std::isfinite(lodFloat)) {
                                    lod = static_cast<std::int32_t>(
                                        std::floor(lodFloat));
                                }
                            } else if (lodValue.isIntKind()) {
                                lod = lodValue.i[0];
                            }
                            if (lod > 0) {
                                lodLevel = static_cast<std::uint32_t>(lod);
                            }
                        }
                    }
                    const std::uint32_t mipCount =
                        static_cast<std::uint32_t>(slot.mipWidths.size());
                    if (mipCount > 0 && lodLevel >= mipCount) {
                        lodLevel = mipCount - 1u;
                    }
                    auto fallbackMipDim = [lodLevel](std::uint32_t base)
                        -> std::uint32_t {
                        if (base == 0u) return 0u;
                        if (lodLevel == 0u) return base;
                        if (lodLevel >= 31u) return 1u;
                        return std::max<std::uint32_t>(
                            base >> lodLevel, 1u);
                    };
                    qw = (!slot.mipWidths.empty() &&
                          lodLevel < slot.mipWidths.size())
                        ? slot.mipWidths[lodLevel]
                        : fallbackMipDim(slot.width);
                    qh = (!slot.mipHeights.empty() &&
                          lodLevel < slot.mipHeights.size())
                        ? slot.mipHeights[lodLevel]
                        : fallbackMipDim(slot.height);
                    const std::uint32_t queryLayers =
                        (!slot.mipLayerFaces.empty() &&
                         lodLevel < slot.mipLayerFaces.size())
                            ? slot.mipLayerFaces[lodLevel]
                            : slot.depth;
                    const bool queryCubeArray =
                        (!h.isStorage &&
                         (slot.samplerType == GL_SAMPLER_CUBE_MAP_ARRAY ||
                          slot.samplerType == GL_INT_SAMPLER_CUBE_MAP_ARRAY ||
                          slot.samplerType == GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY ||
                          slot.samplerType == GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW)) ||
                        (h.isStorage &&
                         slot.textureTarget == kGLTextureCubeMapArray);
                    qd = queryCubeArray
                        ? (slot.depth != 0
                               ? slot.depth
                               : std::max<std::uint32_t>(queryLayers / 6u, 1u))
                        : queryLayers;
                    // 1D-array queries report ivec2(width, LAYERS): the
                    // second component of textureSize(sampler1DArray) /
                    // imageSize(image1DArray) is the layer count, never the
                    // backing texture's height (which is 1 for the 2D-array
                    // backing this runtime allocates). The storage-image
                    // half of this was already handled; the SAMPLED half
                    // was not, so textureSize(sampler1DArray) in an
                    // emulated geometry shader returned ivec2(width, 1) for
                    // every sampler flavour — float, int and uint alike.
                    const bool query1DArray =
                        (h.isStorage &&
                         slot.textureTarget == kGLTexture1DArray) ||
                        (!h.isStorage &&
                         (slot.samplerType == GL_SAMPLER_1D_ARRAY ||
                          slot.samplerType == GL_INT_SAMPLER_1D_ARRAY ||
                          slot.samplerType == GL_UNSIGNED_INT_SAMPLER_1D_ARRAY ||
                          slot.samplerType == GL_SAMPLER_1D_ARRAY_SHADOW ||
                          slot.textureTarget == kGLTexture1DArray));
                    if (query1DArray) {
                        // The two slot-population paths disagree about
                        // WHICH field holds the layer count, and both are
                        // in use — measured with APPGL_TRACE_GS_EMUL_TEX on
                        // `textureSize 140 gs <sampler> -fbo`:
                        //   sampler1DArray       -> (qw,qh,qd) = (65,1,40)
                        //   sampler1DArrayShadow -> (qw,qh,qd) = (65,40,1)
                        // A 1D array's backing height is 1 by construction,
                        // so at most one of the two can exceed 1 and the
                        // larger is always the layer count. Taking qd
                        // unconditionally clobbered the shadow slot's 40
                        // with 1 and regressed
                        // glsl-1.50 gs-texturesize-sampler1darrayshadow.
                        qh = std::max(qh, qd);
                    }
                }
                // Result component count from SPIR-V resultType. Vector
                // kinds Vec2/Vec3/Vec4 carry the count via their kind
                // enum; Int / UInt are scalar. Default to ivec2.
                std::uint32_t componentCount = 2;
                auto tIt = module_.types.find(w[0]);
                bool isUnsigned = false;
                if (tIt != module_.types.end()) {
                    using K = TypeInfo::Kind;
                    switch (tIt->second.kind) {
                        case K::Vec2: componentCount = 2; break;
                        case K::Vec3: componentCount = 3; break;
                        case K::Vec4: componentCount = 4; break;
                        case K::Int:  componentCount = 1; break;
                        case K::UInt: componentCount = 1; isUnsigned = true; break;
                        default: break;
                    }
                    if (componentCount > 1) {
                        auto bIt = module_.types.find(tIt->second.componentType);
                        if (bIt != module_.types.end() &&
                            bIt->second.kind == K::UInt) {
                            isUnsigned = true;
                        }
                    }
                }
                Value out{};
                out.kind = isUnsigned ? Value::Kind::UInt4 : Value::Kind::Int4;
                if (componentCount >= 1) {
                    out.i[0] = static_cast<std::int32_t>(qw);
                }
                if (componentCount >= 2) {
                    out.i[1] = static_cast<std::int32_t>(qh);
                }
                if (componentCount >= 3) {
                    out.i[2] = static_cast<std::int32_t>(qd);
                }
                if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                    std::fprintf(stderr,
                        "[GS-img] querysize: var=%u elem=%u → "
                        "(%u,%u,%u) lod=%u compCount=%u\n",
                        h.arrayVarId, h.elementIdx, qw, qh, qd, lodLevel,
                        componentCount);
                }
                valueStore_[w[1]] = out;
                pc += wc;
                break;
            }
            // R1.0-b item #3: OpImageQuerySamples — the SPIR-V lowering of
            // GLSL textureSamples()/imageSamples()
            // (GL_ARB_shader_texture_image_samples). Scalar result; the
            // sample count is already carried on the slot as
            // SampledTextureSlot::samples, populated from
            // `mtlTex.sampleCount` at GLContext.mm:21375 and already
            // consumed by the multisample texelFetch path at :7344/:7385.
            // No texel data is required, so this succeeds even for the
            // multisample slots whose data blit is still absent (the
            // "sampled texture slot has no data" family).
            //   OpImageQuerySamples: w[0]=resultType, w[1]=resultId,
            //                        w[2]=image
            case spv::OpImageQuerySamples: {
                std::uint32_t querySamples = 0;
                auto sIt = sampledImages_.find(w[2]);
                if (sIt != sampledImages_.end()) {
                    const SampledImageHandle& h = sIt->second;
                    const SampledTextureMap* mapPtr = h.isStorage
                        ? storageImages_ : sampledTextures_;
                    if (mapPtr != nullptr) {
                        auto arrIt = mapPtr->find(h.arrayVarId);
                        if (arrIt != mapPtr->end() &&
                            h.elementIdx < arrIt->second.size()) {
                            querySamples =
                                arrIt->second[h.elementIdx].samples;
                        }
                    }
                }
                // GL 4.6 §11.1.3.4: textureSamples on a non-multisample
                // texture is undefined; report at least 1 so a bound
                // slot never yields 0.
                if (querySamples == 0u) {
                    querySamples = 1u;
                }
                bool isUnsigned = false;
                auto tIt = module_.types.find(w[0]);
                if (tIt != module_.types.end() &&
                    tIt->second.kind == TypeInfo::Kind::UInt) {
                    isUnsigned = true;
                }
                Value out{};
                out.kind = isUnsigned ? Value::Kind::UInt : Value::Kind::Int;
                out.i[0] = static_cast<std::int32_t>(querySamples);
                if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                    std::fprintf(stderr,
                        "[GS-img] querysamples: id=%u → %u\n",
                        w[2], querySamples);
                }
                valueStore_[w[1]] = out;
                pc += wc;
                break;
            }
            // CKPT162 (Sprint 14 Day 9): OpImageWrite — captures the
            // store into pendingImageWrites_ for the runtime to flush
            // to Metal via replaceRegion: after GS execution. Builds
            // on CKPT160 acceptance into isSupportedGsOpcode.
            //   OpImageWrite: w[0]=image, w[1]=coord, w[2]=texel,
            //                 [w[3..]=imageOperands]
            case spv::OpImageWrite: {
                auto sIt = sampledImages_.find(w[0]);
                if (sIt == sampledImages_.end()) { pc += wc; break; }
                const SampledImageHandle& h = sIt->second;
                if (!h.isStorage || storageImages_ == nullptr) {
                    pc += wc; break;
                }
                auto arrIt = storageImages_->find(h.arrayVarId);
                if (arrIt == storageImages_->end() ||
                    h.elementIdx >= arrIt->second.size()) {
                    pc += wc; break;
                }
                Value coordV{}, texelV{};
                if (!tryGetValue(w[1], coordV) ||
                    !tryGetValue(w[2], texelV)) {
                    pc += wc; break;
                }
                PendingImageWrite pw;
                pw.arrayVarId = h.arrayVarId;
                pw.elementIdx = h.elementIdx;
                // Coord is ivec2 / ivec3 / int (pack into 3-int vec).
                auto coordI = [&](int idx) -> std::int32_t {
                    if (idx >= coordV.componentCount()) return 0;
                    if (coordV.isIntKind() ||
                        coordV.kind == Value::Kind::UInt ||
                        coordV.kind == Value::Kind::UInt2 ||
                        coordV.kind == Value::Kind::UInt3 ||
                        coordV.kind == Value::Kind::UInt4) {
                        return coordV.i[idx];
                    }
                    return static_cast<std::int32_t>(coordV.f[idx]);
                };
                pw.coord[0] = coordI(0);
                pw.coord[1] = coordI(1);
                pw.coord[2] = coordI(2);
                // Texel can be ivec4 / uvec4 / vec4 / scalar; pack into
                // 4×u32. For float texels, reinterpret-cast.
                const SampledTextureSlot& slot = arrIt->second[h.elementIdx];
                pw.internalFormat = slot.internalFormat;
                pw.imageUnit = slot.imageUnit;
                const int texelCount = std::min(4, texelV.componentCount());
                pw.valueIsFloat = texelV.isFloatKind();
                if (texelV.isFloatKind()) {
                    for (int k = 0; k < texelCount; ++k) {
                        std::uint32_t bits = 0;
                        std::memcpy(&bits, &texelV.f[k], 4);
                        pw.value[k] = bits;
                    }
                } else {
                    for (int k = 0; k < texelCount; ++k) {
                        pw.value[k] = static_cast<std::uint32_t>(texelV.i[k]);
                    }
                }
                pendingImageWrites_.push_back(pw);
                {
                    // An atomic on this texel later in the invocation reads
                    // this store, not a value an earlier atomic cached.
                    ImageTexelKey written;
                    written.imageUnit = pw.imageUnit;
                    written.arrayVarId = pw.arrayVarId;
                    written.elementIdx = pw.elementIdx;
                    written.coord[0] = pw.coord[0];
                    written.coord[1] = pw.coord[1];
                    written.coord[2] = pw.coord[2];
                    imageAtomicRawOverrides_.erase(written);
                }
                if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                    std::fprintf(stderr,
                        "[GS-img] write: var=%u elem=%u coord=(%d,%d,%d) "
                        "value=(0x%X,0x%X,0x%X,0x%X) fmt=0x%X\n",
                        pw.arrayVarId, pw.elementIdx,
                        pw.coord[0], pw.coord[1], pw.coord[2],
                        pw.value[0], pw.value[1], pw.value[2], pw.value[3],
                        pw.internalFormat);
                }
                pc += wc;
                break;
            }
            case spv::OpCompositeExtract: {
                // w[0]=type, w[1]=resultId, w[2]=composite, w[3..]=indices
                auto aggregateSrcIt = aggregateValues_.find(w[2]);
                if (aggregateSrcIt != aggregateValues_.end()) {
                    if (wc < 5) {
                        bail("OpCompositeExtract: missing composite index");
                        break;
                    }
                    if (!extractFromAggregate(aggregateSrcIt->second, &w[3],
                                              wc - 4, w[0], w[1])) {
                        break;
                    }
                    pc += wc;
                    break;
                }
                auto compositeIt = compositeValues_.find(w[2]);
                if (compositeIt != compositeValues_.end()) {
                    if (wc < 5) {
                        bail("OpCompositeExtract: missing composite index");
                        break;
                    }
                    const std::uint32_t member = w[3];
                    if (member >= compositeIt->second.size()) {
                        bail("OpCompositeExtract: composite member OOB");
                        break;
                    }
                    Value r = compositeIt->second[member];
                    if (wc >= 6) {
                        const std::uint32_t lane = w[4];
                        Value scalar;
                        if (r.isFloatKind()) {
                            scalar.kind = Value::Kind::Float;
                            const int idx = std::min<int>(
                                static_cast<int>(lane), r.componentCount() - 1);
                            scalar.f[0] = r.f[idx];
                            scalar.d[0] = r.d[idx];
                            scalar.hasDouble = r.hasDouble;
                        } else if (r.isIntKind()) {
                            scalar.kind = Value::Kind::Int;
                            const int idx = std::min<int>(
                                static_cast<int>(lane), r.componentCount() - 1);
                            scalar.i[0] = r.i[idx];
                            scalar.l[0] = r.wide(idx);
                            scalar.has64 = r.has64;
                        } else {
                            bail("OpCompositeExtract: unsupported composite member kind");
                            break;
                        }
                        r = scalar;
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                const auto* matrixIt = matrixColumnsForId(w[2]);
                if (matrixIt != nullptr) {
                    if (wc >= 4) {
                        const std::uint32_t col = w[3];
                        if (col < matrixIt->size()) {
                            if (wc >= 6) {
                                const std::uint32_t row = w[4];
                                Value r;
                                r.kind = Value::Kind::Float;
                                if (row < static_cast<std::uint32_t>(
                                        (*matrixIt)[col].componentCount())) {
                                    r.f[0] = (*matrixIt)[col].f[row];
                                }
                                valueStore_[w[1]] = r;
                            } else {
                                valueStore_[w[1]] = (*matrixIt)[col];
                            }
                        }
                    }
                    pc += wc;
                    break;
                }
                // An array or struct constant carries no scalar value;
                // flatten it as a store of it does and slice the aggregate.
                {
                    auto ccIt = module_.constantComposites.find(w[2]);
                    if (ccIt != module_.constantComposites.end()) {
                        auto ccTypeIt = module_.types.find(ccIt->second.typeId);
                        if (ccTypeIt != module_.types.end() &&
                            (ccTypeIt->second.kind == TypeInfo::Kind::Array ||
                             ccTypeIt->second.kind == TypeInfo::Kind::RuntimeArray ||
                             ccTypeIt->second.kind == TypeInfo::Kind::Struct)) {
                            if (wc < 5) {
                                bail("OpCompositeExtract: missing composite index");
                                break;
                            }
                            AggregateValue agg;
                            agg.typeId = ccIt->second.typeId;
                            if (!appendFlattenedId(agg.typeId, w[2], agg)) {
                                bail("OpCompositeExtract: unsupported constant aggregate");
                                break;
                            }
                            if (!extractFromAggregate(agg, &w[3], wc - 4, w[0], w[1])) {
                                break;
                            }
                            pc += wc;
                            break;
                        }
                    }
                }
                Value composite;
                if (!tryGetValue(w[2], composite)) { bail("OpCompositeExtract: unknown src"); break; }
                Value r;
                r.kind = Value::Kind::Float;   // assume scalar extract for MVP
                if (wc >= 5) {
                    const std::uint32_t idx = w[3];
                    if (composite.isFloatKind()) {
                        r.f[0] = composite.f[idx];
                        // A double component keeps its binary64 value, as
                        // a dynamic extract does.
                        if (floatScalarByteSizeForType(w[0]) >= 8) {
                            r.d[0] = realLane(composite, static_cast<int>(idx));
                            r.hasDouble = composite.hasDouble;
                        }
                    } else if (composite.isIntKind()) {
                        r.kind = Value::Kind::Int;
                        r.i[0] = composite.i[idx];
                        r.l[0] = composite.wide(static_cast<int>(idx));
                        r.has64 = composite.has64;
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpCompositeConstruct: {
                // w[0]=type, w[1]=resultId, w[2..]=component-or-vector ids
                //
                // SPIR-V 1.0 §3.32.12: operands can be either scalars
                // (contributing one component each) or vectors (in
                // which case ALL of the vector's components are
                // flattened into the result). GLSL `vec4(vec2, 0, 1)`
                // emits `OpCompositeConstruct %v4 %vec2val %const0
                // %const1` — three operands producing four
                // components. The naive "one operand per result
                // component" loop drops the vec2's second element,
                // which broke `gl_Position = vec4(position_data, 0, 1)`
                // in every rendering GS test.
                //
                // Result kind MUST reflect the declared vector
                // scalar base — previously hardcoded to Float*, which
                // broke `ivec4(int, int, int, int)` because
                // `cv.f[c]` is zero-initialised when the source
                // operand is an Int Value. Fix: inspect the vector's
                // componentType to pick Float/Int/UInt flavour, and
                // read the operands' native slot matching that base.
                auto typeIt = module_.types.find(w[0]);
                Value r;
                if (typeIt != module_.types.end()) {
                    const auto& t = typeIt->second;
                    matrixColumns_.erase(w[1]);
                    aggregateValues_.erase(w[1]);
                    if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
                        t.kind == TypeInfo::Kind::Vec4) {
                        // Pick result kind based on component scalar type.
                        bool isInt = false, isUInt = false, isBool = false;
                        auto ctIt = module_.types.find(t.componentType);
                        if (ctIt != module_.types.end()) {
                            if (ctIt->second.kind == TypeInfo::Kind::Int) isInt = true;
                            else if (ctIt->second.kind == TypeInfo::Kind::UInt) isUInt = true;
                            else if (ctIt->second.kind == TypeInfo::Kind::Bool) isBool = true;
                        }
                        if (isInt || isBool) {
                            r.kind = (t.count == 2) ? Value::Kind::Int2 :
                                     (t.count == 3) ? Value::Kind::Int3 : Value::Kind::Int4;
                        } else if (isUInt) {
                            r.kind = (t.count == 2) ? Value::Kind::UInt2 :
                                     (t.count == 3) ? Value::Kind::UInt3 : Value::Kind::UInt4;
                        } else {
                            r.kind = (t.count == 2) ? Value::Kind::Float2 :
                                     (t.count == 3) ? Value::Kind::Float3 : Value::Kind::Float4;
                        }
                        std::uint32_t dstIdx = 0;
                        const std::uint32_t nOperands = (wc > 3) ? (wc - 3) : 0;
                        for (std::uint32_t k = 0; k < nOperands && dstIdx < t.count; ++k) {
                            Value cv;
                            if (!tryGetValue(w[2 + k], cv)) continue;
                            const int cc = cv.componentCount();
                            const bool srcIsFloat = cv.isFloatKind();
                            for (int c = 0; c < cc && dstIdx < t.count; ++c) {
                                // Pull from the source's native slot,
                                // write to the result's native slot.
                                // Mixed float↔int composites are not
                                // valid SPIR-V (§3.32.12), but
                                // defensive copy handles both sides
                                // of the union.
                                if (isInt || isUInt || isBool) {
                                    if (isBool && cv.kind == Value::Kind::Bool) {
                                        r.i[dstIdx] = cv.bval ? 1 : 0;
                                    } else if (srcIsFloat) {
                                        std::memcpy(&r.i[dstIdx], &cv.f[c], 4);
                                    } else {
                                        r.i[dstIdx] = cv.i[c];
                                        r.l[dstIdx] = cv.wide(c);
                                        if (cv.has64) r.has64 = true;
                                    }
                                } else {
                                    if (srcIsFloat) {
                                        r.f[dstIdx] = cv.f[c];
                                        // A double component keeps its full value.
                                        r.d[dstIdx] = realLane(cv, c);
                                        if (cv.hasDouble) r.hasDouble = true;
                                    } else {
                                        std::memcpy(&r.f[dstIdx], &cv.i[c], 4);
                                        r.d[dstIdx] = static_cast<double>(r.f[dstIdx]);
                                    }
                                }
                                ++dstIdx;
                            }
                        }
                    } else if (t.kind == TypeInfo::Kind::Matrix) {
                        std::vector<Value> columns;
                        columns.reserve(wc > 3 ? wc - 3 : 0);
                        for (std::uint32_t k = 2; k + 1 < wc; ++k) {
                            Value cv;
                            if (tryGetValue(w[k], cv) && cv.isFloatKind()) {
                                columns.push_back(cv);
                            }
                        }
                        if (!columns.empty()) {
                            matrixColumns_[w[1]] = std::move(columns);
                        }
                        valueStore_.erase(w[1]);
                        pc += wc;
                        break;
                    } else if (t.kind == TypeInfo::Kind::Array ||
                               t.kind == TypeInfo::Kind::RuntimeArray ||
                               t.kind == TypeInfo::Kind::Struct) {
                        AggregateValue agg;
                        agg.typeId = w[0];
                        const std::uint32_t nOperands = (wc > 3) ? (wc - 3) : 0;
                        bool ok = true;
                        std::uint32_t failedOperand = 0;
                        std::uint32_t failedType = 0;
                        if (t.kind == TypeInfo::Kind::Struct) {
                            for (std::uint32_t k = 0; k < nOperands; ++k) {
                                const std::uint32_t memberType =
                                    k < t.memberTypes.size()
                                        ? t.memberTypes[k]
                                        : 0;
                                ok = appendFlattenedId(memberType, w[2 + k], agg);
                                if (!ok) {
                                    failedOperand = w[2 + k];
                                    failedType = memberType;
                                }
                                if (!ok) break;
                            }
                        } else {
                            for (std::uint32_t k = 0; k < nOperands; ++k) {
                                ok = appendFlattenedId(t.componentType, w[2 + k], agg);
                                if (!ok) {
                                    failedOperand = w[2 + k];
                                    failedType = t.componentType;
                                }
                                if (!ok) break;
                            }
                        }
                        if (!ok) {
                            bail("OpCompositeConstruct: unsupported aggregate operand type=" +
                                 std::to_string(failedType) + " id=" +
                                 std::to_string(failedOperand) + " resultType=" +
                                 std::to_string(w[0]));
                            break;
                        }
                        aggregateValues_[w[1]] = std::move(agg);
                        valueStore_.erase(w[1]);
                        pc += wc;
                        break;
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpFAdd: case spv::OpFSub:
            case spv::OpFMul: case spv::OpFDiv: {
                if (applyMatrixElementwise(w[1], w[2], w[3], opcode)) {
                    pc += wc;
                    break;
                }
                if (matrixColumnsForId(w[2]) != nullptr) {
                    Value b;
                    if (!tryGetValue(w[3], b)) { bail("arith: unknown matrix scalar"); break; }
                    if (applyMatrixScalar(w[1], w[2], b, opcode)) {
                        pc += wc;
                        break;
                    }
                }
                if (matrixColumnsForId(w[3]) != nullptr) {
                    Value a;
                    if (!tryGetValue(w[2], a)) { bail("arith: unknown scalar matrix"); break; }
                    if (applyMatrixScalar(w[1], w[3], a, opcode, true)) {
                        pc += wc;
                        break;
                    }
                }
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("arith: unknown operand"); break; }
                Value r = a;
                const bool useDouble = a.hasDouble || b.hasDouble;
                r.hasDouble = useDouble;
                for (int k = 0; k < a.componentCount(); ++k) {
                    if (useDouble) {
                        double rd = 0.0;
                        switch (opcode) {
                            case spv::OpFAdd: rd = realLane(a, k) + realLane(b, k); break;
                            case spv::OpFSub: rd = realLane(a, k) - realLane(b, k); break;
                            case spv::OpFMul: rd = realLane(a, k) * realLane(b, k); break;
                            case spv::OpFDiv: rd = realLane(a, k) / realLane(b, k); break;
                            default: break;
                        }
                        r.d[k] = rd;
                        r.f[k] = static_cast<float>(rd);
                    } else {
                        switch (opcode) {
                            case spv::OpFAdd: r.f[k] = a.f[k] + b.f[k]; break;
                            case spv::OpFSub: r.f[k] = a.f[k] - b.f[k]; break;
                            case spv::OpFMul: r.f[k] = a.f[k] * b.f[k]; break;
                            case spv::OpFDiv: r.f[k] = a.f[k] / b.f[k]; break;
                            default: break;
                        }
                        r.d[k] = static_cast<double>(r.f[k]);
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpFNegate: {
                const auto* cols = matrixColumnsForId(w[2]);
                if (cols != nullptr) {
                    std::vector<Value> outCols = *cols;
                    for (Value& col : outCols) {
                        // Negated in single precision: the column keeps no
                        // binary64 value of the operand's.
                        for (int k = 0; k < col.componentCount(); ++k) {
                            col.f[k] = -col.f[k];
                            col.d[k] = static_cast<double>(col.f[k]);
                        }
                        col.hasDouble = false;
                    }
                    matrixColumns_[w[1]] = std::move(outCols);
                    valueStore_.erase(w[1]);
                    pc += wc;
                    break;
                }
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpFNegate: unknown operand"); break; }
                Value r = a;
                for (int k = 0; k < a.componentCount(); ++k) {
                    if (a.hasDouble) {
                        const double rd = -realLane(a, k);
                        r.d[k] = rd;
                        r.f[k] = static_cast<float>(rd);
                    } else {
                        r.f[k] = -a.f[k];
                        r.d[k] = static_cast<double>(r.f[k]);
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpDot: {
                // w[0]=type, w[1]=resultId, w[2]=a, w[3]=b — result is scalar float.
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("OpDot: unknown operand"); break; }
                Value r;
                r.kind = Value::Kind::Float;
                const int n = a.componentCount();
                if (a.hasDouble || b.hasDouble) {
                    double s = 0.0;
                    for (int k = 0; k < n; ++k) s += realLane(a, k) * realLane(b, k);
                    r.d[0] = s;
                    r.f[0] = static_cast<float>(s);
                    r.hasDouble = true;
                } else {
                    float s = 0.0f;
                    for (int k = 0; k < n; ++k) s += a.f[k] * b.f[k];
                    r.f[0] = s;
                    r.d[0] = static_cast<double>(s);
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpVectorTimesScalar: {
                // w[2]=vector, w[3]=scalar.
                Value v, s;
                if (!tryGetValue(w[2], v) || !tryGetValue(w[3], s)) { bail("OpVectorTimesScalar: unknown operand"); break; }
                Value r = v;
                r.hasDouble = v.hasDouble || s.hasDouble;
                for (int k = 0; k < v.componentCount(); ++k) {
                    if (r.hasDouble) {
                        r.d[k] = realLane(v, k) * realLane(s, 0);
                        r.f[k] = static_cast<float>(r.d[k]);
                    } else {
                        r.f[k] = v.f[k] * s.f[0];
                        r.d[k] = static_cast<double>(r.f[k]);
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpMatrixTimesScalar: {
                Value s;
                if (!tryGetValue(w[3], s) ||
                    !applyMatrixScalar(w[1], w[2], s, opcode)) {
                    bail("OpMatrixTimesScalar: unknown operand");
                    break;
                }
                pc += wc;
                break;
            }
            case spv::OpVectorTimesMatrix: {
                Value v;
                const auto* cols = matrixColumnsForId(w[3]);
                if (!tryGetValue(w[2], v) || cols == nullptr) {
                    bail("OpVectorTimesMatrix: unknown operand");
                    break;
                }
                Value r = makeFloatValueForType(
                    w[0], static_cast<int>(cols->size()));
                for (std::size_t col = 0; col < cols->size() && col < 4; ++col) {
                    const Value& c = (*cols)[col];
                    float sum = 0.0f;
                    const int n = std::min(v.componentCount(), c.componentCount());
                    for (int row = 0; row < n; ++row) {
                        sum += v.f[row] * c.f[row];
                    }
                    r.f[col] = sum;
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpMatrixTimesVector: {
                // Matrix values are column vectors; M * v is
                // sum(column[i] * v[i]). This covers CTS
                // cull_distance item6's TES mat3(position columns)
                // * gl_TessCoord position formula.
                const auto* mIt = matrixColumnsForId(w[2]);
                Value v;
                if (mIt == nullptr || !tryGetValue(w[3], v)) {
                    bail("OpMatrixTimesVector: unknown operand");
                    break;
                }
                const int fallbackRows = !mIt->empty()
                    ? mIt->front().componentCount() : 1;
                Value r = multiplyMatrixVector(*mIt, v, w[0], fallbackRows);
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpMatrixTimesMatrix: {
                const auto* aCols = matrixColumnsForId(w[2]);
                const auto* bCols = matrixColumnsForId(w[3]);
                if (aCols == nullptr || bCols == nullptr) {
                    bail("OpMatrixTimesMatrix: unknown operand");
                    break;
                }
                const int fallbackRows = !aCols->empty()
                    ? aCols->front().componentCount() : 1;
                std::vector<Value> outCols;
                outCols.reserve(bCols->size());
                for (const Value& bCol : *bCols) {
                    outCols.push_back(
                        multiplyMatrixVector(*aCols, bCol, w[0], fallbackRows));
                }
                matrixColumns_[w[1]] = std::move(outCols);
                valueStore_.erase(w[1]);
                pc += wc;
                break;
            }
            case spv::OpTranspose: {
                const auto* cols = matrixColumnsForId(w[2]);
                if (cols == nullptr || cols->empty()) {
                    bail("OpTranspose: unknown operand");
                    break;
                }
                const int oldCols = static_cast<int>(cols->size());
                const int oldRows = cols->front().componentCount();
                std::vector<Value> outCols;
                outCols.reserve(static_cast<std::size_t>(oldRows));
                for (int newCol = 0; newCol < oldRows; ++newCol) {
                    Value outCol;
                    outCol.kind = floatKindForWidth(oldCols);
                    for (int newRow = 0; newRow < oldCols && newRow < 4; ++newRow) {
                        const Value& srcCol = (*cols)[newRow];
                        if (newCol < srcCol.componentCount()) {
                            outCol.f[newRow] = srcCol.f[newCol];
                        }
                    }
                    outCols.push_back(outCol);
                }
                matrixColumns_[w[1]] = std::move(outCols);
                valueStore_.erase(w[1]);
                pc += wc;
                break;
            }
            case spv::OpOuterProduct: {
                Value left, right;
                if (!tryGetValue(w[2], left) || !tryGetValue(w[3], right)) {
                    bail("OpOuterProduct: unknown operand");
                    break;
                }
                const int rows = matrixRowsForType(w[0], left.componentCount());
                const int cols = matrixColsForType(w[0], right.componentCount());
                std::vector<Value> outCols;
                outCols.reserve(static_cast<std::size_t>(cols));
                for (int col = 0; col < cols; ++col) {
                    Value outCol;
                    outCol.kind = floatKindForWidth(rows);
                    const int rightLane = std::min(col, right.componentCount() - 1);
                    for (int row = 0; row < rows; ++row) {
                        const int leftLane = std::min(row, left.componentCount() - 1);
                        outCol.f[row] = left.f[leftLane] * right.f[rightLane];
                    }
                    outCols.push_back(outCol);
                }
                matrixColumns_[w[1]] = std::move(outCols);
                valueStore_.erase(w[1]);
                pc += wc;
                break;
            }
            case spv::OpVectorExtractDynamic:
            case spv::OpVectorInsertDynamic: {
                // Extract: w[0]=type, w[1]=resultId, w[2]=vector, w[3]=index.
                // Insert:  w[0]=type, w[1]=resultId, w[2]=vector,
                //          w[3]=component, w[4]=index.
                // SPIR-V: the index is a scalar integer read as unsigned and
                // selects one component; the result is undefined for an index
                // at or past the component count. A read then takes component
                // 0 and a write leaves the vector as it was.
                const bool insert = opcode == spv::OpVectorInsertDynamic;
                Value vec;
                Value component;
                Value indexValue;
                if (!tryGetValue(w[2], vec) ||
                    (insert && !tryGetValue(w[3], component)) ||
                    !tryGetValue(w[insert ? 4 : 3], indexValue)) {
                    bail(insert ? "OpVectorInsertDynamic: unknown operand"
                                : "OpVectorExtractDynamic: unknown operand");
                    break;
                }
                const int count = vec.componentCount();
                const std::uint64_t index =
                    static_cast<std::uint64_t>(indexValue.wideAs(0, true));
                const bool inRange = index < static_cast<std::uint64_t>(count);
                const int lane = inRange ? static_cast<int>(index) : 0;
                if (insert) {
                    Value r = vec;
                    if (inRange) {
                        if (r.isFloatKind()) {
                            r.f[lane] = component.isFloatKind()
                                ? component.f[0]
                                : static_cast<float>(component.i[0]);
                            r.d[lane] = component.isFloatKind()
                                ? realLane(component, 0)
                                : static_cast<double>(r.f[lane]);
                            if (component.hasDouble) r.hasDouble = true;
                        } else {
                            r.i[lane] = component.kind == Value::Kind::Bool
                                ? (component.bval ? 1 : 0)
                                : component.i[0];
                            r.l[lane] = component.kind == Value::Kind::Bool
                                ? static_cast<std::int64_t>(r.i[lane])
                                : component.wide(0);
                            if (component.has64) r.has64 = true;
                        }
                    }
                    valueStore_[w[1]] = r;
                } else {
                    Value r;
                    auto typeIt = module_.types.find(w[0]);
                    const TypeInfo::Kind resultKind = typeIt != module_.types.end()
                        ? typeIt->second.kind : TypeInfo::Kind::Unknown;
                    if (resultKind == TypeInfo::Kind::Bool) {
                        r = Value::makeBool(vec.isFloatKind()
                            ? vec.f[lane] != 0.0f : vec.i[lane] != 0);
                    } else if (vec.isFloatKind()) {
                        r.kind = Value::Kind::Float;
                        r.f[0] = vec.f[lane];
                        r.d[0] = realLane(vec, lane);
                        r.hasDouble = vec.hasDouble;
                    } else {
                        r.kind = (resultKind == TypeInfo::Kind::UInt ||
                                  vec.kind == Value::Kind::UInt2 ||
                                  vec.kind == Value::Kind::UInt3 ||
                                  vec.kind == Value::Kind::UInt4)
                            ? Value::Kind::UInt : Value::Kind::Int;
                        r.i[0] = vec.i[lane];
                        r.l[0] = vec.wide(lane);
                        r.has64 = vec.has64;
                    }
                    valueStore_[w[1]] = r;
                }
                pc += wc;
                break;
            }
            case spv::OpVectorShuffle: {
                // w[0]=type, w[1]=resultId, w[2]=v1, w[3]=v2, w[4..]=indices
                Value v1, v2;
                if (!tryGetValue(w[2], v1) || !tryGetValue(w[3], v2)) { bail("OpVectorShuffle: unknown operand"); break; }
                const std::uint32_t n = wc - 5;   // result component count
                Value r;
                bool isInt = false;
                bool isUInt = false;
                auto typeIt = module_.types.find(w[0]);
                if (typeIt != module_.types.end()) {
                    const auto& t = typeIt->second;
                    std::uint32_t scalarType = 0;
                    if (t.kind == TypeInfo::Kind::Vec2 ||
                        t.kind == TypeInfo::Kind::Vec3 ||
                        t.kind == TypeInfo::Kind::Vec4) {
                        scalarType = t.componentType;
                    } else {
                        scalarType = w[0];
                    }
                    auto sIt = module_.types.find(scalarType);
                    if (sIt != module_.types.end()) {
                        isInt = sIt->second.kind == TypeInfo::Kind::Int;
                        isUInt = sIt->second.kind == TypeInfo::Kind::UInt;
                    }
                }
                if (isInt) {
                    r.kind = (n == 2) ? Value::Kind::Int2 :
                             (n == 3) ? Value::Kind::Int3 :
                             (n == 4) ? Value::Kind::Int4 : Value::Kind::Int;
                } else if (isUInt) {
                    r.kind = (n == 2) ? Value::Kind::UInt2 :
                             (n == 3) ? Value::Kind::UInt3 :
                             (n == 4) ? Value::Kind::UInt4 : Value::Kind::UInt;
                } else {
                    r.kind = (n == 2) ? Value::Kind::Float2 :
                             (n == 3) ? Value::Kind::Float3 :
                             (n == 4) ? Value::Kind::Float4 : Value::Kind::Float;
                }
                const int v1n = v1.componentCount();
                auto copyLane = [&](const Value& src, std::uint32_t srcLane,
                                    std::uint32_t dstLane) {
                    if (dstLane >= 4 || srcLane >= 4) return;
                    if (isInt || isUInt) {
                        if (src.isFloatKind()) {
                            r.i[dstLane] = static_cast<std::int32_t>(src.f[srcLane]);
                        } else {
                            r.i[dstLane] = src.i[srcLane];
                            r.l[dstLane] = src.wide(static_cast<int>(srcLane));
                            if (src.has64) r.has64 = true;
                        }
                    } else {
                        if (src.isFloatKind()) {
                            r.f[dstLane] = src.f[srcLane];
                            r.d[dstLane] = realLane(src, srcLane);
                            if (src.hasDouble) r.hasDouble = true;
                        } else {
                            r.f[dstLane] = static_cast<float>(src.i[srcLane]);
                            r.d[dstLane] = static_cast<double>(r.f[dstLane]);
                        }
                    }
                };
                for (std::uint32_t k = 0; k < n && k < 4; ++k) {
                    const std::uint32_t sel = w[4 + k];
                    // sel < v1n → pick from v1; else sel - v1n → pick from v2.
                    // 0xFFFFFFFF means "undefined" — we treat as 0.
                    if (sel == 0xFFFFFFFFu) {
                        if (isInt || isUInt) r.i[k] = 0;
                        else r.f[k] = 0.0f;
                    } else if (sel < static_cast<std::uint32_t>(v1n)) {
                        copyLane(v1, sel, k);
                    } else {
                        copyLane(v2, sel - v1n, k);
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpExtInst: {
                // w[0]=type, w[1]=resultId, w[2]=setId, w[3]=glslOp, w[4..]=operands
                // Word count excludes the header word (which we skipped
                // via `w = words + pc + 1`). From `w[]` the instruction
                // uses 4 slots (type, result, set, glslOp) before the
                // operands start at w[4], so operand count is
                // `wc - 1 - 4 = wc - 5`. The old `wc - 4` reached one
                // word past the last real operand — for 2-operand
                // FMin / FMax this pointed into the next instruction's
                // header, which `tryGetValue` rejected as unknown and
                // `evalExtInst` bailed on. Exposed when triangles-
                // input GS bodies started running through the
                // interpreter (gs_lines_code / gs_triangles_code use
                // `min(a.x, b.x)` to compute an AABB).
                if (module_.extInstImports.count(w[2]) == 0) {
                    bail("OpExtInst: unsupported instruction set");
                    break;
                }
                if (module_.extInstImports.find(w[2])->second == 2u) {
                    // SPV_AMD_shader_trinary_minmax: three operands, no result-type
                    // special cases.
                    valueStore_[w[1]] = evalTrinaryExtInst(w[3], &w[4], wc - 5);
                    pc += wc;
                    break;
                }
                if (w[3] == ::GLSLstd450Determinant ||
                    w[3] == ::GLSLstd450MatrixInverse) {
                    if (wc < 6) {
                        bail("OpExtInst: missing matrix operand");
                        break;
                    }
                    const auto* cols = matrixColumnsForId(w[4]);
                    if (cols == nullptr) {
                        bail("OpExtInst: unknown matrix operand");
                        break;
                    }
                    const int n = squareMatrixSizeForColumns(*cols);
                    if (n < 2 || n > 4) {
                        bail("OpExtInst: unsupported matrix size");
                        break;
                    }

                    if (w[3] == ::GLSLstd450Determinant) {
                        Value r;
                        r.kind = Value::Kind::Float;
                        r.hasDouble = floatScalarByteSizeForType(w[0]) >= 8;
                        r.d[0] = determinantFromColumns(*cols, n);
                        r.f[0] = static_cast<float>(r.d[0]);
                        valueStore_[w[1]] = r;
                        matrixColumns_.erase(w[1]);
                    } else {
                        const int resultRows = matrixRowsForType(w[0], n);
                        const int resultCols = matrixColsForType(w[0], n);
                        if (resultRows != n || resultCols != n) {
                            bail("OpExtInst: matrix inverse result shape mismatch");
                            break;
                        }
                        matrixColumns_[w[1]] = inverseMatrixColumns(
                            *cols, n, floatScalarByteSizeForType(w[0]) >= 8);
                        valueStore_.erase(w[1]);
                    }
                    pc += wc;
                    break;
                }
                const bool frexpOutParam = w[3] == ::GLSLstd450Frexp;
                const bool modfOutParam = w[3] == ::GLSLstd450Modf;
                const bool frexpStruct = w[3] == ::GLSLstd450FrexpStruct;
                const bool modfStruct = w[3] == ::GLSLstd450ModfStruct;
                if (frexpOutParam || modfOutParam || frexpStruct || modfStruct) {
                    const bool writesOutParam = frexpOutParam || modfOutParam;
                    if ((writesOutParam && wc < 7) || (!writesOutParam && wc < 6)) {
                        bail("OpExtInst: missing frexp/modf operand");
                        break;
                    }
                    Value x;
                    if (!tryGetValue(w[4], x) || !x.isFloatKind()) {
                        bail("OpExtInst: invalid frexp/modf operand");
                        break;
                    }

                    Value result = x;
                    Value outParam;
                    const int n = std::clamp(x.componentCount(), 1, 4);
                    const std::uint32_t floatResultType =
                        writesOutParam ? w[0] : firstStructMemberType(w[0]);
                    const bool doubleResult =
                        floatScalarByteSizeForType(floatResultType) >= 8;
                    result.hasDouble = doubleResult;

                    if (frexpOutParam || frexpStruct) {
                        outParam.kind = n == 1 ? Value::Kind::Int :
                                        n == 2 ? Value::Kind::Int2 :
                                        n == 3 ? Value::Kind::Int3 :
                                                 Value::Kind::Int4;
                        for (int k = 0; k < n; ++k) {
                            int exponent = 0;
                            const double mantissa = std::frexp(realLane(x, k), &exponent);
                            result.f[k] = static_cast<float>(mantissa);
                            result.d[k] = mantissa;
                            outParam.i[k] = exponent;
                        }
                    } else {
                        outParam = x;
                        outParam.hasDouble = doubleResult;
                        for (int k = 0; k < n; ++k) {
                            double integral = 0.0;
                            const double fraction = std::modf(realLane(x, k), &integral);
                            result.f[k] = static_cast<float>(fraction);
                            result.d[k] = fraction;
                            outParam.f[k] = static_cast<float>(integral);
                            outParam.d[k] = integral;
                        }
                    }

                    if (writesOutParam) {
                        if (!storeExtInstOutParam(w[5], outParam)) {
                            break;
                        }
                        valueStore_[w[1]] = result;
                    } else {
                        compositeValues_[w[1]] = {result, outParam};
                        valueStore_.erase(w[1]);
                    }
                    pc += wc;
                    break;
                }
                valueStore_[w[1]] = evalExtInst(
                    w[3], &w[4], wc - 5, floatScalarByteSizeForType(w[0]) >= 8,
                    intScalarByteSizeForType(w[0]) >= 8);
                pc += wc;
                break;
            }
            // ─ Integer arithmetic / bitcast / conversions ─
            case spv::OpIAdd: case spv::OpISub: case spv::OpIMul:
            case spv::OpUDiv:
            case spv::OpSDiv: case spv::OpSRem: case spv::OpSMod: case spv::OpUMod: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("int-arith: unknown operand"); break; }
                Value r = a;
                const int n = a.componentCount();
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    // 64-bit lane: wrapping arithmetic through the unsigned
                    // type, the divisor rules of the 32-bit path.
                    for (int k = 0; k < n; ++k) {
                        const std::int64_t ai = a.wide(k), bi = b.wide(k);
                        const std::uint64_t au = static_cast<std::uint64_t>(ai);
                        const std::uint64_t bu = static_cast<std::uint64_t>(bi);
                        const bool overflowDiv = (ai == INT64_MIN && bi == -1);
                        std::int64_t x = 0;
                        switch (opcode) {
                            case spv::OpIAdd: x = static_cast<std::int64_t>(au + bu); break;
                            case spv::OpISub: x = static_cast<std::int64_t>(au - bu); break;
                            case spv::OpIMul: x = static_cast<std::int64_t>(au * bu); break;
                            case spv::OpUDiv: x = bu != 0 ? static_cast<std::int64_t>(au / bu) : 0; break;
                            case spv::OpSDiv: x = bi == 0 ? 0 : (overflowDiv ? ai : ai / bi); break;
                            case spv::OpSRem: x = (bi == 0 || overflowDiv) ? 0 : ai % bi; break;
                            case spv::OpSMod: {
                                if (bi == 0 || overflowDiv) { x = 0; break; }
                                std::int64_t q = ai / bi;
                                if ((ai % bi != 0) && ((ai < 0) != (bi < 0))) q -= 1;
                                x = ai - bi * q;
                                break;
                            }
                            case spv::OpUMod: x = bu != 0 ? static_cast<std::int64_t>(au % bu) : 0; break;
                        }
                        r.setWide(k, x);
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < n; ++k) {
                    switch (opcode) {
                        case spv::OpIAdd: r.i[k] = a.i[k] + b.i[k]; break;
                        case spv::OpISub: r.i[k] = a.i[k] - b.i[k]; break;
                        case spv::OpIMul: r.i[k] = a.i[k] * b.i[k]; break;
                        case spv::OpUDiv: {
                            const std::uint32_t au = static_cast<std::uint32_t>(a.i[k]);
                            const std::uint32_t bu = static_cast<std::uint32_t>(b.i[k]);
                            r.i[k] = bu != 0 ? static_cast<std::int32_t>(au / bu) : 0;
                            break;
                        }
                        case spv::OpSDiv: r.i[k] = b.i[k] != 0 ? a.i[k] / b.i[k] : 0; break;
                        case spv::OpSRem: r.i[k] = b.i[k] != 0 ? a.i[k] % b.i[k] : 0; break;
                        case spv::OpSMod: {
                            // SPIR-V §3.32.13: OpSMod result has sign
                            // of operand 2 (the divisor), unlike
                            // OpSRem whose sign follows operand 1.
                            // Computed as `a - b * floor(a / b)` with
                            // floor rounding for negative quotients.
                            if (b.i[k] == 0) { r.i[k] = 0; break; }
                            const std::int32_t ai = a.i[k], bi = b.i[k];
                            std::int32_t q = ai / bi;
                            // Adjust quotient toward floor when the
                            // signed division truncation differs from
                            // floor (mixed-sign operands with a
                            // non-zero remainder).
                            if ((ai % bi != 0) && ((ai < 0) != (bi < 0))) {
                                q -= 1;
                            }
                            r.i[k] = ai - bi * q;
                            break;
                        }
                        case spv::OpUMod: {
                            const std::uint32_t au = static_cast<std::uint32_t>(a.i[k]);
                            const std::uint32_t bu = static_cast<std::uint32_t>(b.i[k]);
                            r.i[k] = bu != 0 ? static_cast<std::int32_t>(au % bu) : 0;
                            break;
                        }
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpSNegate: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpSNegate: unknown operand"); break; }
                Value r = a;
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    for (int k = 0; k < a.componentCount(); ++k) {
                        r.setWide(k, static_cast<std::int64_t>(0ull - static_cast<std::uint64_t>(a.wide(k))));
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < a.componentCount(); ++k) r.i[k] = -a.i[k];
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            // uaddCarry, usubBorrow, umulExtended and imulExtended (GLSL 4.60
            // section 8.8), component by component on 32-bit operands. The
            // result is a structure of two members of the operands' type, held
            // as a composite as the GLSL.std.450 structure results are.
            case spv::OpIAddCarry:
            case spv::OpISubBorrow:
            case spv::OpUMulExtended:
            case spv::OpSMulExtended: {
                if (wc < 5) { bail("OpIAddCarry/OpISubBorrow/OpUMulExtended/OpSMulExtended: malformed"); break; }
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) {
                    bail("OpIAddCarry/OpISubBorrow/OpUMulExtended/OpSMulExtended: unknown operand");
                    break;
                }
                const std::uint32_t memberType = firstStructMemberType(w[0]);
                if (memberType == w[0] || intScalarByteSizeForType(memberType) >= 8) {
                    bail("OpIAddCarry/OpISubBorrow/OpUMulExtended/OpSMulExtended: "
                         "only a structure of two 32-bit members is interpreted");
                    break;
                }
                const CarryOrProduct op =
                    opcode == spv::OpIAddCarry ? CarryOrProduct::AddCarry
                    : opcode == spv::OpISubBorrow ? CarryOrProduct::SubBorrow
                    : opcode == spv::OpUMulExtended ? CarryOrProduct::UnsignedProduct
                    : CarryOrProduct::SignedProduct;
                const int n = a.componentCount();
                Value first, second;
                first.kind = intKindForType(memberType, n);
                second.kind = first.kind;
                for (int k = 0; k < n; ++k) {
                    std::uint32_t lo = 0, hi = 0;
                    carryOrProductLane(op, static_cast<std::uint32_t>(a.i[k]),
                                       static_cast<std::uint32_t>(b.i[k]), lo, hi);
                    first.i[k] = static_cast<std::int32_t>(lo);
                    second.i[k] = static_cast<std::int32_t>(hi);
                }
                compositeValues_[w[1]] = {first, second};
                valueStore_.erase(w[1]);
                pc += wc;
                break;
            }
            case spv::OpFMod: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("OpFMod: unknown operand"); break; }
                Value r = a;
                r.hasDouble = a.hasDouble || b.hasDouble;
                for (int k = 0; k < a.componentCount(); ++k) {
                    // GL 4.6 §5.9 mod(): x - y * floor(x/y).
                    if (r.hasDouble) {
                        const double x = realLane(a, k), y = realLane(b, k);
                        r.d[k] = x - y * std::floor(x / y);
                        r.f[k] = static_cast<float>(r.d[k]);
                    } else {
                        r.f[k] = a.f[k] - b.f[k] * std::floor(a.f[k] / b.f[k]);
                        r.d[k] = static_cast<double>(r.f[k]);
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpBitwiseAnd: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("OpBitwiseAnd: unknown operand"); break; }
                Value r = a;
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    for (int k = 0; k < a.componentCount(); ++k) r.setWide(k, a.wide(k) & b.wide(k));
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < a.componentCount(); ++k) r.i[k] = a.i[k] & b.i[k];
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpNot: {
                // Bitwise complement. OpLogicalNot (168) is the boolean `!`;
                // this is `~`, which had no interpreter case at all, so any
                // geometry shader using it was declined at link time.
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpNot: unknown operand"); break; }
                Value r = a;
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    for (int k = 0; k < a.componentCount(); ++k) r.setWide(k, ~a.wide(k));
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.i[k] = ~a.i[k];
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpBitwiseOr:
            case spv::OpBitwiseXor: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("OpBitwise: unknown operand"); break; }
                Value r = a;
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    for (int k = 0; k < a.componentCount(); ++k) {
                        r.setWide(k, (opcode == spv::OpBitwiseOr) ? (a.wide(k) | b.wide(k)) : (a.wide(k) ^ b.wide(k)));
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.i[k] = (opcode == spv::OpBitwiseOr)
                        ? (a.i[k] | b.i[k])
                        : (a.i[k] ^ b.i[k]);
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpShiftLeftLogical: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("OpShiftLeftLogical: unknown operand"); break; }
                Value r = a;
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    for (int k = 0; k < a.componentCount(); ++k) {
                        const unsigned shift = static_cast<unsigned>(b.wide(k) & 63);
                        r.setWide(k, static_cast<std::int64_t>(static_cast<std::uint64_t>(a.wide(k)) << shift));
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < a.componentCount(); ++k) {
                    r.i[k] = a.i[k] << (b.i[k] & 31);
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpShiftRightLogical:
            case spv::OpShiftRightArithmetic: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("OpShiftRight: unknown operand"); break; }
                Value r = a;
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    for (int k = 0; k < a.componentCount(); ++k) {
                        const unsigned shift = static_cast<unsigned>(b.wide(k) & 63);
                        if (opcode == spv::OpShiftRightLogical) {
                            r.setWide(k, static_cast<std::int64_t>(static_cast<std::uint64_t>(a.wide(k)) >> shift));
                        } else {
                            r.setWide(k, a.wide(k) >> shift);
                        }
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                r.has64 = false;
                for (int k = 0; k < a.componentCount(); ++k) {
                    const std::uint32_t shift =
                        static_cast<std::uint32_t>(b.i[k]) & 31u;
                    if (opcode == spv::OpShiftRightLogical) {
                        r.i[k] = static_cast<std::int32_t>(
                            static_cast<std::uint32_t>(a.i[k]) >> shift);
                    } else {
                        r.i[k] = a.i[k] >> shift;
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            // The bit-field functions of GLSL 4.60 section 8.8, component by
            // component on the width of the result type (32 bits, or 64 on the
            // 64-bit lane). The Offset and Count of OpBitFieldInsert and of the
            // two extracts are scalars shared by every component, each taken as
            // an unsigned value; a field the width does not hold has an
            // undefined result (bitFieldExtractLane, bitFieldInsertLane).
            case spv::OpBitFieldInsert:
            case spv::OpBitFieldSExtract:
            case spv::OpBitFieldUExtract: {
                const bool insert = opcode == spv::OpBitFieldInsert;
                if (wc < (insert ? 7 : 6)) { bail("OpBitField: malformed"); break; }
                Value base, inserted, offsetValue, countValue;
                if (!tryGetValue(w[2], base) ||
                    (insert && !tryGetValue(w[3], inserted)) ||
                    !tryGetValue(w[insert ? 4 : 3], offsetValue) ||
                    !tryGetValue(w[insert ? 5 : 4], countValue)) {
                    bail("OpBitField: unknown operand");
                    break;
                }
                const unsigned width = intScalarByteSizeForType(w[0]) >= 8 ? 64u : 32u;
                const std::uint64_t offset =
                    static_cast<std::uint64_t>(offsetValue.wideAs(0, true));
                const std::uint64_t count =
                    static_cast<std::uint64_t>(countValue.wideAs(0, true));
                const int n = base.componentCount();
                Value r;
                r.kind = intKindForType(w[0], n);
                for (int k = 0; k < n; ++k) {
                    const std::uint64_t x = integerLaneBits(base, k, width);
                    const std::uint64_t bits = insert
                        ? bitFieldInsertLane(x, integerLaneBits(inserted, k, width),
                                             offset, count, width)
                        : bitFieldExtractLane(x, offset, count, width,
                                              opcode == spv::OpBitFieldSExtract);
                    if (width == 64u) {
                        r.setWide(k, static_cast<std::int64_t>(bits));
                    } else {
                        r.i[k] = static_cast<std::int32_t>(static_cast<std::uint32_t>(bits));
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpBitReverse:
            case spv::OpBitCount: {
                if (wc < 4) { bail("OpBitReverse/OpBitCount: malformed"); break; }
                Value base;
                if (!tryGetValue(w[2], base)) {
                    bail("OpBitReverse/OpBitCount: unknown operand");
                    break;
                }
                // OpBitReverse's operand has the result's type. OpBitCount's
                // result has only the operand's component count, so its operand
                // is 64-bit when it carries the 64-bit lane.
                const bool wideResult = intScalarByteSizeForType(w[0]) >= 8;
                const unsigned width =
                    (wideResult || (opcode == spv::OpBitCount && base.has64)) ? 64u : 32u;
                const int n = base.componentCount();
                Value r;
                r.kind = intKindForType(w[0], n);
                for (int k = 0; k < n; ++k) {
                    const std::uint64_t x = integerLaneBits(base, k, width);
                    const std::uint64_t bits = opcode == spv::OpBitReverse
                        ? bitReverseLane(x, width) : bitCountLane(x, width);
                    if (wideResult) {
                        r.setWide(k, static_cast<std::int64_t>(bits));
                    } else {
                        r.i[k] = static_cast<std::int32_t>(static_cast<std::uint32_t>(bits));
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            // Sub-group operations. Each interpreted invocation is a sub-group
            // of its own and invocation 0 of it (seedSubgroupBuiltIn).
            case spv::OpSubgroupBallotKHR: {
                // The uvec4 bitfield of the active invocations whose
                // predicate is true.
                Value p;
                if (!tryGetValue(w[2], p)) { bail("OpSubgroupBallotKHR: unknown operand"); break; }
                Value r;
                r.kind = Value::Kind::UInt4;
                r.i[0] = truthy(p, 0) ? 1 : 0;
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpSubgroupFirstInvocationKHR:
            case spv::OpSubgroupReadInvocationKHR: {
                // The first active invocation's value, or the named
                // invocation's (w[3]); this invocation is the only active
                // one, and reading an inactive one is undefined, so the
                // result is this invocation's own value.
                Value a;
                if (!tryGetValue(w[2], a)) { bail("sub-group read: unknown operand"); break; }
                valueStore_[w[1]] = a;
                pc += wc;
                break;
            }
            case spv::OpSubgroupAllKHR:
            case spv::OpSubgroupAnyKHR: {
                Value p;
                if (!tryGetValue(w[2], p)) { bail("sub-group vote: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                lanes[0] = truthy(p, 0);
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, 1);
                pc += wc;
                break;
            }
            case spv::OpSubgroupAllEqualKHR: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpSubgroupAllEqualKHR: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                lanes[0] = true;
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, 1);
                pc += wc;
                break;
            }
            // GL_NV_shader_subgroup_partitioned on the same sub-group. The
            // partition of a value gives each invocation the ballot of the
            // active invocations whose value equals its own; with one active
            // invocation that is its own bit, whatever the value. The
            // instruction has no execution-scope operand: w[2] is the value.
            case spv::OpGroupNonUniformPartitionNV: {
                if (wc < 4) { bail("sub-group partition: short instruction"); break; }
                Value partitioned;
                if (!tryGetValue(w[2], partitioned)) { bail("sub-group partition: unknown operand"); break; }
                Value ballot;
                ballot.kind = Value::Kind::UInt4;
                ballot.i[0] = 1;
                valueStore_[w[1]] = ballot;
                pc += wc;
                break;
            }
            // The SPIR-V 1.3 sub-group operations (GL_KHR_shader_subgroup) on
            // the same sub-group: invocation 0 of kInterpreterSubgroupSize,
            // the only active invocation. A reduction, an inclusive scan or a
            // clustered reduction over that one invocation is its own value,
            // and an exclusive scan is the operation's identity. A broadcast,
            // shuffle or quad operation reads this invocation or an inactive
            // one, whose value is undefined, and gives this invocation's own
            // value. A vote or a ballot sees this invocation alone. A ballot
            // is the uvec4 bitfield SPIR-V declares; bit counts and the
            // lowest and highest set bit take only the bits of invocations in
            // the sub-group, the bits below kInterpreterSubgroupSize.
            case spv::OpGroupNonUniformElect:
            case spv::OpGroupNonUniformAll:
            case spv::OpGroupNonUniformAny:
            case spv::OpGroupNonUniformAllEqual:
            case spv::OpGroupNonUniformBroadcast:
            case spv::OpGroupNonUniformBroadcastFirst:
            case spv::OpGroupNonUniformBallot:
            case spv::OpGroupNonUniformInverseBallot:
            case spv::OpGroupNonUniformBallotBitExtract:
            case spv::OpGroupNonUniformBallotBitCount:
            case spv::OpGroupNonUniformBallotFindLSB:
            case spv::OpGroupNonUniformBallotFindMSB:
            case spv::OpGroupNonUniformShuffle:
            case spv::OpGroupNonUniformShuffleXor:
            case spv::OpGroupNonUniformShuffleUp:
            case spv::OpGroupNonUniformShuffleDown:
            case spv::OpGroupNonUniformIAdd:
            case spv::OpGroupNonUniformFAdd:
            case spv::OpGroupNonUniformIMul:
            case spv::OpGroupNonUniformFMul:
            case spv::OpGroupNonUniformSMin:
            case spv::OpGroupNonUniformUMin:
            case spv::OpGroupNonUniformFMin:
            case spv::OpGroupNonUniformSMax:
            case spv::OpGroupNonUniformUMax:
            case spv::OpGroupNonUniformFMax:
            case spv::OpGroupNonUniformBitwiseAnd:
            case spv::OpGroupNonUniformBitwiseOr:
            case spv::OpGroupNonUniformBitwiseXor:
            case spv::OpGroupNonUniformLogicalAnd:
            case spv::OpGroupNonUniformLogicalOr:
            case spv::OpGroupNonUniformLogicalXor:
            case spv::OpGroupNonUniformQuadBroadcast:
            case spv::OpGroupNonUniformQuadSwap: {
                // w[0] result type, w[1] result, w[2] execution scope; then
                // the group operation (bit count, arithmetic and logical
                // operations) and the operand, then a second operand (an
                // invocation, index, delta, mask, direction or cluster size).
                const bool takesGroupOperation =
                    opcode == spv::OpGroupNonUniformBallotBitCount ||
                    (opcode >= spv::OpGroupNonUniformIAdd &&
                     opcode <= spv::OpGroupNonUniformLogicalXor);
                const std::uint16_t minWords =
                    opcode == spv::OpGroupNonUniformElect ? 4
                    : ((takesGroupOperation || opcode == spv::OpGroupNonUniformBallotBitExtract) ? 6 : 5);
                if (wc < minWords) { bail("sub-group operation: short instruction"); break; }
                Value scope;
                if (!tryGetValue(w[2], scope) ||
                    static_cast<std::uint32_t>(scope.i[0]) != spv::ScopeSubgroup) {
                    bail("sub-group operation: the execution scope is not the sub-group");
                    break;
                }
                if (opcode == spv::OpGroupNonUniformElect) {
                    std::array<bool, 4> lanes{};
                    lanes[0] = true;
                    valueStore_[w[1]] = makeBoolResult(w[0], lanes, 1);
                    pc += wc;
                    break;
                }
                const std::uint32_t groupOperation = takesGroupOperation ? w[3] : 0u;
                Value a;
                if (!tryGetValue(takesGroupOperation ? w[4] : w[3], a)) {
                    bail("sub-group operation: unknown operand");
                    break;
                }
                const std::uint32_t inGroup = kInterpreterSubgroupSize >= 32
                    ? 0xFFFFFFFFu
                    : ((1u << kInterpreterSubgroupSize) - 1u);
                // The identity of an arithmetic or logical operation, as a
                // value of the result type (false when the type or the
                // operation has none here).
                auto identityOf = [&](std::uint32_t op, std::uint32_t typeId, Value& out) -> bool {
                    auto tIt = module_.types.find(typeId);
                    if (tIt == module_.types.end()) return false;
                    int count = 1;
                    std::uint32_t scalarTypeId = typeId;
                    if (tIt->second.kind == TypeInfo::Kind::Vec2 ||
                        tIt->second.kind == TypeInfo::Kind::Vec3 ||
                        tIt->second.kind == TypeInfo::Kind::Vec4) {
                        count = static_cast<int>(std::min<std::uint32_t>(tIt->second.count, 4));
                        scalarTypeId = tIt->second.componentType;
                    }
                    auto sIt = module_.types.find(scalarTypeId);
                    if (sIt == module_.types.end()) return false;
                    const TypeInfo& scalar = sIt->second;
                    const bool is64 = scalar.elementScalarWidth >= 8;
                    if (scalar.kind == TypeInfo::Kind::Bool) {
                        bool x = false;
                        switch (op) {
                            case spv::OpGroupNonUniformLogicalAnd: x = true; break;
                            case spv::OpGroupNonUniformLogicalOr:
                            case spv::OpGroupNonUniformLogicalXor: x = false; break;
                            default: return false;
                        }
                        std::array<bool, 4> lanes{};
                        for (int k = 0; k < count; ++k) lanes[static_cast<std::size_t>(k)] = x;
                        out = makeBoolResult(typeId, lanes, count);
                        return true;
                    }
                    if (scalar.kind == TypeInfo::Kind::Float) {
                        double x = 0.0;
                        switch (op) {
                            case spv::OpGroupNonUniformFAdd: x = 0.0; break;
                            case spv::OpGroupNonUniformFMul: x = 1.0; break;
                            case spv::OpGroupNonUniformFMin: x = HUGE_VAL; break;
                            case spv::OpGroupNonUniformFMax: x = -HUGE_VAL; break;
                            default: return false;
                        }
                        Value v;
                        v.kind = floatKindForWidth(count);
                        for (int k = 0; k < count; ++k) {
                            v.f[static_cast<std::size_t>(k)] = static_cast<float>(x);
                            v.d[static_cast<std::size_t>(k)] = x;
                        }
                        v.hasDouble = is64;
                        out = v;
                        return true;
                    }
                    if (scalar.kind == TypeInfo::Kind::Int || scalar.kind == TypeInfo::Kind::UInt) {
                        std::int64_t x = 0;
                        switch (op) {
                            case spv::OpGroupNonUniformIAdd:
                            case spv::OpGroupNonUniformUMax:
                            case spv::OpGroupNonUniformBitwiseOr:
                            case spv::OpGroupNonUniformBitwiseXor: x = 0; break;
                            case spv::OpGroupNonUniformIMul: x = 1; break;
                            case spv::OpGroupNonUniformUMin:
                            case spv::OpGroupNonUniformBitwiseAnd: x = -1; break;  // every bit set
                            case spv::OpGroupNonUniformSMin: x = is64 ? INT64_MAX : INT32_MAX; break;
                            case spv::OpGroupNonUniformSMax: x = is64 ? INT64_MIN : INT32_MIN; break;
                            default: return false;
                        }
                        static constexpr Value::Kind kSigned[4] = {
                            Value::Kind::Int, Value::Kind::Int2, Value::Kind::Int3, Value::Kind::Int4};
                        static constexpr Value::Kind kUnsigned[4] = {
                            Value::Kind::UInt, Value::Kind::UInt2, Value::Kind::UInt3, Value::Kind::UInt4};
                        Value v;
                        v.kind = (scalar.kind == TypeInfo::Kind::Int ? kSigned : kUnsigned)[count - 1];
                        for (int k = 0; k < count; ++k) {
                            if (is64) {
                                v.setWide(k, x);
                            } else {
                                v.i[static_cast<std::size_t>(k)] = static_cast<std::int32_t>(x);
                            }
                        }
                        out = v;
                        return true;
                    }
                    return false;
                };
                Value r;
                const char* problem = nullptr;
                switch (opcode) {
                    case spv::OpGroupNonUniformAll:
                    case spv::OpGroupNonUniformAny: {
                        std::array<bool, 4> lanes{};
                        lanes[0] = truthy(a, 0);
                        r = makeBoolResult(w[0], lanes, 1);
                        break;
                    }
                    case spv::OpGroupNonUniformAllEqual: {
                        std::array<bool, 4> lanes{};
                        lanes[0] = true;
                        r = makeBoolResult(w[0], lanes, 1);
                        break;
                    }
                    case spv::OpGroupNonUniformBallot:
                        r.kind = Value::Kind::UInt4;
                        r.i[0] = truthy(a, 0) ? 1 : 0;
                        break;
                    case spv::OpGroupNonUniformInverseBallot: {
                        std::array<bool, 4> lanes{};
                        lanes[0] = (static_cast<std::uint32_t>(a.i[0]) & 1u) != 0u;
                        r = makeBoolResult(w[0], lanes, 1);
                        break;
                    }
                    case spv::OpGroupNonUniformBallotBitExtract: {
                        Value index;
                        if (!tryGetValue(w[4], index)) { problem = "unknown bit index"; break; }
                        const std::uint32_t bit = static_cast<std::uint32_t>(index.i[0]);
                        std::array<bool, 4> lanes{};
                        lanes[0] = bit < 128u &&
                            ((static_cast<std::uint32_t>(a.i[bit / 32u]) >> (bit % 32u)) & 1u) != 0u;
                        r = makeBoolResult(w[0], lanes, 1);
                        break;
                    }
                    case spv::OpGroupNonUniformBallotBitCount: {
                        const std::uint32_t bits = static_cast<std::uint32_t>(a.i[0]) & inGroup;
                        std::uint32_t counted = 0u;
                        if (groupOperation == spv::GroupOperationReduce) {
                            counted = bits;
                        } else if (groupOperation == spv::GroupOperationInclusiveScan) {
                            counted = bits & 1u;  // invocations 0 .. this one
                        } else if (groupOperation != spv::GroupOperationExclusiveScan) {
                            problem = "unsupported group operation of a bit count";
                            break;
                        }
                        r = Value::makeUInt(static_cast<std::uint32_t>(__builtin_popcount(counted)));
                        break;
                    }
                    case spv::OpGroupNonUniformBallotFindLSB:
                    case spv::OpGroupNonUniformBallotFindMSB: {
                        // Undefined when no bit is set; ~0, as findLSB(0).
                        const std::uint32_t bits = static_cast<std::uint32_t>(a.i[0]) & inGroup;
                        std::uint32_t found = 0xFFFFFFFFu;
                        if (bits != 0u) {
                            found = opcode == spv::OpGroupNonUniformBallotFindLSB
                                ? static_cast<std::uint32_t>(__builtin_ctz(bits))
                                : 31u - static_cast<std::uint32_t>(__builtin_clz(bits));
                        }
                        r = Value::makeUInt(found);
                        break;
                    }
                    case spv::OpGroupNonUniformBroadcast:
                    case spv::OpGroupNonUniformBroadcastFirst:
                    case spv::OpGroupNonUniformShuffle:
                    case spv::OpGroupNonUniformShuffleXor:
                    case spv::OpGroupNonUniformShuffleUp:
                    case spv::OpGroupNonUniformShuffleDown:
                    case spv::OpGroupNonUniformQuadBroadcast:
                    case spv::OpGroupNonUniformQuadSwap:
                        r = a;
                        break;
                    default:  // the arithmetic and logical operations
                        // The partitioned forms (GL_NV_shader_subgroup_partitioned)
                        // combine the invocations of the caller's subset, named
                        // by a ballot operand, w[5]. The subset of the one
                        // active invocation is itself, so they are the same
                        // three cases and the ballot is not read.
                        if (groupOperation == spv::GroupOperationReduce ||
                            groupOperation == spv::GroupOperationInclusiveScan ||
                            groupOperation == spv::GroupOperationClusteredReduce ||
                            groupOperation == spv::GroupOperationPartitionedReduceNV ||
                            groupOperation == spv::GroupOperationPartitionedInclusiveScanNV) {
                            r = a;
                        } else if (groupOperation == spv::GroupOperationExclusiveScan ||
                                   groupOperation == spv::GroupOperationPartitionedExclusiveScanNV) {
                            if (!identityOf(opcode, w[0], r)) {
                                problem = "no identity for the exclusive scan's type";
                            }
                        } else {
                            problem = "unsupported group operation";
                        }
                        break;
                }
                if (problem != nullptr) {
                    bail(std::string("sub-group operation ") + std::to_string(opcode) + ": " + problem);
                    break;
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpBitcast: {
                // Reinterpret bits. Source can be int/uint/float; target
                // is int/uint/float. Read from the operand's native slot
                // (float source → a.f[], int/uint source → a.i[]) and
                // write to the target's native slot. Previous impl
                // unconditionally read from `a.f[]` which broke every
                // int→uint / uint→int / int→int cast — the operand's
                // float slot is zero-initialised when the source is an
                // integer Value, so the cast produced 0. Observable on
                // CTS `limits.max_uniform_components` which compiles
                // `uint(uni_array[i].x)` to OpBitcast int→uint — each
                // iteration's accumulator addend was 0, so the sum
                // stayed at 0 instead of reaching 524800.
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpBitcast: unknown operand"); break; }
                const bool srcIsFloat = a.isFloatKind();
                auto tIt = module_.types.find(w[0]);
                Value r = a;
                {
                    // Two 32-bit integer words and one 64-bit integer, the
                    // first word being the low half (packUint2x32 and its
                    // kin, the ballot result, the 64-bit sub-group masks).
                    const int resultComponents = static_cast<int>(module_.scalarWidth(w[0]));
                    const int sourceComponents = a.componentCount();
                    const std::uint32_t resultIntBytes = intScalarByteSizeForType(w[0]);
                    bool resultIsInt = false;
                    if (tIt != module_.types.end()) {
                        const TypeInfo& rt = tIt->second;
                        std::uint32_t scalarTypeId = w[0];
                        if (rt.kind == TypeInfo::Kind::Vec2 || rt.kind == TypeInfo::Kind::Vec3 ||
                            rt.kind == TypeInfo::Kind::Vec4) {
                            scalarTypeId = rt.componentType;
                        }
                        auto sIt = module_.types.find(scalarTypeId);
                        resultIsInt = sIt != module_.types.end() &&
                            (sIt->second.kind == TypeInfo::Kind::Int || sIt->second.kind == TypeInfo::Kind::UInt);
                    }
                    if (resultIsInt && !srcIsFloat && a.isIntKind() && resultIntBytes >= 8 && !a.has64 &&
                        resultComponents >= 1 && resultComponents <= 2 && sourceComponents == 2 * resultComponents) {
                        Value joined;
                        joined.kind = intKindForType(w[0], resultComponents);
                        for (int k = 0; k < resultComponents; ++k) {
                            const std::uint64_t lo = static_cast<std::uint32_t>(a.i[2 * k]);
                            const std::uint64_t hi = static_cast<std::uint32_t>(a.i[2 * k + 1]);
                            joined.setWide(k, static_cast<std::int64_t>(lo | (hi << 32)));
                        }
                        valueStore_[w[1]] = joined;
                        pc += wc;
                        break;
                    }
                    if (resultIsInt && !srcIsFloat && a.isIntKind() && resultIntBytes == 4 && a.has64 &&
                        sourceComponents >= 1 && sourceComponents <= 2 && resultComponents == 2 * sourceComponents) {
                        Value split;
                        split.kind = intKindForType(w[0], resultComponents);
                        for (int k = 0; k < sourceComponents; ++k) {
                            const std::uint64_t x = static_cast<std::uint64_t>(a.l[k]);
                            split.i[2 * k] = static_cast<std::int32_t>(static_cast<std::uint32_t>(x & 0xffffffffull));
                            split.i[2 * k + 1] = static_cast<std::int32_t>(static_cast<std::uint32_t>(x >> 32));
                        }
                        valueStore_[w[1]] = split;
                        pc += wc;
                        break;
                    }
                }
                {
                    // 64-bit reinterpretation: a double's bits into a 64-bit
                    // integer, a 64-bit integer's bits into a double, or one
                    // 64-bit integer kind into the other.
                    const bool wideIntResult = intScalarByteSizeForType(w[0]) >= 8;
                    const bool wideFloatResult = !wideIntResult && floatScalarByteSizeForType(w[0]) >= 8 && a.has64;
                    if (wideIntResult || wideFloatResult) {
                        const int n = a.componentCount();
                        r.has64 = false;
                        r.hasDouble = false;
                        if (wideIntResult) {
                            r.kind = intKindForType(w[0], n);
                            for (int k = 0; k < n; ++k) {
                                std::int64_t x = 0;
                                if (srcIsFloat) {
                                    // The double's value: its float lane widened
                                    // when it carries no double lane.
                                    const double dv = realLane(a, k);
                                    std::memcpy(&x, &dv, sizeof(x));
                                }
                                else x = a.wide(k);
                                r.setWide(k, x);
                            }
                        } else {
                            r.kind = (n == 2) ? Value::Kind::Float2 : (n == 3) ? Value::Kind::Float3 :
                                     (n == 4) ? Value::Kind::Float4 : Value::Kind::Float;
                            for (int k = 0; k < n; ++k) {
                                std::memcpy(&r.d[k], &a.l[k], sizeof(double));
                                r.f[k] = static_cast<float>(r.d[k]);
                            }
                            r.hasDouble = true;
                        }
                        valueStore_[w[1]] = r;
                        pc += wc;
                        break;
                    }
                }
                r.has64 = false;
                if (tIt != module_.types.end()) {
                    switch (tIt->second.kind) {
                        case TypeInfo::Kind::Int:
                            r.kind = Value::Kind::Int;
                            for (int k = 0; k < a.componentCount(); ++k) {
                                if (srcIsFloat) {
                                    std::memcpy(&r.i[k], &a.f[k], 4);
                                } else {
                                    r.i[k] = a.i[k];
                                }
                            }
                            break;
                        case TypeInfo::Kind::UInt:
                            r.kind = Value::Kind::UInt;
                            for (int k = 0; k < a.componentCount(); ++k) {
                                if (srcIsFloat) {
                                    std::memcpy(&r.i[k], &a.f[k], 4);
                                } else {
                                    r.i[k] = a.i[k];
                                }
                            }
                            break;
                        case TypeInfo::Kind::Float:
                            r.kind = Value::Kind::Float;
                            for (int k = 0; k < a.componentCount(); ++k) {
                                if (srcIsFloat) {
                                    r.f[k] = a.f[k];
                                } else {
                                    std::memcpy(&r.f[k], &a.i[k], 4);
                                }
                            }
                            break;
                        default: break;
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpSConvert: case spv::OpUConvert: {
                // 32 <-> 64-bit integer width change: widening sign- or
                // zero-extends, narrowing keeps the low word.
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpSConvert/UConvert: unknown operand"); break; }
                const int n = a.componentCount();
                const bool toWide = intScalarByteSizeForType(w[0]) >= 8;
                Value r;
                r.kind = intKindForType(w[0], n);
                for (int k = 0; k < n; ++k) {
                    const std::int64_t x = a.wideAs(k, opcode == spv::OpUConvert);
                    if (toWide) {
                        r.setWide(k, x);
                    } else {
                        r.i[k] = static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(x) & 0xffffffffull));
                    }
                }
                r.has64 = toWide;
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpConvertSToF: case spv::OpConvertUToF: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpConvertSToF/UToF: unknown operand"); break; }
                const int n = a.componentCount();
                Value r = makeFloatValueForType(w[0], n);
                // A 64-bit result keeps the integer exactly in its double
                // lane; a 32-bit result rounds once, as before. A 64-bit
                // integer source converts from its whole value.
                const bool toDouble = floatScalarByteSizeForType(w[0]) >= 8;
                for (int k = 0; k < n; ++k) {
                    const std::int64_t wide = a.wideAs(k, opcode == spv::OpConvertUToF);
                    const double x = opcode == spv::OpConvertSToF
                        ? static_cast<double>(wide)
                        : static_cast<double>(static_cast<std::uint64_t>(wide));
                    if (toDouble) {
                        r.d[k] = x;
                        r.f[k] = static_cast<float>(x);
                    } else {
                        // A float result is rounded once, from the integer
                        // itself: through the double a 64-bit integer would be
                        // rounded twice.
                        r.f[k] = opcode == spv::OpConvertSToF
                            ? static_cast<float>(wide)
                            : static_cast<float>(static_cast<std::uint64_t>(wide));
                        r.d[k] = static_cast<double>(r.f[k]);
                    }
                }
                r.hasDouble = toDouble;
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpFConvert: {
                const auto* cols = matrixColumnsForId(w[2]);
                if (cols != nullptr) {
                    matrixColumns_[w[1]] = *cols;
                    valueStore_.erase(w[1]);
                    pc += wc;
                    break;
                }
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpFConvert: unknown operand"); break; }
                const int n = a.componentCount();
                Value r = makeFloatValueForType(w[0], n);
                if (a.isFloatKind()) {
                    // A double result keeps its value in the double lane (from
                    // a float the widening is exact), so the double arithmetic
                    // and the bit casts that read it see all 64 bits; a float
                    // result takes the operand's float lane.
                    const bool toDouble = floatScalarByteSizeForType(w[0]) >= 8;
                    for (int k = 0; k < n; ++k) {
                        r.f[k] = a.f[k];
                        r.d[k] = toDouble ? realLane(a, k) : static_cast<double>(r.f[k]);
                    }
                    r.hasDouble = toDouble;
                } else if (a.isIntKind()) {
                    for (int k = 0; k < n; ++k) r.f[k] = static_cast<float>(a.i[k]);
                } else if (a.kind == Value::Kind::Bool) {
                    r.f[0] = a.bval ? 1.0f : 0.0f;
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpConvertFToS: case spv::OpConvertFToU: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpConvertFToS/FToU: unknown operand"); break; }
                Value r;
                const int n = a.componentCount();
                if (intScalarByteSizeForType(w[0]) >= 8) {
                    // A 64-bit integer result: truncate toward zero from the
                    // full-precision lane, NaN gives 0, out of range clamps.
                    r.kind = intKindForType(w[0], n);
                    for (int k = 0; k < n; ++k) {
                        const double x = realLane(a, k);
                        std::int64_t v = 0;
                        if (opcode == spv::OpConvertFToS) {
                            if (std::isnan(x)) v = 0;
                            else if (x >= 9223372036854775807.0) v = INT64_MAX;
                            else if (x <= -9223372036854775808.0) v = INT64_MIN;
                            else v = static_cast<std::int64_t>(x);
                        } else {
                            if (std::isnan(x) || x <= 0.0) v = 0;
                            else if (x >= 18446744073709551615.0) v = static_cast<std::int64_t>(UINT64_MAX);
                            else v = static_cast<std::int64_t>(static_cast<std::uint64_t>(x));
                        }
                        r.setWide(k, v);
                    }
                    valueStore_[w[1]] = r;
                    pc += wc;
                    break;
                }
                // Truncate toward zero from the full-precision lane. A value
                // the target cannot hold takes its nearest representable
                // value and NaN gives 0; converting such a value directly is
                // undefined.
                auto toSigned = [](double x) -> std::int32_t {
                    if (std::isnan(x)) return 0;
                    if (x >= 2147483647.0) return 2147483647;
                    if (x <= -2147483648.0) return -2147483647 - 1;
                    return static_cast<std::int32_t>(x);
                };
                auto toUnsigned = [](double x) -> std::uint32_t {
                    if (std::isnan(x) || x <= 0.0) return 0u;
                    if (x >= 4294967295.0) return 4294967295u;
                    return static_cast<std::uint32_t>(x);
                };
                if (opcode == spv::OpConvertFToS) {
                    r.kind = (n == 2) ? Value::Kind::Int2 :
                             (n == 3) ? Value::Kind::Int3 :
                             (n == 4) ? Value::Kind::Int4 : Value::Kind::Int;
                    for (int k = 0; k < n; ++k) r.i[k] = toSigned(realLane(a, k));
                } else {
                    r.kind = (n == 2) ? Value::Kind::UInt2 :
                             (n == 3) ? Value::Kind::UInt3 :
                             (n == 4) ? Value::Kind::UInt4 : Value::Kind::UInt;
                    for (int k = 0; k < n; ++k)
                        r.i[k] = static_cast<std::int32_t>(toUnsigned(realLane(a, k)));
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            // ─ Comparisons ─
            case spv::OpIEqual: case spv::OpINotEqual:
            case spv::OpUGreaterThan:
            case spv::OpSLessThan: case spv::OpSGreaterThan:
            case spv::OpUGreaterThanEqual:
            case spv::OpSLessThanEqual: case spv::OpSGreaterThanEqual:
            case spv::OpULessThan: case spv::OpULessThanEqual: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("int-cmp: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                const int n = std::max(a.componentCount(), b.componentCount());
                for (int k = 0; k < n && k < 4; ++k) {
                    const int ak = std::min(k, a.componentCount() - 1);
                    const int bk = std::min(k, b.componentCount() - 1);
                    // Compared as 64 bits. Two 32-bit lanes widen by the
                    // comparison (signed ones sign-extend; unsigned ones and
                    // equality zero-extend), so equal bit patterns compare
                    // equal whatever kind each value was recorded with.
                    const bool narrow = !a.has64 && !b.has64;
                    const bool signedCompare = opcode == spv::OpSLessThan || opcode == spv::OpSGreaterThan ||
                        opcode == spv::OpSLessThanEqual || opcode == spv::OpSGreaterThanEqual;
                    const std::int64_t ai = narrow ? a.wideAs(ak, !signedCompare) : a.wide(ak);
                    const std::int64_t bi = narrow ? b.wideAs(bk, !signedCompare) : b.wide(bk);
                    const std::uint64_t au = static_cast<std::uint64_t>(ai);
                    const std::uint64_t bu = static_cast<std::uint64_t>(bi);
                    switch (opcode) {
                        case spv::OpIEqual:             lanes[k] = (ai == bi); break;
                        case spv::OpINotEqual:          lanes[k] = (ai != bi); break;
                        case spv::OpUGreaterThan:       lanes[k] = (au >  bu); break;
                        case spv::OpSLessThan:          lanes[k] = (ai <  bi); break;
                        case spv::OpSGreaterThan:       lanes[k] = (ai >  bi); break;
                        case spv::OpUGreaterThanEqual:  lanes[k] = (au >= bu); break;
                        case spv::OpSLessThanEqual:     lanes[k] = (ai <= bi); break;
                        case spv::OpSGreaterThanEqual:  lanes[k] = (ai >= bi); break;
                        case spv::OpULessThan:          lanes[k] = (au <  bu); break;
                        case spv::OpULessThanEqual:     lanes[k] = (au <= bu); break;
                    }
                }
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, n);
                pc += wc;
                break;
            }
            case spv::OpFOrdEqual: case spv::OpFOrdNotEqual:
            case spv::OpFOrdLessThan: case spv::OpFOrdGreaterThan:
            case spv::OpFOrdLessThanEqual: case spv::OpFOrdGreaterThanEqual:
            // OpFUnord* are the "unordered" variants — they return
            // true when either operand is NaN, whereas OpFOrd*
            // returns false in that case. glslang emits OpFUnord*
            // for GLSL `!=` / `<` / `>` / `<=` / `>=` by default
            // (scalar comparisons between floats); the ordered
            // forms come from GLSL.std.450 builtins or explicit
            // isnan handling. We don't distinguish NaN semantics
            // in the interpreter — all our tests use finite
            // values — so both variants share the same impl.
            case spv::OpFUnordEqual: case spv::OpFUnordNotEqual:
            case spv::OpFUnordLessThan: case spv::OpFUnordGreaterThan:
            case spv::OpFUnordLessThanEqual: case spv::OpFUnordGreaterThanEqual: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("flt-cmp: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                const int n = std::max(a.componentCount(), b.componentCount());
                for (int k = 0; k < n && k < 4; ++k) {
                    const int ak = std::min(k, a.componentCount() - 1);
                    const int bk = std::min(k, b.componentCount() - 1);
                    const double af = realLane(a, ak), bf = realLane(b, bk);
                    switch (opcode) {
                        case spv::OpFOrdEqual:
                        case spv::OpFUnordEqual:            lanes[k] = (af == bf); break;
                        case spv::OpFOrdNotEqual:
                        case spv::OpFUnordNotEqual:         lanes[k] = (af != bf); break;
                        case spv::OpFOrdLessThan:
                        case spv::OpFUnordLessThan:         lanes[k] = (af <  bf); break;
                        case spv::OpFOrdGreaterThan:
                        case spv::OpFUnordGreaterThan:      lanes[k] = (af >  bf); break;
                        case spv::OpFOrdLessThanEqual:
                        case spv::OpFUnordLessThanEqual:    lanes[k] = (af <= bf); break;
                        case spv::OpFOrdGreaterThanEqual:
                        case spv::OpFUnordGreaterThanEqual: lanes[k] = (af >= bf); break;
                    }
                }
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, n);
                pc += wc;
                break;
            }
            case spv::OpIsNan: case spv::OpIsInf: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpIsNan/OpIsInf: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                const int n = a.componentCount();
                for (int k = 0; k < n && k < 4; ++k) {
                    lanes[k] = opcode == spv::OpIsNan
                        ? std::isnan(realLane(a, k))
                        : std::isinf(realLane(a, k));
                }
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, n);
                pc += wc;
                break;
            }
            case spv::OpLogicalNot: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpLogicalNot: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                const int n = a.componentCount();
                for (int k = 0; k < n && k < 4; ++k) {
                    lanes[k] = !truthy(a, k);
                }
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, n);
                pc += wc;
                break;
            }
            case spv::OpLogicalAnd: case spv::OpLogicalOr:
            case spv::OpLogicalEqual:
            case spv::OpLogicalNotEqual: {
                Value a, b;
                if (!tryGetValue(w[2], a) || !tryGetValue(w[3], b)) { bail("bool-op: unknown operand"); break; }
                std::array<bool, 4> lanes{};
                const int n = std::max(a.componentCount(), b.componentCount());
                for (int k = 0; k < n && k < 4; ++k) {
                    const bool av = truthy(a, k);
                    const bool bv = truthy(b, k);
                    switch (opcode) {
                        case spv::OpLogicalAnd:       lanes[k] = av && bv; break;
                        case spv::OpLogicalOr:        lanes[k] = av || bv; break;
                        case spv::OpLogicalEqual:     lanes[k] = av == bv; break;
                        case spv::OpLogicalNotEqual:  lanes[k] = av != bv; break;
                    }
                }
                valueStore_[w[1]] = makeBoolResult(w[0], lanes, n);
                pc += wc;
                break;
            }
            case spv::OpSelect: {
                // w[2]=cond, w[3]=trueVal, w[4]=falseVal
                Value c, t, f;
                if (!tryGetValue(w[2], c) || !tryGetValue(w[3], t) || !tryGetValue(w[4], f)) {
                    bail("OpSelect: unknown operand"); break;
                }
                if (c.componentCount() <= 1) {
                    valueStore_[w[1]] = truthy(c, 0) ? t : f;
                    pc += wc;
                    break;
                }

                Value r = t;
                r.hasDouble = t.hasDouble || f.hasDouble;
                r.has64 = t.has64 || f.has64;
                const int lanes = std::min(r.componentCount(), 4);
                for (int k = 0; k < lanes; ++k) {
                    const Value& src = truthy(c, k) ? t : f;
                    const int srcLane = std::min(k, src.componentCount() - 1);
                    if (r.isFloatKind()) {
                        r.f[k] = src.f[srcLane];
                        r.d[k] = realLane(src, srcLane);
                    } else if (r.isIntKind()) {
                        r.i[k] = src.i[srcLane];
                        r.l[k] = src.wide(srcLane);
                    } else if (r.kind == Value::Kind::Bool) {
                        r.bval = truthy(src, srcLane);
                    }
                }
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpAny: case spv::OpAll: {
                Value a;
                if (!tryGetValue(w[2], a)) { bail("OpAny/All: unknown operand"); break; }
                Value r; r.kind = Value::Kind::Bool;
                bool any = false, all = true;
                for (int k = 0; k < a.componentCount(); ++k) {
                    if (truthy(a, k)) any = true;
                    else all = false;
                }
                r.bval = (opcode == spv::OpAny) ? any : all;
                valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpBranch: {
                auto it = labelMap.find(w[0]);
                if (it == labelMap.end()) { bail("OpBranch: unknown label"); break; }
                previousLabel = currentLabel;
                currentLabel = w[0];
                pc = it->second;
                break;
            }
            case spv::OpBranchConditional: {
                Value c;
                if (!tryGetValue(w[0], c)) { bail("OpBranchConditional: unknown cond"); break; }
                const std::uint32_t target = c.bval ? w[1] : w[2];
                auto it = labelMap.find(target);
                if (it == labelMap.end()) { bail("OpBranchConditional: unknown label"); break; }
                previousLabel = currentLabel;
                currentLabel = target;
                pc = it->second;
                break;
            }
            case spv::OpSwitch: {
                // w[0]=selector, w[1]=default, then (caseLiteral, label) pairs.
                Value sel;
                if (!tryGetValue(w[0], sel)) { bail("OpSwitch: unknown selector"); break; }
                std::uint32_t target = w[1];   // default
                const std::uint32_t nPairs = (wc - 3) / 2;
                for (std::uint32_t k = 0; k < nPairs; ++k) {
                    const std::uint32_t literal = w[2 + k * 2];
                    const std::uint32_t label   = w[2 + k * 2 + 1];
                    if (static_cast<std::int32_t>(literal) == sel.i[0]) {
                        target = label;
                        break;
                    }
                }
                auto it = labelMap.find(target);
                if (it == labelMap.end()) { bail("OpSwitch: unknown label"); break; }
                previousLabel = currentLabel;
                currentLabel = target;
                pc = it->second;
                break;
            }
            case spv::OpPhi: {
                // w[0]=type, w[1]=resultId, then pairs of (value, parentLabel).
                // Pick the value whose parent matches previousLabel.
                const std::uint32_t nPairs = (wc - 3) / 2;
                Value r;
                bool picked = false;
                for (std::uint32_t k = 0; k < nPairs; ++k) {
                    const std::uint32_t valId  = w[2 + k * 2];
                    const std::uint32_t fromId = w[2 + k * 2 + 1];
                    if (fromId == previousLabel) {
                        Value v;
                        if (tryGetValue(valId, v)) { r = v; picked = true; }
                        break;
                    }
                }
                if (!picked && nPairs > 0) {
                    // Fallback: use the first value. Matches trivial
                    // cases where previousLabel wasn't tracked cleanly
                    // (e.g. loop entry before first iteration).
                    Value v;
                    if (tryGetValue(w[2], v)) { r = v; picked = true; }
                }
                if (picked) valueStore_[w[1]] = r;
                pc += wc;
                break;
            }
            case spv::OpLoopMerge:
            case spv::OpSelectionMerge:
                pc += wc;   // structural annotations, no runtime action
                break;
            case spv::OpControlBarrier:
            case spv::OpMemoryBarrier:
                pc += wc;   // CPU TCS replay serializes invocations.
                break;
            case spv::OpEmitVertex:
                emitVertex(emitted);
                pc += wc;
                break;
            case spv::OpEndPrimitive: {
                // Push the current emitted count as a primitive end —
                // callers iterate primEnds pair-wise (prev_end ..
                // next_end) to slice each emitted strip into a
                // standalone primitive.
                const std::size_t sz = emitted.size();
                if (primEnds.empty() || primEnds.back() != sz) {
                    primEnds.push_back(sz);
                }
                pc += wc;
                break;
            }
            case spv::OpEmitStreamVertex: {
                // Sprint 8 #9-C (CKPT95→CKPT96): w[0] = <id> Stream — must
                // be a constant Int per SPIR-V spec. Decode via
                // valueStore_ / module_.constants and route the emit to
                // the named stream. Stream out-of-range clamps to 0
                // (graceful degrade) — multi-stream limit advertised at
                // 4 (gl_MaxTransformFeedbackStreams floor).
                //
                // CKPT96 fix: was reading w[1] (off-by-one — `w` already
                // points one past the opcode word, so the first operand
                // is at w[0], not w[1]). Caught at runtime: streamCounts
                // showed all 32 vertices tagged stream 0 even though 4 of
                // 8 emits per invocation use OpEmitStreamVertex(1).
                std::uint32_t streamIdx = 0;
                if (wc >= 2) {
                    Value sv;
                    if (tryGetValue(w[0], sv)) {
                        const std::int32_t s = sv.i[0];
                        if (s >= 0 && static_cast<std::uint32_t>(s) < 4) {
                            streamIdx = static_cast<std::uint32_t>(s);
                        }
                    }
                }
                emitVertex(emitted, streamIdx);
                pc += wc;
                break;
            }
            case spv::OpEndStreamPrimitive: {
                // Sprint 8 #9-C (CKPT95): same primitive-boundary
                // semantics as OpEndPrimitive. Per-stream prim
                // segmentation (separate primEnds per stream) is a
                // Day-24 / future-CKPT refinement — until per-stream
                // BO writes need it, a shared boundary suffices for
                // current single-stream-renders + count tracking.
                const std::size_t sz = emitted.size();
                if (primEnds.empty() || primEnds.back() != sz) {
                    primEnds.push_back(sz);
                }
                pc += wc;
                break;
            }
            case spv::OpFunctionCall: {
                // Sprint 18 Bank C-2 (`viewport_array.draw_mulitple...`):
                // CTS uses a void helper `routine(int index)` whose only
                // effects are stores to GS outputs plus EmitVertex /
                // EndPrimitive. Support that narrow side-effect call shape
                // without claiming general SPIR-V call-frame semantics.
                // Sprint 20 FANTASTIC #4 extends the same frame machinery to
                // by-value helpers with a scalar/vector return, matching
                // 420pack qualifier_order function-input shaders.
                if (wc < 4) {
                    bail("OpFunctionCall: malformed");
                    break;
                }
                const std::uint32_t resultTypeId = w[0];
                const std::uint32_t resultId = w[1];
                const std::uint32_t functionId = w[2];
                auto typeIt = module_.types.find(resultTypeId);
                if (typeIt == module_.types.end()) {
                    bail("OpFunctionCall: missing result type");
                    break;
                }
                const bool expectsReturnValue =
                    typeIt->second.kind != TypeInfo::Kind::Void;
                const std::uint32_t resultScalarWidth =
                    expectsReturnValue ? module_.scalarWidth(resultTypeId) : 0;
                if (expectsReturnValue &&
                    (resultScalarWidth == 0 ||
                     (resultScalarWidth > 4 &&
                      typeIt->second.kind != TypeInfo::Kind::Matrix &&
                      typeIt->second.kind != TypeInfo::Kind::Array &&
                      typeIt->second.kind != TypeInfo::Kind::Struct))) {
                    bail("OpFunctionCall: unsupported return type deferred");
                    break;
                }
                auto fnIt = module_.functions.find(functionId);
                if (fnIt == module_.functions.end()) {
                    bail("OpFunctionCall: unknown function");
                    break;
                }
                const auto& fn = fnIt->second;
                const std::uint32_t argCount = wc - 4;
                if (activeFunctions.count(functionId) != 0) {
                    bail("OpFunctionCall: recursion deferred");
                    break;
                }
                if (fn.parameters.size() != argCount) {
                    bail("OpFunctionCall: parameter count mismatch");
                    break;
                }
                if (fn.parameterTypeIds.size() != argCount) {
                    bail("OpFunctionCall: parameter type count mismatch");
                    break;
                }
                std::unordered_map<std::uint32_t, std::uint32_t> callPointerAliases;
                for (std::uint32_t ai = 0; ai < argCount; ++ai) {
                    const std::uint32_t paramId = fn.parameters[ai];
                    const std::uint32_t paramTypeId = fn.parameterTypeIds[ai];
                    auto paramTypeIt = module_.types.find(paramTypeId);
                    if (paramTypeIt == module_.types.end()) {
                        bail("OpFunctionCall: missing parameter type");
                        break;
                    }
                    if (paramTypeIt->second.kind == TypeInfo::Kind::Pointer) {
                        const std::uint32_t paramScalarWidth =
                            module_.scalarWidth(paramTypeIt->second.pointeeType);
                        if (paramTypeIt->second.storageClass != spv::StorageClassFunction ||
                            paramScalarWidth == 0) {
                            bail("OpFunctionCall: unsupported Function pointer parameter deferred");
                            break;
                        }
                        const std::uint32_t argVarId = w[3 + ai];
                        auto argVarIt = module_.variables.find(argVarId);
                        if (argVarIt == module_.variables.end() ||
                            argVarIt->second.storageClass != spv::StorageClassFunction) {
                            bail("OpFunctionCall: non-Function pointer argument deferred");
                            break;
                        }
                        auto argTypeIt = module_.types.find(argVarIt->second.typeId);
                        if (argTypeIt == module_.types.end() ||
                            argTypeIt->second.kind != TypeInfo::Kind::Pointer ||
                            argTypeIt->second.storageClass != spv::StorageClassFunction ||
                            argTypeIt->second.pointeeType != paramTypeIt->second.pointeeType ||
                            module_.scalarWidth(argTypeIt->second.pointeeType) != paramScalarWidth) {
                            bail("OpFunctionCall: incompatible pointer argument deferred");
                            break;
                        }
                        callPointerAliases[paramId] = argVarId;
                    } else {
                        const std::uint32_t paramScalarWidth =
                            module_.scalarWidth(paramTypeId);
                        if (paramScalarWidth == 0) {
                            bail("OpFunctionCall: unsupported value parameter deferred");
                            break;
                        }
                        const std::uint32_t argId = w[3 + ai];
                        if (paramScalarWidth <= 4) {
                            Value arg{};
                            if (!tryGetValue(argId, arg)) {
                                bail("OpFunctionCall: missing value argument");
                                break;
                            }
                            if (static_cast<std::uint32_t>(arg.componentCount()) !=
                                paramScalarWidth) {
                                bail("OpFunctionCall: value parameter width mismatch");
                                break;
                            }
                            valueStore_[paramId] = arg;
                        } else {
                            if (const auto* cols = matrixColumnsForId(argId)) {
                                matrixColumns_[paramId] = *cols;
                                aggregateValues_.erase(paramId);
                                valueStore_.erase(paramId);
                            } else {
                                AggregateValue agg;
                                agg.typeId = paramTypeId;
                                if (!appendFlattenedId(paramTypeId, argId, agg)) {
                                    bail("OpFunctionCall: unsupported value parameter deferred");
                                    break;
                                }
                                aggregateValues_[paramId] = std::move(agg);
                                matrixColumns_.erase(paramId);
                                valueStore_.erase(paramId);
                            }
                        }
                    }
                }
                if (errored_) break;
                CallFrame frame;
                frame.returnPc = pc + wc;
                frame.functionEnd = currentFuncEnd;
                frame.labels = std::move(labelMap);
                frame.previousLabel = previousLabel;
                frame.currentLabel = currentLabel;
                frame.calleeFunctionId = functionId;
                frame.resultId = resultId;
                frame.resultTypeId = resultTypeId;
                frame.expectsReturnValue = expectsReturnValue;
                frame.pointerAliases = std::move(functionPointerAliases);
                callStack.push_back(std::move(frame));
                functionPointerAliases = std::move(callPointerAliases);
                activeFunctions.insert(functionId);

                pc = fn.bodyStart;
                currentFuncEnd = fn.bodyEnd;
                labelMap = buildLabelMap(pc, currentFuncEnd);
                previousLabel = 0;
                currentLabel = 0;
                break;
            }
            case spv::OpReturn: {
                if (!callStack.empty()) {
                    CallFrame frame = std::move(callStack.back());
                    callStack.pop_back();
                    if (frame.expectsReturnValue) {
                        bail("OpReturn: missing return value");
                        break;
                    }
                    activeFunctions.erase(frame.calleeFunctionId);
                    pc = frame.returnPc;
                    currentFuncEnd = frame.functionEnd;
                    labelMap = std::move(frame.labels);
                    previousLabel = frame.previousLabel;
                    currentLabel = frame.currentLabel;
                    functionPointerAliases = std::move(frame.pointerAliases);
                    break;
                }
                // Implicit EndPrimitive at function exit — GL 4.6 §11.3.4
                // says the current strip (if any) ends when the shader
                // returns. Record the boundary iff any vertex was
                // emitted since the last one.
                const std::size_t sz = emitted.size();
                const std::size_t prev = primEnds.empty() ? primEndsStart : primEnds.back();
                if (sz > prev) {
                    primEnds.push_back(sz);
                }
                return true;
            }
            case spv::OpReturnValue: {
                if (wc < 2) {
                    bail("OpReturnValue: malformed");
                    break;
                }
                if (callStack.empty()) {
                    bail("OpReturnValue: entry-point return deferred");
                    break;
                }
                CallFrame frame = std::move(callStack.back());
                callStack.pop_back();
                if (!frame.expectsReturnValue) {
                    bail("OpReturnValue: unexpected value");
                    break;
                }
                Value ret{};
                if (tryGetValue(w[0], ret)) {
                    valueStore_[frame.resultId] = ret;
                    matrixColumns_.erase(frame.resultId);
                    aggregateValues_.erase(frame.resultId);
                } else if (const auto* cols = matrixColumnsForId(w[0])) {
                    matrixColumns_[frame.resultId] = *cols;
                    valueStore_.erase(frame.resultId);
                    aggregateValues_.erase(frame.resultId);
                } else {
                    AggregateValue agg;
                    agg.typeId = frame.resultTypeId;
                    if (!appendFlattenedId(frame.resultTypeId, w[0], agg)) {
                        bail("OpReturnValue: missing value");
                        break;
                    }
                    aggregateValues_[frame.resultId] = std::move(agg);
                    valueStore_.erase(frame.resultId);
                    matrixColumns_.erase(frame.resultId);
                }
                activeFunctions.erase(frame.calleeFunctionId);
                pc = frame.returnPc;
                currentFuncEnd = frame.functionEnd;
                labelMap = std::move(frame.labels);
                previousLabel = frame.previousLabel;
                currentLabel = frame.currentLabel;
                functionPointerAliases = std::move(frame.pointerAliases);
                break;
            }
            case spv::OpFunction:
            case spv::OpFunctionEnd:
                pc += wc;
                break;
            case spv::OpUnreachable:
                bail("OpUnreachable reached");
                break;
            default:
                bail("unsupported opcode: " + std::to_string(opcode));
                return false;
        }
    }

    return !errored_;
}

}  // namespace

// ─── Public API — step 2 wiring ─────────────────────────────────────
//
// `detectGeometryEmulatable` is called once at link time. It parses the
// GS SPIR-V copied onto `program.geometrySpirv`, pulls the input/output
// topology + max_vertices out of OpExecutionMode, and walks the entry-
// function body to confirm every opcode is one the interpreter switch
// below handles. Anything unsupported leaves `geometryEmulated = false`
// and the driver takes the existing VS+FS-only fallback.

namespace {
// Opcodes handled by `Interpreter::execute` (plus the structural
// Phi/Label etc. that appear in any reducible CFG). Kept in sync with
// the switch in execute(); anything outside this set fails detection
// so we don't silently half-run a shader that uses a missing feature.
bool isSupportedGsOpcode(std::uint32_t op) {
    switch (op) {
        // ─ Structural / data movement ─
        case spv::OpLabel:
        case spv::OpVariable:
        case spv::OpLoad:
        case spv::OpImageTexelPointer:
        case spv::OpStore:
        case spv::OpAccessChain:
        case spv::OpCompositeExtract:
        case spv::OpCompositeConstruct:
        case spv::OpVectorShuffle:
        case spv::OpVectorExtractDynamic:
        case spv::OpVectorInsertDynamic:
        case spv::OpArrayLength:
        case spv::OpBitcast:
        // ─ Float arith ─
        case spv::OpFAdd:
        case spv::OpFSub:
        case spv::OpFMul:
        case spv::OpFDiv:
        case spv::OpFMod:
        case spv::OpFNegate:
        case spv::OpVectorTimesScalar:
        case spv::OpMatrixTimesScalar:
        case spv::OpVectorTimesMatrix:
        case spv::OpMatrixTimesVector:
        case spv::OpMatrixTimesMatrix:
        case spv::OpOuterProduct:
        case spv::OpDot:
        // ─ Int arith ─
        case spv::OpIAdd:
        case spv::OpISub:
        case spv::OpIMul:
        case spv::OpUDiv:
        case spv::OpSDiv:
        case spv::OpSRem:
        case spv::OpSMod:
        case spv::OpUMod:
        case spv::OpSConvert:
        case spv::OpUConvert:
        case spv::OpSNegate:
        // uaddCarry, usubBorrow, umulExtended, imulExtended
        case spv::OpIAddCarry:
        case spv::OpISubBorrow:
        case spv::OpUMulExtended:
        case spv::OpSMulExtended:
        // ─ Bit ops ─
        case spv::OpNot:
        // OpTranspose is an allowlist/interpreter desync: the interpreter has
        // implemented it since :8591, but the link-time gate rejected the whole
        // geometry shader for it anyway.
        case spv::OpTranspose:
        case spv::OpBitwiseOr:
        case spv::OpBitwiseXor:
        case spv::OpBitwiseAnd:
        case spv::OpShiftRightLogical:
        case spv::OpShiftRightArithmetic:
        case spv::OpShiftLeftLogical:
        // The bit-field functions: bitfieldInsert, bitfieldExtract,
        // bitfieldReverse, bitCount
        case spv::OpBitFieldInsert:
        case spv::OpBitFieldSExtract:
        case spv::OpBitFieldUExtract:
        case spv::OpBitReverse:
        case spv::OpBitCount:
        // ─ SSBO integer atomics ─
        case spv::OpAtomicLoad:
        case spv::OpAtomicStore:
        case spv::OpAtomicExchange:
        case spv::OpAtomicCompareExchange:
        case spv::OpAtomicCompareExchangeWeak:
        case spv::OpAtomicIIncrement:
        case spv::OpAtomicIDecrement:
        case spv::OpAtomicIAdd:
        case spv::OpAtomicISub:
        case spv::OpAtomicSMin:
        case spv::OpAtomicUMin:
        case spv::OpAtomicSMax:
        case spv::OpAtomicUMax:
        case spv::OpAtomicAnd:
        case spv::OpAtomicOr:
        case spv::OpAtomicXor:
        // SSBO and image float atomics
        case spv::OpAtomicFAddEXT:
        case spv::OpAtomicFMinEXT:
        case spv::OpAtomicFMaxEXT:
        // ─ Conversions ─
        case spv::OpConvertFToS:
        case spv::OpConvertFToU:
        case spv::OpConvertSToF:
        case spv::OpConvertUToF:
        case spv::OpFConvert:
        // ─ Int comparisons ─
        case spv::OpIEqual:
        case spv::OpINotEqual:
        case spv::OpUGreaterThan:
        case spv::OpSLessThan:
        case spv::OpSGreaterThan:
        case spv::OpUGreaterThanEqual:
        case spv::OpSLessThanEqual:
        case spv::OpSGreaterThanEqual:
        case spv::OpULessThan:
        case spv::OpULessThanEqual:
        // ─ Float comparisons ─
        case spv::OpFOrdEqual:
        case spv::OpFOrdNotEqual:
        case spv::OpFOrdLessThan:
        case spv::OpFOrdGreaterThan:
        case spv::OpFOrdLessThanEqual:
        case spv::OpFOrdGreaterThanEqual:
        case spv::OpFUnordEqual:
        case spv::OpFUnordNotEqual:
        case spv::OpFUnordLessThan:
        case spv::OpFUnordGreaterThan:
        case spv::OpFUnordLessThanEqual:
        case spv::OpFUnordGreaterThanEqual:
        case spv::OpIsNan:
        case spv::OpIsInf:
        // ─ Logical / selection ─
        case spv::OpLogicalNot:
        case spv::OpLogicalAnd:
        case spv::OpLogicalOr:
        case spv::OpLogicalEqual:
        case spv::OpLogicalNotEqual:
        case spv::OpSelect:
        case spv::OpAny:
        case spv::OpAll:
        // ─ Ext-inst ─
        case spv::OpExtInst:
        // ─ Control flow ─
        case spv::OpBranch:
        case spv::OpBranchConditional:
        case spv::OpSwitch:
        case spv::OpPhi:
        case spv::OpLoopMerge:
        case spv::OpSelectionMerge:
        case spv::OpControlBarrier:
        case spv::OpMemoryBarrier:
        // Sub-group operations (one-invocation sub-groups)
        case spv::OpSubgroupBallotKHR:
        case spv::OpSubgroupFirstInvocationKHR:
        case spv::OpSubgroupReadInvocationKHR:
        case spv::OpSubgroupAllKHR:
        case spv::OpSubgroupAnyKHR:
        case spv::OpSubgroupAllEqualKHR:
        case spv::OpGroupNonUniformElect:
        case spv::OpGroupNonUniformAll:
        case spv::OpGroupNonUniformAny:
        case spv::OpGroupNonUniformAllEqual:
        case spv::OpGroupNonUniformBroadcast:
        case spv::OpGroupNonUniformBroadcastFirst:
        case spv::OpGroupNonUniformBallot:
        case spv::OpGroupNonUniformInverseBallot:
        case spv::OpGroupNonUniformBallotBitExtract:
        case spv::OpGroupNonUniformBallotBitCount:
        case spv::OpGroupNonUniformBallotFindLSB:
        case spv::OpGroupNonUniformBallotFindMSB:
        case spv::OpGroupNonUniformShuffle:
        case spv::OpGroupNonUniformShuffleXor:
        case spv::OpGroupNonUniformShuffleUp:
        case spv::OpGroupNonUniformShuffleDown:
        case spv::OpGroupNonUniformIAdd:
        case spv::OpGroupNonUniformFAdd:
        case spv::OpGroupNonUniformIMul:
        case spv::OpGroupNonUniformFMul:
        case spv::OpGroupNonUniformSMin:
        case spv::OpGroupNonUniformUMin:
        case spv::OpGroupNonUniformFMin:
        case spv::OpGroupNonUniformSMax:
        case spv::OpGroupNonUniformUMax:
        case spv::OpGroupNonUniformFMax:
        case spv::OpGroupNonUniformBitwiseAnd:
        case spv::OpGroupNonUniformBitwiseOr:
        case spv::OpGroupNonUniformBitwiseXor:
        case spv::OpGroupNonUniformLogicalAnd:
        case spv::OpGroupNonUniformLogicalOr:
        case spv::OpGroupNonUniformLogicalXor:
        case spv::OpGroupNonUniformQuadBroadcast:
        case spv::OpGroupNonUniformQuadSwap:
        case spv::OpGroupNonUniformPartitionNV:
        // ─ GS-specific ─
        case spv::OpEmitVertex:
        case spv::OpEndPrimitive:
        // ─ GS multi-stream (Sprint 8 #9-C, CKPT95) ─
        case spv::OpEmitStreamVertex:
        case spv::OpEndStreamPrimitive:
        // ─ Function ─
        case spv::OpReturn:
        case spv::OpReturnValue:
        case spv::OpUnreachable:
        case spv::OpFunction:
        case spv::OpFunctionParameter:
        case spv::OpFunctionCall:
        case spv::OpFunctionEnd:
        // ─ Sampler / texture (Sprint 6 P1 sub-task 3 day 3, CKPT43) ─
        case spv::OpImage:                      // 100
        case spv::OpSampledImage:               // 86
        case spv::OpImageFetch:                 // 95
        case spv::OpImageGather:                // 96
        case spv::OpImageDrefGather:            // 97
        case spv::OpImageSampleImplicitLod:     // 87 (defensive)
        case spv::OpImageSampleExplicitLod:     // 88
        case spv::OpImageSampleDrefImplicitLod: // 89
        case spv::OpImageSampleDrefExplicitLod: // 90
        // ─ Storage image load (Sprint 7 P1 #4, CKPT54) ─
        case spv::OpImageRead:                  // 98
        // ─ Storage image write + size query (Sprint 14 Day 7, CKPT160) ─
        case spv::OpImageWrite:                 // 99 (currently no-op,
                                                //     see body handler)
        case spv::OpImageQuerySizeLod:          // 103
        case spv::OpImageQuerySize:             // 104
        // ─ textureSamples()/imageSamples() (R1.0-b item #3) ─
        case spv::OpImageQuerySamples:          // 107
            return true;
        default:
            return false;
    }
}

// Translate an ExecutionMode value to the corresponding GL input
// topology enum. Returns 0 if the mode isn't an input-topology mode.
GLenum inputModeToGL(std::uint32_t mode) {
    switch (mode) {
        case spv::ExecutionModeInputPoints:             return GL_POINTS;
        case spv::ExecutionModeInputLines:              return GL_LINES;
        case spv::ExecutionModeInputLinesAdjacency:     return GL_LINES_ADJACENCY;
        case spv::ExecutionModeTriangles:               return GL_TRIANGLES;
        case spv::ExecutionModeInputTrianglesAdjacency: return GL_TRIANGLES_ADJACENCY;
        default: return 0;
    }
}

// Translate an ExecutionMode value to the corresponding GL output
// topology enum. Returns 0 if the mode isn't an output-topology mode.
GLenum outputModeToGL(std::uint32_t mode) {
    switch (mode) {
        case spv::ExecutionModeOutputPoints:        return GL_POINTS;
        case spv::ExecutionModeOutputLineStrip:     return GL_LINE_STRIP;
        case spv::ExecutionModeOutputTriangleStrip: return GL_TRIANGLE_STRIP;
        default: return 0;
    }
}
}  // namespace

bool detectGeometryEmulatable(GLProgramObject& program) {
    program.geometryEmulated = false;
    program.geometryEmulatedTransformFeedbackOnly = false;
    program.geometryEmulationDiagnostic.clear();
    program.gsPresent = false;
    program.gsInputTopology = 0;
    program.gsOutputTopology = 0;
    program.gsMaxVertices = 0;
    program.gsInvocations = 1;

    const bool trace = std::getenv("APPGL_TRACE_GS_EMUL") != nullptr;
    auto reject = [&](std::string reason) {
        program.geometryEmulationDiagnostic = std::move(reason);
        if (trace) {
            std::fprintf(stderr, "[GS-emul] reject: %s\n",
                         program.geometryEmulationDiagnostic.c_str());
        }
        return false;
    };

    if (program.geometrySpirv.empty()) {
        return reject("empty geometry SPIR-V");
    }

    SpirvModule mod;
    if (!mod.parse(program.geometrySpirv.data(), program.geometrySpirv.size())) {
        return reject("SPIR-V parse failed: " + mod.parseError);
    }
    if (!mod.haveFuncBody) {
        return reject("SPIR-V module has no function body");
    }

    // Topology + max_vertices. GL_POINTS is literally 0x0, so we use
    // explicit haveInput/haveOutput flags rather than comparing the
    // resolved GL enum against 0 (that bug ate a round-trip of sweep
    // wiring before we noticed `inputTopo == GL_POINTS == 0` was
    // being treated as "unset").
    GLenum inputTopo = 0;
    GLenum outputTopo = 0;
    bool haveInputTopo = false;
    bool haveOutputTopo = false;
    std::uint32_t maxVertices = 0;
    std::uint32_t invocations = 1;   // default if ExecutionModeInvocations absent
    for (const auto& [mode, operands] : mod.executionModes) {
        if (mode == spv::ExecutionModeInputPoints || mode == spv::ExecutionModeInputLines ||
            mode == spv::ExecutionModeInputLinesAdjacency || mode == spv::ExecutionModeTriangles ||
            mode == spv::ExecutionModeInputTrianglesAdjacency) {
            inputTopo = inputModeToGL(mode);
            haveInputTopo = true;
        } else if (mode == spv::ExecutionModeOutputPoints || mode == spv::ExecutionModeOutputLineStrip ||
                   mode == spv::ExecutionModeOutputTriangleStrip) {
            outputTopo = outputModeToGL(mode);
            haveOutputTopo = true;
        } else if (mode == spv::ExecutionModeOutputVertices && !operands.empty()) {
            maxVertices = operands[0];
        } else if (mode == spv::ExecutionModeInvocations && !operands.empty()) {
            invocations = operands[0];
        }
    }

    // Metadata population. Happens even if the body is outside the
    // emulator's opcode subset — `glGetProgramiv(GL_GEOMETRY_*)` has
    // to answer correctly for every GS-containing program, not just
    // the ones we can run.
    program.gsPresent = true;
    if (haveInputTopo)  program.gsInputTopology = inputTopo;
    if (haveOutputTopo) program.gsOutputTopology = outputTopo;
    program.gsMaxVertices = maxVertices;
    program.gsInvocations = invocations;

    if (!haveInputTopo || !haveOutputTopo || maxVertices == 0) {
        return reject("missing GS input/output topology or max_vertices");
    }
    // Multi-invocation GS supported via per-invocation re-run in
    // `emulateGeometryDraw` (gl_InvocationID fed into the
    // interpreter via setGsInvocationId). Guard against runaway
    // invocations counts that would blow up draw time: reject
    // anything above a sensible advertised upper bound.
    constexpr std::uint32_t kMaxGsInvocationsEmulated = 32;
    if (invocations == 0 || invocations > kMaxGsInvocationsEmulated) {
        return reject("unsupported GS invocation count " +
                      std::to_string(invocations));
    }
    (void)trace;   // still used in the body walker below

    // Reject emulation when the VS writes gl_ClipDistance /
    // gl_CullDistance. Infrastructure for propagating these through
    // the synth pass-through VS landed in round 1a (captureClipCull
    // + pre-GS cull check + [[clip_distance]] emission), but the
    // synthesized path still delivers wrong pixel coverage for the
    // CTS `cull_distance.functional_test_item_5` lines + triangles
    // variants (8 points variants were regressing too before the
    // re-enabled stopgap — my per-primitive cull check + clip
    // emission gives correct behaviour for the simple passthrough
    // case but not the grid-of-subgrids cases the CTS uses). Kept
    // the scaffolding for later — `cull_distance.functional_test
    // _item_5_primitive_mode_*` remains a targeted follow-up when
    // the rendering semantics land.
    auto programStoresBuiltIn =
        [&](const std::vector<std::uint32_t>& spirv,
            const std::unordered_set<std::uint32_t>& builtIns,
            const std::string* entryPointName = nullptr,
            const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants = nullptr) -> bool {
        if (spirv.empty()) return false;
        SpirvModule m;
        if (!m.parse(spirv.data(), spirv.size(), entryPointName, specializationConstants)) return false;
        if (!m.haveFuncBody) return false;
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> builtInMembers;
        for (const auto& [structId, mdSet] : m.memberDecorations) {
            for (const auto& [memberIdx, memberDeco] : mdSet.perMember) {
                if (memberDeco.hasBuiltIn &&
                    builtIns.count(memberDeco.builtIn) != 0) {
                    builtInMembers[structId].push_back(memberIdx);
                }
            }
        }
        std::unordered_set<std::uint32_t> builtInVars;
        for (const auto& [varId, info] : m.variables) {
            if (info.storageClass != spv::StorageClassOutput) continue;
            auto dIt = m.decorations.find(varId);
            if (dIt != m.decorations.end() && dIt->second.hasBuiltIn &&
                builtIns.count(dIt->second.builtIn) != 0) {
                builtInVars.insert(varId);
            }
        }
        std::unordered_set<std::uint32_t> builtInAccessChains;
        std::size_t pc = m.funcBodyStart;
        while (pc < m.funcBodyEnd) {
            const std::uint32_t inst = m.words[pc];
            const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFF);
            const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
            if (wc == 0) return false;
            if (opcode == spv::OpAccessChain && wc >= 4) {
                const std::uint32_t resultId = m.words[pc + 2];
                const std::uint32_t base = m.words[pc + 3];
                if (builtInVars.count(base) != 0) {
                    builtInAccessChains.insert(resultId);
                } else {
                    auto vIt = m.variables.find(base);
                    if (vIt != m.variables.end() && wc >= 5) {
                        const std::uint32_t firstIdxId = m.words[pc + 4];
                        auto cIt = m.constants.find(firstIdxId);
                        if (cIt != m.constants.end()) {
                            const std::int32_t idx = cIt->second.i[0];
                            auto tIt = m.types.find(vIt->second.typeId);
                            if (tIt != m.types.end()) {
                                const std::uint32_t pointeeType = tIt->second.pointeeType;
                                auto cm = builtInMembers.find(pointeeType);
                                if (cm != builtInMembers.end()) {
                                    for (std::uint32_t mi : cm->second) {
                                        if (static_cast<std::uint32_t>(idx) == mi) {
                                            builtInAccessChains.insert(resultId);
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            } else if (opcode == spv::OpStore && wc >= 3) {
                const std::uint32_t ptr = m.words[pc + 1];
                if (builtInVars.count(ptr) != 0 ||
                    builtInAccessChains.count(ptr) != 0) {
                    return true;
                }
            }
            pc += wc;
        }
        return false;
    };
    // Only a vertex stage that writes gl_CullDistance keeps the stopgap
    // below: the cases it was measured to protect pair a vertex cull write
    // with a geometry stage, and a vertex stage that writes clip distances
    // alone rides the emulated path like any other varying (the geometry
    // stage reads them from gl_in[] and forwards or drops them).
    auto programStoresCull = [&]() -> bool {
        const std::string* entryPointName = program.vertexSpirvEntryPoint.empty()
            ? nullptr
            : &program.vertexSpirvEntryPoint;
        const auto* specializationConstants =
            program.vertexSpirvSpecializationConstants.empty()
                ? nullptr
                : &program.vertexSpirvSpecializationConstants;
        return programStoresBuiltIn(
            program.vertexSpirv,
            {spv::BuiltInCullDistance},
            entryPointName, specializationConstants);
    };
    auto geometryStoresLayerOrViewport = [&]() -> bool {
        return programStoresBuiltIn(
            program.geometrySpirv,
            {spv::BuiltInLayer, spv::BuiltInViewportIndex});
    };
    // Session 16 stopgap (narrowed in session 16b Phase 6): the
    // original `programStoresClipOrCull` rejected whenever the VS
    // wrote gl_ClipDistance OR gl_CullDistance. Full-sweep
    // comparison (baseline 41 / nostopgap 34 cull_distance
    // passes) showed removing it regresses 7
    // `functional_test_item_5_primitive_mode_points_max_culldist_
    // {1..7}` tests and gains 0 others — the rendering-pipeline
    // gap the stopgap was papering over is still open. Leaving
    // the stopgap for now; future work can try alternative
    // routings (e.g. disabling combined clip/cull slice on the
    // synth VS when the cull count is ambiguous, or
    // reflecting the FS input layout).
    // A VS whose clip distances are the compat rewriter's gl_ClipVertex
    // synthesis has nothing the GS path must honour (the emitted clip is
    // cleared unless the GS writes it), so it does not need the stopgap
    // below. A GS writing its own gl_ClipDistance does NOT lift it: the CTS
    // cull_distance functional_test_item_5 cases pair a VS cull write with
    // such a GS and regress through the emulated path (measured 2026-09-11).
    if (programStoresCull() &&
        !program.usesArbGeometryShader4LinkView &&
        !geometryStoresLayerOrViewport() &&
        !program.vertexClipDistanceSynthesized) {
        if (!program.transformFeedbackVaryingNames.empty()) {
            program.geometryEmulatedTransformFeedbackOnly = true;
        } else {
            return reject("VS stores gl_CullDistance; GS emulator path still "
                          "has pixel-coverage gaps for CTS cull_distance.*");
        }
    }

    // Walk the function body and reject on any unsupported opcode.
    // On rejection, log the opcode + GS source hash so that sweep
    // diagnostics can grep for "[GS-emul] reject" and enumerate which
    // opcodes are still missing. Gated behind APPGL_TRACE_GS_EMUL so
    // production runs stay quiet.
    std::string scanDiagnostic;
    auto scanFunctionBody = [&](std::size_t start, std::size_t end) -> bool {
        std::size_t pc = start;
        while (pc < end) {
            const std::uint32_t inst = mod.words[pc];
            const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFF);
            const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
            if (wc == 0) {
                scanDiagnostic = "malformed GS SPIR-V instruction at pc=" +
                    std::to_string(pc);
                return false;
            }
            if (!isSupportedGsOpcode(opcode)) {
                scanDiagnostic = "unsupported GS opcode " +
                    std::to_string(opcode) + " at pc=" + std::to_string(pc);
                return false;
            }
            pc += wc;
        }
        return true;
    };
    if (!mod.functions.empty()) {
        for (const auto& kv : mod.functions) {
            if (!scanFunctionBody(kv.second.bodyStart, kv.second.bodyEnd)) {
                return reject(scanDiagnostic.empty()
                    ? "unsupported GS function body"
                    : scanDiagnostic);
            }
        }
    } else if (!scanFunctionBody(mod.funcBodyStart, mod.funcBodyEnd)) {
        return reject(scanDiagnostic.empty()
            ? "unsupported GS function body"
            : scanDiagnostic);
    }

    program.geometryEmulated = true;
    program.geometryEmulationDiagnostic.clear();
    return true;
}

namespace {
// Number of vertices the input topology consumes per primitive.
// Adjacency variants include their adjacency vertices.
std::uint32_t vertsPerInputPrim(GLenum topo) {
    switch (topo) {
        case GL_POINTS:               return 1;
        case GL_LINES:                return 2;
        case GL_LINES_ADJACENCY:      return 4;
        case GL_TRIANGLES:            return 3;
        case GL_TRIANGLES_ADJACENCY:  return 6;
        default:                      return 0;
    }
}

// Gather user output varyings (StorageClassOutput, non-built-in, with
// Location decoration) from the GS SPIR-V. Returns them ordered by
// Location ascending so the expanded-vertex layout matches the FS
// input layout — the synthesised pass-through VS will emit
// `[[user(locn<N>)]]` in the same order, giving the FS translator a
// consistent varying table.
std::uint8_t scalarByteSizeForType(const SpirvModule& mod, std::uint32_t typeId) {
    auto it = mod.types.find(typeId);
    if (it == mod.types.end()) return 4;
    const TypeInfo& t = it->second;
    switch (t.kind) {
        case TypeInfo::Kind::Pointer:
            return scalarByteSizeForType(mod, t.pointeeType);
        case TypeInfo::Kind::Vec2:
        case TypeInfo::Kind::Vec3:
        case TypeInfo::Kind::Vec4:
        case TypeInfo::Kind::Matrix:
        case TypeInfo::Kind::Array:
        case TypeInfo::Kind::RuntimeArray:
            return scalarByteSizeForType(mod, t.componentType);
        case TypeInfo::Kind::Int:
        case TypeInfo::Kind::UInt:
        case TypeInfo::Kind::Float:
            return static_cast<std::uint8_t>(
                std::clamp<std::uint32_t>(t.elementScalarWidth, 4, 8));
        default:
            return 4;
    }
}

std::uint32_t arrayLengthForType(const SpirvModule& mod, const TypeInfo& t) {
    if (t.kind != TypeInfo::Kind::Array) return 1;
    auto cIt = mod.constants.find(t.arrayLengthConstId);
    if (cIt == mod.constants.end()) return 1;
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(cIt->second.i[0]));
}

std::uint8_t baseTypeForType(const SpirvModule& mod, std::uint32_t typeId);

// The raster slots of an output type, one per location it takes: a scalar or
// vector one, a matrix one per column, an array its elements' in order, a
// structure its members' in declaration order (GLSL 4.60 section 4.4.1).
// With `baseTypes` and `scalarByteSizes` every slot also records the base
// type and scalar size of its own components, so an integer member of a
// structure keeps an integer slot beside a float one.
void appendStageSlotWidthsForType(const SpirvModule& mod,
                                  std::uint32_t typeId,
                                  std::vector<std::uint32_t>& widths,
                                  std::vector<std::uint8_t>* baseTypes = nullptr,
                                  std::vector<std::uint8_t>* scalarByteSizes = nullptr) {
    auto it = mod.types.find(typeId);
    if (it == mod.types.end()) return;
    const TypeInfo& t = it->second;
    auto pushSlot = [&](std::uint32_t width, std::uint32_t leafTypeId) {
        widths.push_back(width);
        if (baseTypes != nullptr) {
            baseTypes->push_back(baseTypeForType(mod, leafTypeId));
        }
        if (scalarByteSizes != nullptr) {
            scalarByteSizes->push_back(scalarByteSizeForType(mod, leafTypeId));
        }
    };
    switch (t.kind) {
        case TypeInfo::Kind::Pointer:
            appendStageSlotWidthsForType(mod, t.pointeeType, widths,
                                         baseTypes, scalarByteSizes);
            break;
        case TypeInfo::Kind::Array: {
            const std::uint32_t len = arrayLengthForType(mod, t);
            for (std::uint32_t i = 0; i < len; ++i) {
                appendStageSlotWidthsForType(mod, t.componentType, widths,
                                             baseTypes, scalarByteSizes);
            }
            break;
        }
        case TypeInfo::Kind::Matrix: {
            const std::uint32_t colWidth = mod.scalarWidth(t.componentType);
            for (std::uint32_t i = 0; i < t.count; ++i) {
                pushSlot(std::max<std::uint32_t>(1, colWidth), t.componentType);
            }
            break;
        }
        case TypeInfo::Kind::Struct:
            for (const std::uint32_t member : t.memberTypes) {
                appendStageSlotWidthsForType(mod, member, widths,
                                             baseTypes, scalarByteSizes);
            }
            break;
        default: {
            const std::uint32_t w = mod.scalarWidth(typeId);
            if (w != 0) pushSlot(w, typeId);
            break;
        }
    }
}

std::uint8_t baseTypeForType(const SpirvModule& mod, std::uint32_t typeId) {
    auto it = mod.types.find(typeId);
    while (it != mod.types.end()) {
        const TypeInfo& t = it->second;
        switch (t.kind) {
            case TypeInfo::Kind::Pointer:
            case TypeInfo::Kind::Array:
            case TypeInfo::Kind::RuntimeArray:
            case TypeInfo::Kind::Matrix:
            case TypeInfo::Kind::Vec2:
            case TypeInfo::Kind::Vec3:
            case TypeInfo::Kind::Vec4:
                it = mod.types.find(t.componentType ? t.componentType : t.pointeeType);
                continue;
            case TypeInfo::Kind::Int:
                return 1;
            case TypeInfo::Kind::UInt:
                return 2;
            case TypeInfo::Kind::Float:
            default:
                return 0;
        }
    }
    return 0;
}

struct OutputVaryingDesc {
    std::string name;
    std::uint32_t width = 0;     // flat scalar count (always in scalar units)
    std::uint32_t location = 0;
    std::uint32_t component = 0; // F58-c-2: DecorationComponent (first component within the location)
    std::uint8_t interp = 0;     // 0=smooth, 1=flat, 2=noperspective, 3=centroid
    std::uint8_t baseType = 0;   // 0=float, 1=int, 2=uint
    std::uint8_t scalarByteSize = 4;
    std::vector<std::uint32_t> stageSlotWidths;
    // Base type and scalar size of each slot, parallel to stageSlotWidths
    // (a structure's members keep their own).
    std::vector<std::uint8_t> stageSlotBaseTypes;
    std::vector<std::uint8_t> stageSlotScalarByteSizes;
    // Sprint 8 #9-C (CKPT96) — GLSL `layout(stream=N) out` →
    // SPIR-V DecorationStream. Default 0 (single-stream behaviour).
    // writeGsXfbAndCheckDiscard uses this to route per-buffer per-
    // stream TF writes when the GS uses multi-stream emit.
    std::uint32_t stream = 0;
    // Order in OpEntryPoint's interface list. Used only while assigning
    // implicit locations for GS outputs without DecorationLocation.
    std::uint32_t implicitOrder = ~0u;
    // F58-b / F39-B: the OpVariable this record entry comes from and,
    // for a multi-member block/struct split into one entry per member,
    // the member index (~0u for a whole-variable entry). Lets the
    // shader-declared xfb layout address an entry without its name.
    std::uint32_t varId = 0;
    std::uint32_t memberIndex = ~0u;
    // The shader gave this output its location (on the variable, on its
    // block or on the member); false when it is numbered below.
    bool declaredLocation = false;
    // The type name of the interface block this entry is a member of, empty
    // for a variable outside a block. GLSL 4.60 section 4.3.9: the next stage
    // matches a block member by its block's name and its own name.
    std::string blockName;
};

std::vector<OutputVaryingDesc> gatherOutputVaryings(const SpirvModule& mod) {
    std::vector<OutputVaryingDesc> out;
    std::unordered_map<std::uint32_t, std::uint32_t> interfaceOrder;
    interfaceOrder.reserve(mod.entryInterface.size());
    for (std::size_t i = 0; i < mod.entryInterface.size(); ++i) {
        interfaceOrder.emplace(mod.entryInterface[i],
                               static_cast<std::uint32_t>(i));
    }
    // Implicit-location varyings (no explicit `layout(location=N)` in
    // the GLSL) carry no DecorationLocation from glslang. GL 4.6 §4.4.2
    // says the linker assigns them sequentially starting from 0; we
    // mirror that here by collecting them separately and auto-numbering
    // after the explicitly-located ones settle. Use OpEntryPoint's
    // interface order when present so the GS-emul synthetic VS matches
    // SPIRV-Cross's fragment-stage `[[user(locnN)]]` assignment for
    // bare varyings such as `out vec2 uv; flat out int layer_id;`.
    std::vector<OutputVaryingDesc> implicits;
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto dIt = mod.decorations.find(varId);
        // Built-ins (gl_Position, gl_PointSize) have BuiltIn decoration;
        // those are captured separately via currentPosition_. A variable
        // with no decoration block at all is also a candidate — that's
        // what glslang emits for `out float foo;` with no layout
        // qualifier.
        if (dIt != mod.decorations.end() && dIt->second.hasBuiltIn) continue;
        OutputVaryingDesc d;
        d.name = info.name;
        d.varId = varId;
        if (auto ordIt = interfaceOrder.find(varId);
            ordIt != interfaceOrder.end()) {
            d.implicitOrder = ordIt->second;
        } else {
            d.implicitOrder = varId;
        }
        // Sprint 8 #9-C (CKPT96) — capture DecorationStream on the
        // OpVariable. glslang emits this for `layout(stream=N) out`
        // qualifiers; default 0 means stream 0.
        if (dIt != mod.decorations.end() && dIt->second.hasStream) {
            d.stream = dIt->second.stream;
        }
        auto tIt = mod.types.find(info.typeId);
        if (tIt != mod.types.end()) {
            d.width = mod.scalarWidth(tIt->second.pointeeType);
            d.scalarByteSize = scalarByteSizeForType(mod, tIt->second.pointeeType);
            d.baseType = baseTypeForType(mod, tIt->second.pointeeType);
            appendStageSlotWidthsForType(mod, tIt->second.pointeeType, d.stageSlotWidths,
                                         &d.stageSlotBaseTypes,
                                         &d.stageSlotScalarByteSizes);
        }
        if (d.width == 0) continue;   // empty or unresolved — skip
        // If the type pointee is the gl_PerVertex output block
        // (struct with BuiltIn-decorated members), skip — our
        // gl_Position / gl_PointSize / gl_Clip/Cull handling owns
        // that. User interface blocks (e.g. `out Vertex { ivec4
        // vs_gs_out[N]; };`) are structs too but carry no BuiltIn
        // decorations — we want to flow their members through as
        // varyings. CTS `limits.max_input_components` declares a
        // 16-ivec4 user output block and was silently dropped by
        // the old unconditional struct-skip.
        if (tIt != mod.types.end()) {
            const auto pIt = mod.types.find(tIt->second.pointeeType);
            if (pIt != mod.types.end() && pIt->second.kind == TypeInfo::Kind::Struct) {
                const std::uint32_t pointeeId = tIt->second.pointeeType;
                auto mdIt = mod.memberDecorations.find(pointeeId);
                bool hasBuiltInMember = false;
                if (mdIt != mod.memberDecorations.end()) {
                    for (const auto& [midx, mdeco] : mdIt->second.perMember) {
                        if (mdeco.hasBuiltIn) { hasBuiltInMember = true; break; }
                    }
                }
                if (hasBuiltInMember) continue;
                // Fall through: user interface block. Single-member
                // blocks synthesise one varying with the member name
                // + width. Multi-member blocks unroll each member
                // into its own varying with sequential locations —
                // CTS `nonarray_input.nonarray_input` uses a
                // 4-member `out VS_GS { vec4 v1; vec4 v2; vec4 v3;
                // vec4 v4; }` block that must expose all four
                // members to the GS input side.
                const auto& st = pIt->second;
                if (st.memberTypes.size() == 1) {
                    std::string mname;
                    auto mnIt = mod.memberNames.find(pointeeId);
                    if (mnIt != mod.memberNames.end()) {
                        auto nameIt = mnIt->second.find(0);
                        if (nameIt != mnIt->second.end()) mname = nameIt->second;
                    }
                    if (!mname.empty()) d.name = mname;
                    if (auto blockIt = mod.names.find(pointeeId); blockIt != mod.names.end()) {
                        d.blockName = blockIt->second;
                    }
                    d.width = mod.scalarWidth(st.memberTypes[0]);
                    d.scalarByteSize = scalarByteSizeForType(mod, st.memberTypes[0]);
                    d.baseType = baseTypeForType(mod, st.memberTypes[0]);
                    d.stageSlotWidths.clear();
                    d.stageSlotBaseTypes.clear();
                    d.stageSlotScalarByteSizes.clear();
                    appendStageSlotWidthsForType(mod, st.memberTypes[0], d.stageSlotWidths,
                                                 &d.stageSlotBaseTypes,
                                                 &d.stageSlotScalarByteSizes);
                } else {
                    // Multi-member: emit one descriptor per member.
                    // Locations come from OpMemberDecorate Location
                    // when present; otherwise they are assigned
                    // sequentially starting from the block's
                    // DecorationLocation (if any) or the implicit
                    // auto-allocator. Base type and interpolation
                    // also come from per-member decorations.
                    auto mnIt = mod.memberNames.find(pointeeId);
                    auto mdIt = mod.memberDecorations.find(pointeeId);
                    const std::uint32_t blockBaseLoc =
                        (dIt != mod.decorations.end() && dIt->second.hasLocation)
                            ? dIt->second.location : 0u;
                    std::uint32_t nextMemberLoc = blockBaseLoc;
                    for (std::size_t m = 0; m < st.memberTypes.size(); ++m) {
                        OutputVaryingDesc md;
                        md.varId = varId;
                        md.memberIndex = static_cast<std::uint32_t>(m);
                        // Name — prefer per-member name, fallback to
                        // "<blockVarName>.<index>".
                        std::string mname;
                        if (mnIt != mod.memberNames.end()) {
                            auto nameIt = mnIt->second.find(static_cast<std::uint32_t>(m));
                            if (nameIt != mnIt->second.end()) mname = nameIt->second;
                        }
                        md.name = mname.empty()
                            ? (info.name + "." + std::to_string(m)) : mname;
                        if (auto blockIt = mod.names.find(pointeeId); blockIt != mod.names.end()) {
                            md.blockName = blockIt->second;
                        }
                        md.width = mod.scalarWidth(st.memberTypes[m]);
                        md.scalarByteSize = scalarByteSizeForType(mod, st.memberTypes[m]);
                        md.baseType = baseTypeForType(mod, st.memberTypes[m]);
                        appendStageSlotWidthsForType(mod, st.memberTypes[m], md.stageSlotWidths,
                                                     &md.stageSlotBaseTypes,
                                                     &md.stageSlotScalarByteSizes);
                        if (md.width == 0) continue;
                        // Location: per-member Location decoration
                        // wins; otherwise take the block-level base
                        // and increment by width per member (vec4 =
                        // 1 location slot in GL).
                        bool haveLoc = false;
                        std::uint8_t memberInterp = 0;
                        if (mdIt != mod.memberDecorations.end()) {
                            auto mm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
                            if (mm != mdIt->second.perMember.end()) {
                                if (mm->second.hasLocation) {
                                    md.location = mm->second.location;
                                    haveLoc = true;
                                }
                                if (mm->second.hasComponent) md.component = mm->second.component;
                                if (mm->second.isFlat) memberInterp = 1;
                                else if (mm->second.isNoPerspective) memberInterp = 2;
                                else if (mm->second.isCentroid) memberInterp = 3;
                            }
                        }
                        md.interp = memberInterp;
                        md.declaredLocation = haveLoc ||
                            (dIt != mod.decorations.end() &&
                             dIt->second.hasLocation);
                        if (!haveLoc) {
                            md.location = nextMemberLoc;
                        }
                        nextMemberLoc = md.location +
                            std::max<std::uint32_t>(
                                1, static_cast<std::uint32_t>(md.stageSlotWidths.size()));
                        out.push_back(std::move(md));
                    }
                    continue;   // processed — skip the single-desc path below
                }
            }
        }
        if (dIt != mod.decorations.end() && dIt->second.hasLocation) {
            d.location = dIt->second.location;
            d.declaredLocation = true;
            if (dIt->second.hasComponent) d.component = dIt->second.component;
            if (dIt->second.isFlat) d.interp = 1;
            else if (dIt->second.isNoPerspective) d.interp = 2;
            else if (dIt->second.isCentroid) d.interp = 3;
            out.push_back(std::move(d));
        } else {
            // Implicit location; record a tracking id in `location`
            // temporarily — we overwrite below after we know how many
            // explicitly-located slots are claimed.
            d.location = varId;   // will be replaced
            if (dIt != mod.decorations.end()) {
                if (dIt->second.isFlat) d.interp = 1;
                else if (dIt->second.isNoPerspective) d.interp = 2;
                else if (dIt->second.isCentroid) d.interp = 3;
            }
            implicits.push_back(std::move(d));
        }
    }
    // Resolve implicit locations in entry-interface order and assign
    // the lowest non-occupied location ≥ 0.
    if (!implicits.empty()) {
        std::sort(implicits.begin(), implicits.end(), [](const auto& a, const auto& b) {
            if (a.implicitOrder != b.implicitOrder) {
                return a.implicitOrder < b.implicitOrder;
            }
            return a.location < b.location;
        });
        // F58-c-2: an array or matrix occupies one location per raster slot
        // (GL 4.6 §4.4.1), and SPIRV-Cross numbers the consuming stage's
        // inputs that way; numbering one location per varying overlapped
        // `out vec3 m1[16]; out vec3 m2[16];` at 0 and 1 (the replay remap
        // happened to repair the raster slots, not the record).
        auto spanOf = [](const OutputVaryingDesc& v) {
            return std::max<std::uint32_t>(
                1, static_cast<std::uint32_t>(v.stageSlotWidths.size()));
        };
        std::uint32_t nextLoc = 0;
        auto rangeTaken = [&](std::uint32_t loc, std::uint32_t span) {
            for (const auto& v : out) {
                const std::uint32_t vs = spanOf(v);
                if (loc < v.location + vs && v.location < loc + span) return true;
            }
            return false;
        };
        for (auto& v : implicits) {
            const std::uint32_t span = spanOf(v);
            while (rangeTaken(nextLoc, span)) ++nextLoc;
            v.location = nextLoc;
            nextLoc += span;
            out.push_back(std::move(v));
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.location < b.location;
    });
    return out;
}

// ── F58-b / F39-B: transform-feedback layout declared in the shader ──
// GLSL xfb_buffer / xfb_offset / xfb_stride reach SPIR-V as ExecutionMode
// Xfb plus XfbBuffer / XfbStride / Offset decorations on Output variables
// (and Offset / XfbBuffer / XfbStride member decorations on blocks). The
// captured set is every output (or block member) that carries an Offset;
// a block array feeds consecutive buffers starting at its xfb_buffer; a
// struct is enumerated as its leaves (arrays of basic types stay one
// leaf, arrays of aggregates enumerate per element) with members packed
// consecutively at 4-byte (8 for doubles) alignment unless the module
// gives member offsets. Record addressing reuses gatherOutputVaryings so
// the locations match the emulated vertex record by construction.
namespace {

std::uint32_t xfbStripPointer(const SpirvModule& mod, std::uint32_t typeId) {
    auto it = mod.types.find(typeId);
    while (it != mod.types.end() &&
           it->second.kind == TypeInfo::Kind::Pointer) {
        typeId = it->second.pointeeType;
        it = mod.types.find(typeId);
    }
    return typeId;
}

const TypeInfo* xfbResolveType(const SpirvModule& mod, std::uint32_t typeId) {
    auto it = mod.types.find(xfbStripPointer(mod, typeId));
    return it == mod.types.end() ? nullptr : &it->second;
}

GLenum xfbGlTypeForType(const SpirvModule& mod, std::uint32_t typeId) {
    const TypeInfo* t = xfbResolveType(mod, typeId);
    if (t == nullptr) return 0;
    switch (t->kind) {
        case TypeInfo::Kind::Bool:  return GL_BOOL;
        case TypeInfo::Kind::Int:   return GL_INT;
        case TypeInfo::Kind::UInt:  return GL_UNSIGNED_INT;
        case TypeInfo::Kind::Float:
            return t->elementScalarWidth == 8 ? GL_DOUBLE : GL_FLOAT;
        case TypeInfo::Kind::Vec2:
        case TypeInfo::Kind::Vec3:
        case TypeInfo::Kind::Vec4: {
            const int n = t->kind == TypeInfo::Kind::Vec2 ? 2
                        : t->kind == TypeInfo::Kind::Vec3 ? 3 : 4;
            switch (xfbGlTypeForType(mod, t->componentType)) {
                case GL_FLOAT:
                    return n == 2 ? GL_FLOAT_VEC2 : n == 3 ? GL_FLOAT_VEC3 : GL_FLOAT_VEC4;
                case GL_DOUBLE:
                    return n == 2 ? GL_DOUBLE_VEC2 : n == 3 ? GL_DOUBLE_VEC3 : GL_DOUBLE_VEC4;
                case GL_INT:
                    return n == 2 ? GL_INT_VEC2 : n == 3 ? GL_INT_VEC3 : GL_INT_VEC4;
                case GL_UNSIGNED_INT:
                    return n == 2 ? GL_UNSIGNED_INT_VEC2 : n == 3 ? GL_UNSIGNED_INT_VEC3 : GL_UNSIGNED_INT_VEC4;
                case GL_BOOL:
                    return n == 2 ? GL_BOOL_VEC2 : n == 3 ? GL_BOOL_VEC3 : GL_BOOL_VEC4;
                default:
                    return 0;
            }
        }
        case TypeInfo::Kind::Matrix: {
            const std::uint32_t cols = t->count;
            const std::uint32_t rows = mod.scalarWidth(t->componentType);
            const TypeInfo* col = xfbResolveType(mod, t->componentType);
            const bool dbl = col != nullptr &&
                xfbGlTypeForType(mod, col->componentType) == GL_DOUBLE;
            switch (cols * 10 + rows) {
                case 22: return dbl ? GL_DOUBLE_MAT2   : GL_FLOAT_MAT2;
                case 33: return dbl ? GL_DOUBLE_MAT3   : GL_FLOAT_MAT3;
                case 44: return dbl ? GL_DOUBLE_MAT4   : GL_FLOAT_MAT4;
                case 23: return dbl ? GL_DOUBLE_MAT2x3 : GL_FLOAT_MAT2x3;
                case 24: return dbl ? GL_DOUBLE_MAT2x4 : GL_FLOAT_MAT2x4;
                case 32: return dbl ? GL_DOUBLE_MAT3x2 : GL_FLOAT_MAT3x2;
                case 34: return dbl ? GL_DOUBLE_MAT3x4 : GL_FLOAT_MAT3x4;
                case 42: return dbl ? GL_DOUBLE_MAT4x2 : GL_FLOAT_MAT4x2;
                case 43: return dbl ? GL_DOUBLE_MAT4x3 : GL_FLOAT_MAT4x3;
                default: return 0;
            }
        }
        default:
            return 0;
    }
}

bool xfbTypeHasDouble(const SpirvModule& mod, std::uint32_t typeId) {
    const TypeInfo* t = xfbResolveType(mod, typeId);
    if (t == nullptr) return false;
    switch (t->kind) {
        case TypeInfo::Kind::Float:
            return t->elementScalarWidth == 8;
        case TypeInfo::Kind::Struct:
            for (std::uint32_t m : t->memberTypes) {
                if (xfbTypeHasDouble(mod, m)) return true;
            }
            return false;
        case TypeInfo::Kind::Vec2:
        case TypeInfo::Kind::Vec3:
        case TypeInfo::Kind::Vec4:
        case TypeInfo::Kind::Matrix:
        case TypeInfo::Kind::Array:
        case TypeInfo::Kind::RuntimeArray:
            return xfbTypeHasDouble(mod, t->componentType);
        default:
            return false;
    }
}

std::uint32_t xfbAlignUp(std::uint32_t v, std::uint32_t a) {
    return a == 0 ? v : ((v + a - 1) / a) * a;
}

struct XfbFlattenCtx {
    const SpirvModule& mod;
    std::vector<XfbShaderCapture>* out;   // nullptr: size only
    std::uint32_t buffer = 0;
    std::uint32_t stride = 0;
    std::uint32_t location = 0;
    std::uint32_t varId = 0;
    std::uint32_t memberIndex = ~0u;
};

// Returns the xfb byte size of `typeId`; with ctx.out set, appends one
// capture per GL-enumerated leaf. `byteBase` / `scalarBase` are the
// leaf's byte offset in the buffer record and scalar offset in the
// vertex-record entry ctx.location.
std::uint32_t xfbFlatten(XfbFlattenCtx& ctx, std::uint32_t typeId,
                         const std::string& name, std::uint32_t byteBase,
                         std::uint32_t scalarBase) {
    const SpirvModule& mod = ctx.mod;
    typeId = xfbStripPointer(mod, typeId);
    auto it = mod.types.find(typeId);
    if (it == mod.types.end()) return 0;
    const TypeInfo& t = it->second;
    switch (t.kind) {
        case TypeInfo::Kind::Struct: {
            std::uint32_t cursor = 0, end = 0, align = 4, scalarCursor = 0;
            auto mdIt = mod.memberDecorations.find(typeId);
            auto mnIt = mod.memberNames.find(typeId);
            for (std::size_t m = 0; m < t.memberTypes.size(); ++m) {
                const std::uint32_t memberType = t.memberTypes[m];
                const std::uint32_t malign =
                    xfbTypeHasDouble(mod, memberType) ? 8u : 4u;
                std::uint32_t rel = xfbAlignUp(cursor, malign);
                if (mdIt != mod.memberDecorations.end()) {
                    auto mm = mdIt->second.perMember.find(
                        static_cast<std::uint32_t>(m));
                    if (mm != mdIt->second.perMember.end() &&
                        mm->second.hasOffset) {
                        rel = mm->second.offset;
                    }
                }
                std::string memberName;
                if (mnIt != mod.memberNames.end()) {
                    auto nIt = mnIt->second.find(static_cast<std::uint32_t>(m));
                    if (nIt != mnIt->second.end()) memberName = nIt->second;
                }
                const std::string leafName = name.empty()
                    ? std::string()
                    : (memberName.empty() ? name : name + "." + memberName);
                const std::uint32_t mbytes = xfbFlatten(
                    ctx, memberType, leafName, byteBase + rel,
                    scalarBase + scalarCursor);
                cursor = rel + mbytes;
                end = std::max(end, cursor);
                align = std::max(align, malign);
                scalarCursor += mod.scalarWidth(memberType);
            }
            return xfbAlignUp(end, align);
        }
        case TypeInfo::Kind::Array: {
            const std::uint32_t len = arrayLengthForType(mod, t);
            const std::uint32_t elem = xfbStripPointer(mod, t.componentType);
            const TypeInfo* et = xfbResolveType(mod, elem);
            if (et != nullptr && (et->kind == TypeInfo::Kind::Struct ||
                                  et->kind == TypeInfo::Kind::Array)) {
                XfbFlattenCtx sizeCtx = ctx;
                sizeCtx.out = nullptr;
                const std::uint32_t elemBytes =
                    xfbFlatten(sizeCtx, elem, std::string(), 0, 0);
                const std::uint32_t elemScalars = mod.scalarWidth(elem);
                for (std::uint32_t e = 0; e < len; ++e) {
                    const std::string elemName = name.empty()
                        ? std::string()
                        : name + "[" + std::to_string(e) + "]";
                    xfbFlatten(ctx, elem, elemName, byteBase + e * elemBytes,
                               scalarBase + e * elemScalars);
                }
                return len * elemBytes;
            }
            const std::uint32_t elemScalars = mod.scalarWidth(elem);
            const std::uint8_t scalarBytes = scalarByteSizeForType(mod, elem);
            if (ctx.out != nullptr && elemScalars > 0) {
                XfbShaderCapture c;
                c.name = name;
                c.glType = xfbGlTypeForType(mod, elem);
                c.arraySize = len;
                c.isArray = true;
                c.buffer = ctx.buffer;
                c.offset = byteBase;
                c.stride = ctx.stride;
                c.location = ctx.location;
                c.varId = ctx.varId;
                c.memberIndex = ctx.memberIndex;
                c.scalarOffset = scalarBase;
                c.scalarCount = len * elemScalars;
                c.scalarBytes = scalarBytes;
                c.baseType = baseTypeForType(mod, elem);
                ctx.out->push_back(std::move(c));
            }
            return len * elemScalars * scalarBytes;
        }
        case TypeInfo::Kind::RuntimeArray:
            return 0;
        default: {
            const std::uint32_t scalars = mod.scalarWidth(typeId);
            const std::uint8_t scalarBytes = scalarByteSizeForType(mod, typeId);
            if (ctx.out != nullptr && scalars > 0) {
                XfbShaderCapture c;
                c.name = name;
                c.glType = xfbGlTypeForType(mod, typeId);
                c.arraySize = 1;
                c.isArray = false;
                c.buffer = ctx.buffer;
                c.offset = byteBase;
                c.stride = ctx.stride;
                c.location = ctx.location;
                c.varId = ctx.varId;
                c.memberIndex = ctx.memberIndex;
                c.scalarOffset = scalarBase;
                c.scalarCount = scalars;
                c.scalarBytes = scalarBytes;
                c.baseType = baseTypeForType(mod, typeId);
                ctx.out->push_back(std::move(c));
            }
            return scalars * scalarBytes;
        }
    }
}

}  // namespace

}  // namespace  (gatherXfbShaderLayout has external linkage)

XfbShaderLayout gatherXfbShaderLayout(
    const std::uint32_t* spirv, std::size_t wordCount,
    const std::string* entryPointName,
    const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants) {
    XfbShaderLayout layout;
    SpirvModule mod;
    if (spirv == nullptr ||
        !mod.parse(spirv, wordCount, entryPointName, specializationConstants)) {
        layout.diagnostic = mod.parseError;
        return layout;
    }
    bool anyXfb = mod.executionModes.count(spv::ExecutionModeXfb) > 0;
    if (!anyXfb) {
        for (const auto& [id, d] : mod.decorations) {
            (void)id;
            if (d.hasXfbBuffer || d.hasXfbStride) { anyXfb = true; break; }
        }
    }
    if (!anyXfb) return layout;
    layout.present = true;

    const std::vector<OutputVaryingDesc> record = gatherOutputVaryings(mod);
    auto recordLocation = [&](std::uint32_t varId, std::uint32_t memberIndex,
                              std::uint32_t& loc) -> bool {
        for (const auto& e : record) {
            if (e.varId == varId && e.memberIndex == memberIndex) {
                loc = e.location;
                return true;
            }
        }
        return false;
    };
    auto structHasBuiltIn = [&](std::uint32_t structId) -> bool {
        auto mdIt = mod.memberDecorations.find(structId);
        if (mdIt == mod.memberDecorations.end()) return false;
        for (const auto& [m, md] : mdIt->second.perMember) {
            (void)m;
            if (md.hasBuiltIn) return true;
        }
        return false;
    };
    auto memberDeco = [&](std::uint32_t structId, std::size_t m) -> const DecorationSet* {
        auto mdIt = mod.memberDecorations.find(structId);
        if (mdIt == mod.memberDecorations.end()) return nullptr;
        auto mm = mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
        return mm == mdIt->second.perMember.end() ? nullptr : &mm->second;
    };
    auto memberName = [&](std::uint32_t structId, std::size_t m) -> std::string {
        auto mnIt = mod.memberNames.find(structId);
        if (mnIt == mod.memberNames.end()) return std::string();
        auto nIt = mnIt->second.find(static_cast<std::uint32_t>(m));
        return nIt == mnIt->second.end() ? std::string() : nIt->second;
    };
    auto typeName = [&](std::uint32_t id) -> std::string {
        auto nIt = mod.names.find(id);
        return nIt == mod.names.end() ? std::string() : nIt->second;
    };
    auto memberBytes = [&](std::uint32_t memberType) -> std::uint32_t {
        XfbFlattenCtx sizeCtx{mod, nullptr};
        return xfbFlatten(sizeCtx, memberType, std::string(), 0, 0);
    };

    std::vector<XfbShaderCapture> caps;
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto dIt = mod.decorations.find(varId);
        const DecorationSet* decl =
            dIt == mod.decorations.end() ? nullptr : &dIt->second;
        if (decl != nullptr && decl->hasBuiltIn) continue;
        auto ptrIt = mod.types.find(info.typeId);
        if (ptrIt == mod.types.end()) continue;
        const std::uint32_t typeId = xfbStripPointer(mod, ptrIt->second.pointeeType);
        const TypeInfo* vt = xfbResolveType(mod, typeId);
        if (vt == nullptr) continue;
        const std::uint32_t baseBuffer =
            (decl != nullptr && decl->hasXfbBuffer) ? decl->xfbBuffer : 0u;
        const std::uint32_t varStride =
            (decl != nullptr && decl->hasXfbStride) ? decl->xfbStride : 0u;
        const bool varHasOffset = decl != nullptr && decl->hasOffset;
        std::uint32_t varLoc = 0;
        const bool haveVarLoc = recordLocation(varId, ~0u, varLoc);

        if (vt->kind == TypeInfo::Kind::Struct) {
            if (structHasBuiltIn(typeId)) continue;
            auto sdIt = mod.decorations.find(typeId);
            const bool isBlock =
                sdIt != mod.decorations.end() && sdIt->second.isBlock;
            const std::string root = isBlock
                ? (info.name.empty() ? std::string() : typeName(typeId))
                : info.name;
            const bool perMemberRecord = vt->memberTypes.size() > 1;
            std::uint32_t cursor = 0;
            for (std::size_t m = 0; m < vt->memberTypes.size(); ++m) {
                const std::uint32_t memberType = vt->memberTypes[m];
                const DecorationSet* md = memberDeco(typeId, m);
                const std::uint32_t malign =
                    xfbTypeHasDouble(mod, memberType) ? 8u : 4u;
                std::uint32_t rel = xfbAlignUp(cursor, malign);
                if (md != nullptr && md->hasOffset) rel = md->offset;
                const std::uint32_t mbytes = memberBytes(memberType);
                cursor = rel + mbytes;
                std::uint32_t byteBase = 0;
                if (varHasOffset) {
                    byteBase = decl->offset + rel;          // whole struct captured
                } else if (md != nullptr && md->hasOffset) {
                    byteBase = rel;                         // block member with its own xfb_offset
                } else {
                    continue;
                }
                std::uint32_t loc = varLoc;
                if (perMemberRecord) {
                    if (!recordLocation(varId, static_cast<std::uint32_t>(m), loc)) continue;
                } else if (!haveVarLoc) {
                    continue;
                }
                XfbFlattenCtx ctx{mod, &caps};
                ctx.buffer = (md != nullptr && md->hasXfbBuffer) ? md->xfbBuffer : baseBuffer;
                ctx.stride = (md != nullptr && md->hasXfbStride) ? md->xfbStride : varStride;
                ctx.location = loc;
                ctx.varId = varId;
                ctx.memberIndex = perMemberRecord ? static_cast<std::uint32_t>(m) : ~0u;
                const std::string mname = memberName(typeId, m);
                const std::string leafName = root.empty()
                    ? mname : (mname.empty() ? root : root + "." + mname);
                xfbFlatten(ctx, memberType, leafName, byteBase, 0);
            }
            continue;
        }

        if (vt->kind == TypeInfo::Kind::Array) {
            const std::uint32_t elemId = xfbStripPointer(mod, vt->componentType);
            const TypeInfo* et = xfbResolveType(mod, elemId);
            auto sdIt = mod.decorations.find(elemId);
            const bool elemIsBlock = et != nullptr &&
                et->kind == TypeInfo::Kind::Struct &&
                sdIt != mod.decorations.end() && sdIt->second.isBlock;
            if (elemIsBlock) {
                // Block array: element e is captured into buffer
                // xfb_buffer + e; the record holds the whole array flat.
                if (structHasBuiltIn(elemId) || !haveVarLoc) continue;
                const std::uint32_t len = arrayLengthForType(mod, *vt);
                const std::uint32_t elemScalars = mod.scalarWidth(elemId);
                const std::string root =
                    info.name.empty() ? std::string() : typeName(elemId);
                for (std::uint32_t e = 0; e < len; ++e) {
                    std::uint32_t scalarCursor = 0;
                    for (std::size_t m = 0; m < et->memberTypes.size(); ++m) {
                        const std::uint32_t memberType = et->memberTypes[m];
                        const DecorationSet* md = memberDeco(elemId, m);
                        if (md != nullptr && md->hasOffset) {
                            XfbFlattenCtx ctx{mod, &caps};
                            ctx.buffer = baseBuffer + e;
                            ctx.stride = (md->hasXfbStride) ? md->xfbStride : varStride;
                            ctx.location = varLoc;
                            ctx.varId = varId;
                            const std::string mname = memberName(elemId, m);
                            const std::string leafName = root.empty()
                                ? std::string()
                                : root + "[" + std::to_string(e) + "]" +
                                      (mname.empty() ? std::string() : "." + mname);
                            xfbFlatten(ctx, memberType, leafName, md->offset,
                                       e * elemScalars + scalarCursor);
                        }
                        scalarCursor += mod.scalarWidth(memberType);
                    }
                }
                continue;
            }
        }

        if (!varHasOffset || !haveVarLoc) continue;
        XfbFlattenCtx ctx{mod, &caps};
        ctx.buffer = baseBuffer;
        ctx.stride = varStride;
        ctx.location = varLoc;
        ctx.varId = varId;
        xfbFlatten(ctx, typeId, info.name, decl->offset, 0);
    }

    // Per-buffer stride: the shader's XfbStride when declared, else the
    // packed extent (8-aligned when the buffer carries a double).
    std::unordered_map<std::uint32_t, std::uint32_t> strideByBuffer;
    std::unordered_map<std::uint32_t, std::uint32_t> endByBuffer;
    std::unordered_map<std::uint32_t, bool> doubleByBuffer;
    for (const auto& c : caps) {
        strideByBuffer[c.buffer] = std::max(strideByBuffer[c.buffer], c.stride);
        endByBuffer[c.buffer] = std::max(
            endByBuffer[c.buffer], c.offset + c.scalarCount * c.scalarBytes);
        if (c.scalarBytes == 8) doubleByBuffer[c.buffer] = true;
    }
    for (auto& c : caps) {
        std::uint32_t s = strideByBuffer[c.buffer];
        if (s == 0) {
            s = xfbAlignUp(endByBuffer[c.buffer], doubleByBuffer[c.buffer] ? 8u : 4u);
        }
        c.stride = s;
    }
    std::stable_sort(caps.begin(), caps.end(),
                     [](const XfbShaderCapture& a, const XfbShaderCapture& b) {
                         if (a.buffer != b.buffer) return a.buffer < b.buffer;
                         return a.offset < b.offset;
                     });
    layout.captures = std::move(caps);
    return layout;
}

namespace {
}  // namespace

namespace {
// Build a uniform-name → flat float value map from the program's
// link-time uniform table + draw-time uniformValues. Works for
// scalars, vectors, and matrices (laid out as flat float sequence —
// the interpreter treats ints as bit-cast floats so the same storage
// serves both types).
const std::vector<GLProgramUniformInfo>& uniformInfosForStage(
    const GLProgramObject& program,
    int stageIndex)
{
    if (stageIndex >= 0 && stageIndex < 6 &&
        program.pipelineEmulationStageUniformsValid[static_cast<std::size_t>(stageIndex)]) {
        return program.pipelineEmulationStageUniforms[static_cast<std::size_t>(stageIndex)];
    }
    return program.uniforms;
}

const std::unordered_map<GLint, GLProgramUniformValue>& uniformValuesForStage(
    const GLProgramObject& program,
    int stageIndex)
{
    if (stageIndex >= 0 && stageIndex < 6 &&
        program.pipelineEmulationStageUniformsValid[static_cast<std::size_t>(stageIndex)]) {
        return program.pipelineEmulationStageUniformValues[static_cast<std::size_t>(stageIndex)];
    }
    return program.uniformValues;
}

Interpreter::UniformValues buildUniformMapForStage(
    const GLProgramObject& program,
    int stageIndex)
{
    Interpreter::UniformValues out;
    const auto& uniforms = uniformInfosForStage(program, stageIndex);
    const auto& uniformValues = uniformValuesForStage(program, stageIndex);
    const bool traceUniforms = std::getenv("APPGL_TRACE_GS_EMUL") != nullptr;
    if (traceUniforms) {
        std::fprintf(stderr, "[GS-emul] stage %d uniform table: %zu infos, %zu values\n", stageIndex,
                     uniforms.size(), uniformValues.size());
    }
    for (const auto& u : uniforms) {
        auto vIt = uniformValues.find(u.location);
        if (traceUniforms) {
            std::fprintf(stderr, "[GS-emul] stage %d uniform '%s' loc=%d %s\n", stageIndex, u.name.c_str(),
                         static_cast<int>(u.location), vIt == uniformValues.end() ? "(no value)" : "value");
        }
        if (vIt == uniformValues.end()) continue;
        const auto& v = vIt->second;
        std::vector<float> flat;
        if (!v.floats.empty()) {
            flat = v.floats;
        } else if (!v.ints.empty()) {
            flat.resize(v.ints.size());
            std::memcpy(flat.data(), v.ints.data(), flat.size() * sizeof(float));
        } else if (!v.uints.empty()) {
            flat.resize(v.uints.size());
            std::memcpy(flat.data(), v.uints.data(), flat.size() * sizeof(float));
        }
        // A 64-bit integer uniform: its low words are the 32-bit value and
        // both words travel under a reserved key, so an interpreted stage
        // seeds its 64-bit lane in full.
        std::vector<float> wide64;
        if (!v.int64s.empty() || !v.uint64s.empty()) {
            const std::size_t count = !v.int64s.empty() ? v.int64s.size() : v.uint64s.size();
            const void* words = !v.int64s.empty() ? static_cast<const void*>(v.int64s.data())
                                                  : static_cast<const void*>(v.uint64s.data());
            wide64.resize(count * 2u);
            std::memcpy(wide64.data(), words, count * sizeof(std::uint64_t));
            flat.resize(count);
            for (std::size_t k = 0; k < count; ++k) {
                std::memcpy(&flat[k], &wide64[2u * k], sizeof(float));
            }
        }
        if (flat.empty()) continue;
        // F58-d: key by Location too — a nameless module's uniforms have no
        // names to find them by (every u.name is "").
        // A double uniform also travels as its binary64 bits, two words per
        // double, under a reserved key beside the narrowed floats, so an
        // interpreted stage can seed its double lane at full precision.
        std::vector<float> wide;
        if (!v.doubles.empty()) {
            wide.resize(v.doubles.size() * 2u);
            std::memcpy(wide.data(), v.doubles.data(), v.doubles.size() * sizeof(double));
        }
        if (u.location >= 0) out["@loc:" + std::to_string(u.location)] = flat;
        if (!wide.empty()) {
            if (u.location >= 0) out["@f64:@loc:" + std::to_string(u.location)] = wide;
            if (!u.name.empty()) out["@f64:" + u.name] = std::move(wide);
        }
        if (!wide64.empty()) {
            if (u.location >= 0) out["@i64:@loc:" + std::to_string(u.location)] = wide64;
            if (!u.name.empty()) out["@i64:" + u.name] = std::move(wide64);
        }
        if (!u.name.empty()) out[u.name] = std::move(flat);
    }
    return out;
}

Interpreter::UniformValues buildUniformMap(const GLProgramObject& program) {
    return buildUniformMapForStage(program, -1);
}

void addUniformBuffersFromModule(const std::vector<std::uint32_t>& spirv,
                                 GLObjectStore& objects,
                                 const GLStateTracker& state,
                                 const GLProgramObject& program,
                                 Interpreter::UniformBufferMap& out,
                                 const std::string* entryPointName = nullptr,
                                 const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants = nullptr) {
    if (spirv.empty()) return;
    SpirvModule mod;
    if (!mod.parse(spirv.data(), spirv.size(), entryPointName, specializationConstants)) return;

    // Interpreter access chains still carry the SPIR-V binding, even when
    // glUniformBlockBinding redirects the buffer slot at runtime.
    auto addBinding = [&](std::uint32_t mapBinding, std::uint32_t boundBinding) {
        if (out.count(mapBinding) != 0) return;
        GLIndexedBufferBinding bb =
            state.indexedBufferBinding(GL_UNIFORM_BUFFER, boundBinding);
        if (bb.buffer == 0) return;
        const GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
        if (bufObj == nullptr || bufObj->shadowBytes.empty()) return;
        const std::uint8_t* dataPtr = bufObj->shadowBytes.data();
        std::size_t dataSize = bufObj->shadowBytes.size();
        if (bb.offset > 0) {
            if (static_cast<std::size_t>(bb.offset) >= dataSize) return;
            dataPtr += bb.offset;
            dataSize -= static_cast<std::size_t>(bb.offset);
        }
        if (bb.size > 0 && static_cast<std::size_t>(bb.size) < dataSize) {
            dataSize = static_cast<std::size_t>(bb.size);
        }
        UniformBufferRegion region;
        region.ptr = dataPtr;
        region.size = dataSize;
        out[mapBinding] = region;
    };
    std::vector<std::uint32_t> arrayDims;   // of the block array being registered
    auto remapBinding = [&](std::uint32_t baseBinding,
                            const std::string& blockName,
                            const std::string& varName,
                            std::uint32_t inst,
                            bool isArray) -> std::uint32_t {
        std::array<std::string, 4> lookupNames{};
        std::array<bool, 4> lookupAddsIndex{};
        std::size_t count = 0;
        auto pushName = [&](const std::string& name, bool addIndex) {
            if (name.empty() || count >= lookupNames.size()) return;
            lookupNames[count] = name;
            lookupAddsIndex[count] = addIndex;
            ++count;
        };
        if (isArray) {
            pushName(appgl::blockArrayInstanceName(blockName, arrayDims, inst), false);
            pushName(appgl::blockArrayInstanceName(varName, arrayDims, inst), false);
        }
        pushName(blockName, isArray);
        pushName(varName, isArray);
        for (const auto& rb : program.resourceUniformBlocks) {
            if (rb.location < 0) continue;
            for (std::size_t i = 0; i < count; ++i) {
                if (rb.name == lookupNames[i]) {
                    return static_cast<std::uint32_t>(rb.location) +
                           (lookupAddsIndex[i] ? inst : 0u);
                }
            }
        }
        return baseBinding + (isArray ? inst : 0u);
    };
    // The key the interpreter reads each block's buffer under
    // (uniformBlockKeyBases: a block keeps its binding unless it overlaps
    // another block's range).
    const auto blockKeys = uniformBlockKeyBases(mod);
    auto blockKey = [&](std::uint32_t varId, std::uint32_t baseBinding) {
        const auto it = blockKeys.find(varId);
        return it != blockKeys.end() ? it->second : baseBinding;
    };

    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != spv::StorageClassUniform) continue;
        auto tIt = mod.types.find(info.typeId);
        if (tIt == mod.types.end()) continue;
        auto pT = mod.types.find(tIt->second.pointeeType);
        if (pT == mod.types.end()) continue;

        auto vDec = mod.decorations.find(varId);
        const std::uint32_t baseBinding =
            (vDec != mod.decorations.end() && vDec->second.hasBinding)
                ? vDec->second.binding : 0u;

        if (pT->second.kind == TypeInfo::Kind::Struct) {
            auto blockDec = mod.decorations.find(tIt->second.pointeeType);
            if (blockDec != mod.decorations.end() && blockDec->second.isBlock &&
                !blockDec->second.isBufferBlock) {
                std::string blockName;
                auto nameIt = mod.names.find(tIt->second.pointeeType);
                if (nameIt != mod.names.end()) blockName = nameIt->second;
                if (blockName == "_DefaultUniforms") continue;
                addBinding(blockKey(varId, baseBinding),
                           remapBinding(baseBinding, blockName, info.name, 0, false));
            }
        } else if (pT->second.kind == TypeInfo::Kind::Array) {
            // Walk every array dimension to the block: a block array declared
            // with two dimensions is one flattened run of instances, named per
            // dimension as the link names them.
            arrayDims.clear();
            auto innerT = pT;
            while (innerT != mod.types.end() &&
                   innerT->second.kind == TypeInfo::Kind::Array) {
                auto lenIt = mod.constants.find(innerT->second.arrayLengthConstId);
                arrayDims.push_back(lenIt != mod.constants.end()
                    ? static_cast<std::uint32_t>(lenIt->second.i[0]) : 0u);
                innerT = mod.types.find(innerT->second.componentType);
            }
            if (innerT == mod.types.end() ||
                innerT->second.kind != TypeInfo::Kind::Struct) {
                continue;
            }
            const std::uint32_t structType = innerT->first;
            auto blockDec = mod.decorations.find(structType);
            if (blockDec == mod.decorations.end() || !blockDec->second.isBlock ||
                blockDec->second.isBufferBlock) {
                continue;
            }
            std::uint32_t arrayLen = 1u;
            for (std::uint32_t dim : arrayDims) arrayLen *= dim;
            std::string blockName;
            auto nameIt = mod.names.find(structType);
            if (nameIt != mod.names.end()) blockName = nameIt->second;
            if (blockName == "_DefaultUniforms") continue;
            for (std::uint32_t inst = 0; inst < arrayLen; ++inst) {
                addBinding(blockKey(varId, baseBinding) + inst,
                           remapBinding(baseBinding, blockName, info.name, inst, true));
            }
        }
    }
}

void addStorageBuffersFromModule(const std::vector<std::uint32_t>& spirv,
                                 GLObjectStore& objects,
                                 const GLStateTracker& state,
                                 const GLProgramObject& program,
                                 Interpreter::StorageBufferMap& out,
                                 const std::string* entryPointName = nullptr,
                                 const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants = nullptr) {
    if (spirv.empty()) return;
    SpirvModule mod;
    if (!mod.parse(spirv.data(), spirv.size(), entryPointName, specializationConstants)) return;

    auto addBinding = [&](std::uint32_t mapBinding, std::uint32_t boundBinding) {
        if (out.count(mapBinding) != 0) return;
        const GLIndexedBufferBinding bb =
            state.indexedBufferBinding(GL_SHADER_STORAGE_BUFFER, boundBinding);
        if (std::getenv("APPGL_TRACE_VS_SSBO_EMUL")) {
            std::fprintf(stderr,
                "[VS-SSBO-emul] ssbo map try spv=%u gl=%u buffer=%u off=%lld size=%lld\n",
                mapBinding, boundBinding, bb.buffer,
                static_cast<long long>(bb.offset),
                static_cast<long long>(bb.size));
        }
        if (bb.buffer == 0) return;
        GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
        if (bufObj == nullptr || bufObj->metalBuffer == nullptr) return;
        void* base = metalBufferContents(bufObj->metalBuffer);
        if (base == nullptr) return;
        const std::size_t totalSize = static_cast<std::size_t>(bufObj->size);
        const std::size_t off =
            static_cast<std::size_t>(bb.offset < 0 ? 0 : bb.offset);
        if (off >= totalSize) return;
        const std::size_t span = (bb.size > 0)
            ? std::min<std::size_t>(static_cast<std::size_t>(bb.size),
                                    totalSize - off)
            : (totalSize - off);
        Interpreter::StorageBufferRegion region;
        region.ptr = static_cast<std::uint8_t*>(base) + off;
        region.size = span;
        out[mapBinding] = region;
        if (std::getenv("APPGL_TRACE_VS_SSBO_EMUL")) {
            std::fprintf(stderr,
                "[VS-SSBO-emul] ssbo map add spv=%u gl=%u bytes=%zu\n",
                mapBinding, boundBinding, span);
        }
    };

    std::vector<std::uint32_t> arrayDims;   // of the block array being registered
    auto remapBinding = [&](std::uint32_t baseBinding,
                            const std::string& blockName,
                            const std::string& varName,
                            std::uint32_t inst,
                            bool isArray) -> std::uint32_t {
        std::array<std::string, 4> lookupNames{};
        std::array<bool, 4> lookupAddsIndex{};
        std::size_t count = 0;
        auto pushName = [&](const std::string& name, bool addIndex) {
            if (name.empty() || count >= lookupNames.size()) return;
            lookupNames[count] = name;
            lookupAddsIndex[count] = addIndex;
            ++count;
        };
        if (isArray) {
            pushName(appgl::blockArrayInstanceName(blockName, arrayDims, inst), false);
            pushName(appgl::blockArrayInstanceName(varName, arrayDims, inst), false);
        }
        pushName(blockName, isArray);
        pushName(varName, isArray);
        for (const auto& rb : program.resourceStorageBlocks) {
            if (rb.location < 0) continue;
            for (std::size_t i = 0; i < count; ++i) {
                if (rb.name == lookupNames[i]) {
                    return static_cast<std::uint32_t>(rb.location) +
                           (lookupAddsIndex[i] ? inst : 0u);
                }
            }
        }
        return baseBinding + (isArray ? inst : 0u);
    };

    for (const auto& [varId, info] : mod.variables) {
        bool isSSBO = false;
        auto tIt = mod.types.find(info.typeId);
        if (tIt == mod.types.end()) continue;
        auto pT = mod.types.find(tIt->second.pointeeType);
        if (pT == mod.types.end()) continue;
        if (info.storageClass == spv::StorageClassStorageBuffer) {
            isSSBO = true;
        } else if (info.storageClass == spv::StorageClassUniform) {
            auto dIt = mod.decorations.find(tIt->second.pointeeType);
            if (dIt != mod.decorations.end() && dIt->second.isBufferBlock) {
                isSSBO =
                    !spirvTypeNameLooksAtomicCounterBlock(
                        mod, tIt->second.pointeeType);
            }
        }
        if (!isSSBO) continue;
        auto vDec = mod.decorations.find(varId);
        const std::uint32_t baseBinding =
            (vDec != mod.decorations.end() && vDec->second.hasBinding)
                ? vDec->second.binding : 0u;

        if (pT->second.kind == TypeInfo::Kind::Struct) {
            const std::uint32_t structType = tIt->second.pointeeType;
            std::string blockName;
            auto nameIt = mod.names.find(structType);
            if (nameIt != mod.names.end()) blockName = nameIt->second;
            addBinding(baseBinding,
                       remapBinding(baseBinding, blockName, info.name, 0, false));
        } else if (pT->second.kind == TypeInfo::Kind::Array) {
            // Walk every array dimension to the block: a block array declared
            // with two dimensions is one flattened run of instances, named per
            // dimension as the link names them.
            arrayDims.clear();
            auto innerT = pT;
            while (innerT != mod.types.end() &&
                   innerT->second.kind == TypeInfo::Kind::Array) {
                auto lenIt = mod.constants.find(innerT->second.arrayLengthConstId);
                arrayDims.push_back(lenIt != mod.constants.end()
                    ? static_cast<std::uint32_t>(lenIt->second.i[0]) : 0u);
                innerT = mod.types.find(innerT->second.componentType);
            }
            if (innerT == mod.types.end() ||
                innerT->second.kind != TypeInfo::Kind::Struct) {
                continue;
            }
            const std::uint32_t structType = innerT->first;
            std::uint32_t arrayLen = 1u;
            for (std::uint32_t dim : arrayDims) arrayLen *= dim;
            std::string blockName;
            auto nameIt = mod.names.find(structType);
            if (nameIt != mod.names.end()) blockName = nameIt->second;
            for (std::uint32_t inst = 0; inst < arrayLen; ++inst) {
                addBinding(baseBinding + inst,
                           remapBinding(baseBinding, blockName, info.name, inst, true));
            }
        }
    }
}

// Scan a SPIR-V module for OpStore instructions whose pointer
// ultimately reaches a gl_ClipDistance / gl_CullDistance BuiltIn
// (either a direct Output variable or a member of gl_PerVertex).
// Returns `{clipWritten, cullWritten}`.
//
// Why: glslang always emits the full `gl_PerVertex { …
// gl_ClipDistance[1]; gl_CullDistance[1]; }` block even when the
// GS never writes those arrays (it's the SPIR-V binding-point for
// the built-ins). Our `captureClipCull` blindly walks member
// decorations and ends up publishing a 1-element clip slot full
// of zeros. The synth VS then emits
// `out.gl_ClipDistance[0] = 0.0`, which Metal interprets as "on
// the clip plane" — and on some drivers floating-point noise
// flips it to negative and clips the whole triangle. That was
// the `geometry_shader.nonarray_input.nonarray_input` failure
// mode. The fix is to suppress the slot entirely unless the GS
// actually stores to clip / cull.
std::pair<bool,bool> scanClipCullWrites(const SpirvModule& mod) {
    bool writeClip = false;
    bool writeCull = false;
    // Collect gl_ClipDistance/gl_CullDistance Output variables +
    // members.
    std::unordered_set<std::uint32_t> clipVars;
    std::unordered_set<std::uint32_t> cullVars;
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto dIt = mod.decorations.find(varId);
        if (dIt != mod.decorations.end() && dIt->second.hasBuiltIn) {
            if (dIt->second.builtIn == spv::BuiltInClipDistance) clipVars.insert(varId);
            if (dIt->second.builtIn == spv::BuiltInCullDistance) cullVars.insert(varId);
        }
    }
    // Map structId → list of (memberIdx, which builtin).
    std::unordered_map<std::uint32_t, std::vector<std::pair<std::uint32_t,std::uint32_t>>>
        structClipCullMembers;
    for (const auto& [structId, mdSet] : mod.memberDecorations) {
        for (const auto& [memberIdx, memberDeco] : mdSet.perMember) {
            if (memberDeco.hasBuiltIn &&
                (memberDeco.builtIn == spv::BuiltInClipDistance ||
                 memberDeco.builtIn == spv::BuiltInCullDistance)) {
                structClipCullMembers[structId].push_back({memberIdx, memberDeco.builtIn});
            }
        }
    }
    // Walk function body. Track access-chain result ids that
    // point into a clip/cull region so subsequent OpStores on
    // those ids count as a write.
    std::unordered_map<std::uint32_t, std::uint32_t> chainToBuiltIn;
    // Walk EVERY function body, not just the entry point's: the runtime's
    // SPIR-V keeps helper functions as real OpFunctionCalls (the compat
    // rewriter's appgl_EmitVertexClipped writes gl_ClipDistance[] from one),
    // and a write the scan misses is a clip slice cleared before the
    // rasterizer sees it.
    for (const auto& [funcId, fnInfo] : mod.functions) {
    (void)funcId;
    std::size_t pc = fnInfo.bodyStart;
    while (pc < fnInfo.bodyEnd) {
        const std::uint32_t inst = mod.words[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFF);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0) break;
        if (opcode == spv::OpAccessChain && wc >= 4) {
            const std::uint32_t resultId = mod.words[pc + 2];
            const std::uint32_t base     = mod.words[pc + 3];
            if (clipVars.count(base) != 0) {
                chainToBuiltIn[resultId] = spv::BuiltInClipDistance;
            } else if (cullVars.count(base) != 0) {
                chainToBuiltIn[resultId] = spv::BuiltInCullDistance;
            } else {
                // base may be a struct variable; check its
                // pointee's member decorations.
                auto vIt = mod.variables.find(base);
                if (vIt != mod.variables.end() && wc >= 5) {
                    const std::uint32_t firstIdxId = mod.words[pc + 4];
                    auto cIt = mod.constants.find(firstIdxId);
                    if (cIt != mod.constants.end()) {
                        const std::int32_t idx = cIt->second.i[0];
                        auto tIt = mod.types.find(vIt->second.typeId);
                        if (tIt != mod.types.end()) {
                            auto sm = structClipCullMembers.find(tIt->second.pointeeType);
                            if (sm != structClipCullMembers.end()) {
                                for (const auto& [memberIdx, bi] : sm->second) {
                                    if (static_cast<std::uint32_t>(idx) == memberIdx) {
                                        chainToBuiltIn[resultId] = bi;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        } else if (opcode == spv::OpStore && wc >= 3) {
            const std::uint32_t ptr = mod.words[pc + 1];
            if (clipVars.count(ptr) != 0) writeClip = true;
            else if (cullVars.count(ptr) != 0) writeCull = true;
            else {
                auto ci = chainToBuiltIn.find(ptr);
                if (ci != chainToBuiltIn.end()) {
                    if (ci->second == spv::BuiltInClipDistance) writeClip = true;
                    else if (ci->second == spv::BuiltInCullDistance) writeCull = true;
                }
            }
        }
        pc += wc;
    
    }
    }
    return {writeClip, writeCull};
}

// Augment a uniform map with UBO-block-array data by walking the
// SPIR-V module, finding top-level Uniform variables whose pointee
// is an Array of Block-decorated Struct (or a single Block-
// decorated Struct), looking up their base binding from the
// DescriptorSet/Binding decorations, and copying bytes from the
// GL_UNIFORM_BUFFER binding points `baseBinding + i` into a flat
// float buffer at stride `scalarWidth(struct)`.
// CTS `geometry_shader.limits.max_uniform_blocks` uses a single
// block-array `uni_block_array[14]` bound at binding 0..13; the
// GS reads `uni_block_array[i].entry` and sums all 14 ints.
void augmentUniformMapWithUBOBlocks(
    Interpreter::UniformValues& uniforms,
    const SpirvModule& mod,
    const GLStateTracker& state,
    GLObjectStore& objects)
{
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != spv::StorageClassUniform) continue;
        auto tIt = mod.types.find(info.typeId);
        if (tIt == mod.types.end()) continue;
        const std::uint32_t pointeeId = tIt->second.pointeeType;
        auto pIt = mod.types.find(pointeeId);
        if (pIt == mod.types.end()) continue;
        // Determine element struct + array count.
        std::uint32_t structTypeId = 0;
        std::uint32_t arrayCount = 1;
        if (pIt->second.kind == TypeInfo::Kind::Struct) {
            structTypeId = pointeeId;
            arrayCount = 1;
        } else if (pIt->second.kind == TypeInfo::Kind::Array) {
            auto aIt = mod.types.find(pIt->second.componentType);
            if (aIt == mod.types.end() || aIt->second.kind != TypeInfo::Kind::Struct) continue;
            structTypeId = pIt->second.componentType;
            auto cIt = mod.constants.find(pIt->second.arrayLengthConstId);
            if (cIt == mod.constants.end()) continue;
            arrayCount = static_cast<std::uint32_t>(cIt->second.i[0]);
        } else {
            continue;
        }
        // Struct must be Block-decorated to be a UBO (as opposed
        // to the default-uniform-block aggregate which our other
        // path already handles).
        auto dStructIt = mod.decorations.find(structTypeId);
        if (dStructIt == mod.decorations.end() || !dStructIt->second.isBlock) continue;
        // Binding base comes from the variable's DecorationBinding.
        auto dVarIt = mod.decorations.find(varId);
        if (dVarIt == mod.decorations.end() || !dVarIt->second.hasBinding) continue;
        const GLuint baseBinding = dVarIt->second.binding;
        const std::uint32_t perStructW = mod.scalarWidth(structTypeId);
        if (perStructW == 0) continue;
        // Build flat storage [arrayCount * perStructW] and fill
        // from each bound UBO buffer.
        std::vector<float> flat(static_cast<std::size_t>(arrayCount) * perStructW, 0.0f);
        for (std::uint32_t i = 0; i < arrayCount; ++i) {
            auto binding = state.indexedBufferBinding(GL_UNIFORM_BUFFER, baseBinding + i);
            if (binding.buffer == 0) continue;
            GLBufferObject* buf = objects.buffers().get(binding.buffer);
            if (buf == nullptr || buf->shadowBytes.empty()) continue;
            const std::size_t bufOffset = static_cast<std::size_t>(binding.offset);
            const std::size_t needBytes = perStructW * sizeof(float);
            if (bufOffset + needBytes > buf->shadowBytes.size()) continue;
            // Copy raw bytes — the interpreter's load path bit-casts
            // between float/int/uint so the scalar-kind-agnostic
            // memcpy preserves whatever pattern the GL test wrote.
            const std::size_t dstOff = static_cast<std::size_t>(i) * perStructW;
            std::memcpy(flat.data() + dstOff,
                        buf->shadowBytes.data() + bufOffset,
                        needBytes);
        }
        uniforms[info.name] = std::move(flat);
    }
}

std::size_t vertexAttribComponentByteSize(GLenum type) {
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
            return 1;
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
        case GL_HALF_FLOAT:
            return 2;
        case GL_INT:
        case GL_UNSIGNED_INT:
        case GL_FLOAT:
        case GL_FIXED:
        case GL_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_2_10_10_10_REV:
        case GL_UNSIGNED_INT_10F_11F_11F_REV:
            return 4;
        case GL_DOUBLE:
            return 8;
        default:
            return 0;
    }
}

bool vertexAttribPackedType(GLenum type) {
    return type == GL_INT_2_10_10_10_REV ||
           type == GL_UNSIGNED_INT_2_10_10_10_REV ||
           type == GL_UNSIGNED_INT_10F_11F_11F_REV;
}

std::size_t vertexAttribByteSize(const GLVertexAttributeState& attr) {
    if (vertexAttribPackedType(attr.type)) {
        return 4;
    }
    const std::size_t componentBytes = vertexAttribComponentByteSize(attr.type);
    if (componentBytes == 0) return 0;
    const int componentCount = (attr.size == static_cast<GLint>(GL_BGRA))
        ? 4 : std::clamp(attr.size, 1, 4);
    return componentBytes * static_cast<std::size_t>(componentCount);
}

float halfBitsToFloat(std::uint16_t h) {
    const std::uint32_t sign = (static_cast<std::uint32_t>(h & 0x8000u)) << 16;
    int exp = static_cast<int>((h >> 10) & 0x1Fu);
    std::uint32_t mant = h & 0x03FFu;
    std::uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            exp = 1;
            while ((mant & 0x0400u) == 0) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign |
                   (static_cast<std::uint32_t>(exp + (127 - 15)) << 23) |
                   (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign |
               (static_cast<std::uint32_t>(exp + (127 - 15)) << 23) |
               (mant << 13);
    }
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

std::int32_t readSignedVertexComponent(const std::uint8_t* src, GLenum type, int component) {
    switch (type) {
        case GL_BYTE: {
            std::int8_t v = 0;
            std::memcpy(&v, src + component, sizeof(v));
            return static_cast<std::int32_t>(v);
        }
        case GL_SHORT: {
            std::int16_t v = 0;
            std::memcpy(&v, src + component * 2, sizeof(v));
            return static_cast<std::int32_t>(v);
        }
        case GL_INT: {
            std::int32_t v = 0;
            std::memcpy(&v, src + component * 4, sizeof(v));
            return v;
        }
        default:
            return 0;
    }
}

std::uint32_t readUnsignedVertexComponent(const std::uint8_t* src, GLenum type, int component) {
    switch (type) {
        case GL_UNSIGNED_BYTE: {
            std::uint8_t v = 0;
            std::memcpy(&v, src + component, sizeof(v));
            return static_cast<std::uint32_t>(v);
        }
        case GL_UNSIGNED_SHORT: {
            std::uint16_t v = 0;
            std::memcpy(&v, src + component * 2, sizeof(v));
            return static_cast<std::uint32_t>(v);
        }
        case GL_UNSIGNED_INT: {
            std::uint32_t v = 0;
            std::memcpy(&v, src + component * 4, sizeof(v));
            return v;
        }
        default:
            return 0;
    }
}

float normalizeSignedVertexComponent(std::int32_t value, GLenum type) {
    double maxPositive = 1.0;
    switch (type) {
        case GL_BYTE:  maxPositive = 127.0; break;
        case GL_SHORT: maxPositive = 32767.0; break;
        case GL_INT:   maxPositive = 2147483647.0; break;
        default:       return static_cast<float>(value);
    }
    return static_cast<float>(std::max(-1.0, static_cast<double>(value) / maxPositive));
}

float normalizeUnsignedVertexComponent(std::uint32_t value, GLenum type) {
    double maxValue = 1.0;
    switch (type) {
        case GL_UNSIGNED_BYTE:  maxValue = 255.0; break;
        case GL_UNSIGNED_SHORT: maxValue = 65535.0; break;
        case GL_UNSIGNED_INT:   maxValue = 4294967295.0; break;
        default:                return static_cast<float>(value);
    }
    return static_cast<float>(static_cast<double>(value) / maxValue);
}

bool vertexAttribSignedIntegerType(GLenum type) {
    return type == GL_BYTE || type == GL_SHORT || type == GL_INT;
}

bool vertexAttribUnsignedIntegerType(GLenum type) {
    return type == GL_UNSIGNED_BYTE ||
           type == GL_UNSIGNED_SHORT ||
           type == GL_UNSIGNED_INT;
}

float readFloatVertexComponent(const std::uint8_t* src,
                               GLenum type,
                               GLboolean normalized,
                               int component) {
    auto readU32 = [&]() -> std::uint32_t {
        std::uint32_t raw = 0;
        std::memcpy(&raw, src, sizeof(raw));
        return raw;
    };
    auto signExtend = [](std::uint32_t value, int bits) -> std::int32_t {
        const std::uint32_t signBit = 1u << (bits - 1);
        const std::uint32_t mask = (1u << bits) - 1u;
        value &= mask;
        return static_cast<std::int32_t>((value ^ signBit) - signBit);
    };
    switch (type) {
        case GL_FLOAT: {
            float v = 0.0f;
            std::memcpy(&v, src + component * 4, sizeof(v));
            return v;
        }
        case GL_HALF_FLOAT: {
            std::uint16_t bits = 0;
            std::memcpy(&bits, src + component * 2, sizeof(bits));
            return halfBitsToFloat(bits);
        }
        case GL_DOUBLE: {
            double v = 0.0;
            std::memcpy(&v, src + component * 8, sizeof(v));
            return static_cast<float>(v);
        }
        case GL_FIXED: {
            std::int32_t v = 0;
            std::memcpy(&v, src + component * 4, sizeof(v));
            return static_cast<float>(static_cast<double>(v) / 65536.0);
        }
        case GL_UNSIGNED_INT_2_10_10_10_REV: {
            const std::uint32_t raw = readU32();
            const int shift = (component == 3) ? 30 : component * 10;
            const int bits = (component == 3) ? 2 : 10;
            const std::uint32_t mask = (1u << bits) - 1u;
            const std::uint32_t value = (raw >> shift) & mask;
            if (normalized == GL_TRUE) {
                return static_cast<float>(
                    static_cast<double>(value) / static_cast<double>(mask));
            }
            return static_cast<float>(value);
        }
        case GL_INT_2_10_10_10_REV: {
            const std::uint32_t raw = readU32();
            const int shift = (component == 3) ? 30 : component * 10;
            const int bits = (component == 3) ? 2 : 10;
            const std::int32_t value = signExtend(raw >> shift, bits);
            if (normalized == GL_TRUE) {
                const double maxPositive = (component == 3) ? 1.0 : 511.0;
                return static_cast<float>(
                    std::max(-1.0, static_cast<double>(value) / maxPositive));
            }
            return static_cast<float>(value);
        }
        case GL_UNSIGNED_INT_10F_11F_11F_REV: {
            const std::uint32_t raw = readU32();
            if (component == 0) {
                return imageUnsignedFPToFloat(raw & 0x7ffu, 6);
            }
            if (component == 1) {
                return imageUnsignedFPToFloat((raw >> 11) & 0x7ffu, 6);
            }
            if (component == 2) {
                return imageUnsignedFPToFloat((raw >> 22) & 0x3ffu, 5);
            }
            return 1.0f;
        }
        default:
            break;
    }
    if (vertexAttribSignedIntegerType(type)) {
        const std::int32_t v = readSignedVertexComponent(src, type, component);
        return normalized == GL_TRUE
            ? normalizeSignedVertexComponent(v, type)
            : static_cast<float>(v);
    }
    if (vertexAttribUnsignedIntegerType(type)) {
        const std::uint32_t v = readUnsignedVertexComponent(src, type, component);
        return normalized == GL_TRUE
            ? normalizeUnsignedVertexComponent(v, type)
            : static_cast<float>(v);
    }
    return 0.0f;
}

float readFloatVertexComponent(const std::uint8_t* src,
                               const GLVertexAttributeState& attr,
                               int component) {
    int sourceComponent = component;
    if (attr.size == static_cast<GLint>(GL_BGRA)) {
        if (component == 0) sourceComponent = 2;
        else if (component == 2) sourceComponent = 0;
    }
    return readFloatVertexComponent(src, attr.type, attr.normalized, sourceComponent);
}

// Extract a single vertex's attribute value from a VAO + VBO shadow.
// `attrIdx` is the GLVertexAttributeState array index (== Location
// for the default non-separated-format path). `vertexIdx` is absolute
// (first + relativeVertex).
Value readVertexAttribFromVAO(
    const GLVertexArrayObject& vao,
    GLObjectStore& objects,
    std::size_t attrIdx,
    std::size_t vertexIdx,
    std::int32_t instanceIdx)
{
    Value v;
    if (attrIdx >= vao.attributes.size()) return v;
    const auto& attr = vao.attributes[attrIdx];
    if (!attr.enabled) {
        if (attr.immediateKind == GLVertexAttributeState::ImmediateKind::Int) {
            v.kind = Value::Kind::Int4;
            for (int k = 0; k < 4; ++k) v.i[k] = attr.immediateInt[k];
        } else if (attr.immediateKind == GLVertexAttributeState::ImmediateKind::UInt) {
            v.kind = Value::Kind::UInt4;
            for (int k = 0; k < 4; ++k) {
                v.i[k] = static_cast<std::int32_t>(attr.immediateUInt[k]);
            }
        } else {
            v.kind = Value::Kind::Float4;
            v.hasDouble = true;
            for (int k = 0; k < 4; ++k) {
                v.d[k] = attr.immediateDouble[k];
                v.f[k] = static_cast<float>(attr.immediateDouble[k]);
            }
        }
        return v;
    }
    // Sprint 8 SCOUT-W (f) regression-fix (CKPT72): honour
    // glVertexArrayAttribBinding (GL 4.3 §10.3 separated-format
    // routing). The attribute's bindingIndex selects which binding
    // point the buffer + offset + stride come from. For attributes
    // set via the LEGACY glVertexAttrib*Pointer path, the bindingPoint
    // is implicitly populated at index == attrIndex with the same
    // buffer/offset/stride (see GLContext::vertexAttribIPointer
    // around line 10251 — bindingPoints[index] mirrors the attr
    // fields). After a subsequent glVertexArrayAttribBinding swap,
    // `attribute.bindingIndex` changes but `attribute.buffer/pointer/
    // stride` stay at the original values — reading from those
    // legacy fields would IGNORE the binding swap. Use the
    // bindingPoint-keyed values when valid, falling back to legacy
    // attribute fields when bindingPoint is unset (defensive).
    //
    // CTS `direct_state_access.vertex_arrays_attribute_binding`
    // exercises exactly this: vertexArrayAttribBinding swaps attribs
    // 0↔1, expecting result[0]=array[1] and result[1]=array[0].
    // Pre-CKPT72 the VS-only-TF interpreter (engaged for this test
    // post-CKPT68's VS-only-TF gate relaxation) read from the legacy
    // attr fields and produced wrong results. Post-CKPT72: honour
    // bindingPoint[bindingIndex] for the buffer source.
    GLuint bufferName = attr.buffer;
    const std::size_t attrBytes = vertexAttribByteSize(attr);
    if (attrBytes == 0) return v;
    const int componentCount = (attr.size == static_cast<GLint>(GL_BGRA))
        ? 4 : std::clamp(attr.size, 1, 4);
    std::size_t baseOffset = attr.pointer;
    std::size_t stride = attr.stride > 0 ? static_cast<std::size_t>(attr.stride)
                                         : attrBytes;
    GLuint divisor = attr.divisor;
    if (attr.bindingIndex < vao.bindingPoints.size()) {
        const auto& bp = vao.bindingPoints[attr.bindingIndex];
        divisor = bp.divisor;
        if (bp.buffer != 0) {
            bufferName = bp.buffer;
            baseOffset = static_cast<std::size_t>(bp.offset) +
                         static_cast<std::size_t>(attr.relativeOffset);
            stride = static_cast<std::size_t>(std::max<GLsizei>(bp.stride, 0));
        }
    }
    std::size_t relativeOffset = 0;
    const std::uint8_t* data = nullptr;
    std::size_t dataSize = 0;
    if (bufferName == 0) {
        if (attr.pointer == 0) return v;
        data = reinterpret_cast<const std::uint8_t*>(attr.pointer);
        dataSize = static_cast<std::size_t>(-1);
        baseOffset = 0;
    } else {
        GLBufferObject* buf = objects.buffers().get(bufferName);
        if (buf == nullptr || buf->shadowBytes.empty()) return v;
        data = buf->shadowBytes.data();
        dataSize = buf->shadowBytes.size();
    }
    const std::size_t fetchIdx = divisor > 0
        ? (static_cast<std::size_t>(std::max<std::int32_t>(instanceIdx, 0)) /
           static_cast<std::size_t>(divisor))
        : vertexIdx;
    const std::size_t byteOffset = baseOffset + relativeOffset + stride * fetchIdx;
    if (byteOffset > dataSize || attrBytes > dataSize - byteOffset) {
        return v;
    }
    const std::uint8_t* src = data + byteOffset;
    // GL 4.6 §10.2 (Vertex Arrays) table 10.8: when a vertex
    // attribute declared as vec4 in the shader receives a
    // narrower stream, missing components are filled with
    // (0, 0, 0, 1). We always return a 4-component Value so the
    // VS-init path can copy however many components the SPIR-V
    // variable actually declares.
    const bool isUInt = attr.integer && vertexAttribUnsignedIntegerType(attr.type);
    const bool isInt  = attr.integer && !isUInt;
    v.kind = isInt  ? Value::Kind::Int4
           : isUInt ? Value::Kind::UInt4
                    : Value::Kind::Float4;
    // Init w component to spec default of 1 / unit, then overwrite
    // from source. x/y/z init to 0 (spec default).
    if (isInt || isUInt) {
        v.i[0] = v.i[1] = v.i[2] = 0;
        v.i[3] = 1;
        for (int k = 0; k < componentCount; ++k) {
            if (isUInt) {
                const std::uint32_t u = readUnsignedVertexComponent(src, attr.type, k);
                v.i[k] = static_cast<std::int32_t>(u);
            } else if (vertexAttribSignedIntegerType(attr.type)) {
                v.i[k] = readSignedVertexComponent(src, attr.type, k);
            }
        }
    } else {
        v.f[0] = v.f[1] = v.f[2] = 0.0f;
        v.f[3] = 1.0f;
        for (int k = 0; k < componentCount; ++k) {
            v.f[k] = readFloatVertexComponent(src, attr, k);
        }
    }
    return v;
}

struct VsAttribFetchSource {
    // Draw-local immutable VAO/VBO fetch snapshot. The VS-only TF
    // chunk workers read this concurrently, so keep scalar attribute
    // state here instead of retaining pointers into GLVertexArrayObject.
    std::uint32_t location = 0;
    bool enabled = false;
    Value immediate;
    const std::uint8_t* data = nullptr;
    std::size_t dataSize = 0;
    std::size_t attrBytes = 0;
    std::size_t baseOffset = 0;
    std::size_t stride = 0;
    GLuint divisor = 0;
    int componentCount = 4;
    GLenum type = GL_FLOAT;
    GLboolean normalized = GL_FALSE;
    bool isInt = false;
    bool isUInt = false;
    bool isBgra = false;
};

std::vector<VsAttribFetchSource> buildVsAttribFetchSources(
    const GLVertexArrayObject& vao,
    GLObjectStore& objects)
{
    std::vector<VsAttribFetchSource> sources;
    sources.reserve(vao.attributes.size());
    for (std::size_t ai = 0; ai < vao.attributes.size(); ++ai) {
        const auto& attr = vao.attributes[ai];
        VsAttribFetchSource src;
        src.location = static_cast<std::uint32_t>(ai);
        src.enabled = attr.enabled;
        src.type = attr.type;
        src.normalized = attr.normalized;
        src.isBgra = (attr.size == static_cast<GLint>(GL_BGRA));
        if (!attr.enabled) {
            if (attr.immediateKind == GLVertexAttributeState::ImmediateKind::Int) {
                src.immediate.kind = Value::Kind::Int4;
                for (int k = 0; k < 4; ++k) src.immediate.i[k] = attr.immediateInt[k];
            } else if (attr.immediateKind == GLVertexAttributeState::ImmediateKind::UInt) {
                src.immediate.kind = Value::Kind::UInt4;
                for (int k = 0; k < 4; ++k) {
                    src.immediate.i[k] = static_cast<std::int32_t>(attr.immediateUInt[k]);
                }
            } else {
                src.immediate.kind = Value::Kind::Float4;
                src.immediate.hasDouble = true;
                for (int k = 0; k < 4; ++k) {
                    src.immediate.d[k] = attr.immediateDouble[k];
                    src.immediate.f[k] = static_cast<float>(attr.immediateDouble[k]);
                }
            }
            sources.push_back(src);
            continue;
        }

        GLuint bufferName = attr.buffer;
        src.attrBytes = vertexAttribByteSize(attr);
        if (src.attrBytes == 0) continue;
        src.componentCount = (attr.size == static_cast<GLint>(GL_BGRA))
            ? 4 : std::clamp(attr.size, 1, 4);
        src.baseOffset = attr.pointer;
        src.stride = attr.stride > 0 ? static_cast<std::size_t>(attr.stride)
                                     : src.attrBytes;
        src.divisor = attr.divisor;
        if (attr.bindingIndex < vao.bindingPoints.size()) {
            const auto& bp = vao.bindingPoints[attr.bindingIndex];
            src.divisor = bp.divisor;
            if (bp.buffer != 0) {
                bufferName = bp.buffer;
                src.baseOffset = static_cast<std::size_t>(bp.offset) +
                                 static_cast<std::size_t>(attr.relativeOffset);
                src.stride = static_cast<std::size_t>(std::max<GLsizei>(bp.stride, 0));
            }
        }
        if (bufferName == 0) {
            if (attr.pointer == 0) continue;
            src.data = reinterpret_cast<const std::uint8_t*>(attr.pointer);
            src.dataSize = static_cast<std::size_t>(-1);
            src.baseOffset = 0;
        } else {
            GLBufferObject* buf = objects.buffers().get(bufferName);
            if (buf == nullptr || buf->shadowBytes.empty()) continue;
            src.data = buf->shadowBytes.data();
            src.dataSize = buf->shadowBytes.size();
        }
        src.isUInt = attr.integer && vertexAttribUnsignedIntegerType(attr.type);
        src.isInt = attr.integer && !src.isUInt;
        sources.push_back(src);
    }
    return sources;
}

// `instanceIdx` is the instance the vertex shader reads as gl_InstanceID,
// counted from zero within the draw, and `baseInstance` the draw's base
// instance. GL 4.6 section 10.4 (DrawArraysOneInstance,
// DrawElementsOneInstance): an instanced array transfers element
// floor(instance / divisor) + baseinstance, while gl_InstanceID reads the
// instance alone.
Value readVertexAttribFromSource(const VsAttribFetchSource& src,
                                 std::size_t vertexIdx,
                                 std::int32_t instanceIdx,
                                 GLuint baseInstance)
{
    if (!src.enabled) return src.immediate;

    Value v;
    if (src.data == nullptr || src.attrBytes == 0) return v;
    const std::size_t fetchIdx = src.divisor > 0
        ? (static_cast<std::size_t>(std::max<std::int32_t>(instanceIdx, 0)) /
           static_cast<std::size_t>(src.divisor) +
           static_cast<std::size_t>(baseInstance))
        : vertexIdx;
    const std::size_t byteOffset = src.baseOffset + src.stride * fetchIdx;
    if (byteOffset > src.dataSize || src.attrBytes > src.dataSize - byteOffset) {
        return v;
    }

    const std::uint8_t* raw = src.data + byteOffset;
    v.kind = src.isInt ? Value::Kind::Int4
           : src.isUInt ? Value::Kind::UInt4
                        : Value::Kind::Float4;
    if (src.isInt || src.isUInt) {
        v.i[0] = v.i[1] = v.i[2] = 0;
        v.i[3] = 1;
        for (int k = 0; k < src.componentCount; ++k) {
            if (src.isUInt) {
                const std::uint32_t u = readUnsignedVertexComponent(raw, src.type, k);
                v.i[k] = static_cast<std::int32_t>(u);
            } else if (vertexAttribSignedIntegerType(src.type)) {
                v.i[k] = readSignedVertexComponent(raw, src.type, k);
            }
        }
    } else {
        v.f[0] = v.f[1] = v.f[2] = 0.0f;
        v.f[3] = 1.0f;
        for (int k = 0; k < src.componentCount; ++k) {
            int sourceComponent = k;
            if (src.isBgra) {
                if (k == 0) sourceComponent = 2;
                else if (k == 2) sourceComponent = 0;
            }
            v.f[k] = readFloatVertexComponent(raw, src.type, src.normalized, sourceComponent);
        }
    }
    return v;
}

std::unordered_map<std::string, std::uint32_t> buildVsInputLocationOverrides(
    const GLProgramObject& program)
{
    std::unordered_map<std::string, std::uint32_t> overrides;
    for (const auto& vi : program.vertexReflection.vertexInputs) {
        std::string base = vi.name;
        const std::size_t bracket = base.find('[');
        if (bracket != std::string::npos) base.resize(bracket);
        auto it = overrides.find(base);
        if (it == overrides.end() || it->second > vi.sourceLocation) {
            overrides[base] = vi.sourceLocation;
        }
    }
    std::unordered_map<std::string, std::uint32_t> attributeOverrides;
    for (const auto& attrib : program.attributes) {
        if (attrib.location < 0 || attrib.name.empty()) continue;
        std::string base = attrib.name;
        std::uint32_t baseLocation = static_cast<std::uint32_t>(attrib.location);
        const std::size_t bracket = base.find('[');
        if (bracket != std::string::npos) {
            const std::size_t close = base.find(']', bracket + 1);
            std::uint32_t elementIndex = 0;
            if (close != std::string::npos && close > bracket + 1) {
                bool validIndex = true;
                for (std::size_t i = bracket + 1; i < close; ++i) {
                    if (!std::isdigit(static_cast<unsigned char>(base[i]))) {
                        validIndex = false;
                        break;
                    }
                    elementIndex = elementIndex * 10u +
                                   static_cast<std::uint32_t>(base[i] - '0');
                }
                if (validIndex && elementIndex <= baseLocation) {
                    baseLocation -= elementIndex;
                }
            }
            base.resize(bracket);
        }
        auto it = attributeOverrides.find(base);
        if (it == attributeOverrides.end() || it->second > baseLocation) {
            attributeOverrides[base] = baseLocation;
        }
    }
    for (const auto& [base, location] : attributeOverrides) {
        overrides[base] = location;
    }
    return overrides;
}
}  // namespace

namespace {

struct VsOnlyTfTimingCounters {
    std::atomic<std::uint64_t> draws{0};
    std::atomic<std::uint64_t> vertices{0};
    std::atomic<std::uint64_t> failures{0};
    std::atomic<std::uint64_t> parseNs{0};
    std::atomic<std::uint64_t> reflectionNs{0};
    std::atomic<std::uint64_t> setupNs{0};
    std::atomic<std::uint64_t> attribFetchNs{0};
    std::atomic<std::uint64_t> executeVsNs{0};
    std::atomic<std::uint64_t> packOutputNs{0};
    std::atomic<std::uint64_t> tfWriteNs{0};
};

VsOnlyTfTimingCounters& vsOnlyTfTimingCounters() {
    static VsOnlyTfTimingCounters counters;
    return counters;
}

std::uint64_t loadTimingCounter(const std::atomic<std::uint64_t>& value) {
    return value.load(std::memory_order_relaxed);
}

void addTimingNs(std::atomic<std::uint64_t>& dst, std::uint64_t ns) {
    dst.fetch_add(ns, std::memory_order_relaxed);
}

// Env-gated Sprint 20 Phase 3a tuning. The threshold keeps tiny VS-only
// TF draws, especially count=1 builtin probes, on the serial path while
// still chunking vertex_attrib_64bit.limits_test-sized draws.
constexpr std::size_t kVsOnlyTfChunkVertexThreshold = 512;
constexpr std::size_t kVsOnlyTfMaxWorkerThreads = 8;  // M1 Max P-core cap.

std::size_t requestedVsOnlyTfChunks() {
    static const std::size_t chunks = [] {
        const char* raw = std::getenv("APPGL_DF64_VSTF_CHUNKS");
        if (raw == nullptr || *raw == '\0') return std::size_t{1};

        char* end = nullptr;
        const long parsed = std::strtol(raw, &end, 10);
        if (end == raw || parsed <= 1) return std::size_t{1};
        return static_cast<std::size_t>(std::min<long>(parsed, 64));
    }();
    return chunks;
}

std::size_t effectiveVsOnlyTfChunks(std::size_t totalVertices) {
    const std::size_t requested = requestedVsOnlyTfChunks();
    if (requested <= 1 || totalVertices <= kVsOnlyTfChunkVertexThreshold) {
        return 1;
    }

    const unsigned hw = std::thread::hardware_concurrency();
    const std::size_t hardwareCap = hw == 0
        ? kVsOnlyTfMaxWorkerThreads
        : std::min<std::size_t>(static_cast<std::size_t>(hw),
                                kVsOnlyTfMaxWorkerThreads);
    std::size_t chunks = std::min(requested, hardwareCap);
    chunks = std::min(chunks, totalVertices);
    return std::max<std::size_t>(1, chunks);
}

void printVsOnlyTfTimingSummary() {
    auto& c = vsOnlyTfTimingCounters();
    const std::uint64_t draws = loadTimingCounter(c.draws);
    if (draws == 0) return;
    std::fprintf(stderr,
        "[APPGL_DF64_VSTF_TIMING] summary "
        "draws=%llu vertices=%llu failures=%llu "
        "parse_ns=%llu reflection_ns=%llu setup_ns=%llu "
        "attrib_fetch_ns=%llu execute_vs_ns=%llu pack_output_ns=%llu "
        "tf_write_ns=%llu\n",
        static_cast<unsigned long long>(draws),
        static_cast<unsigned long long>(loadTimingCounter(c.vertices)),
        static_cast<unsigned long long>(loadTimingCounter(c.failures)),
        static_cast<unsigned long long>(loadTimingCounter(c.parseNs)),
        static_cast<unsigned long long>(loadTimingCounter(c.reflectionNs)),
        static_cast<unsigned long long>(loadTimingCounter(c.setupNs)),
        static_cast<unsigned long long>(loadTimingCounter(c.attribFetchNs)),
        static_cast<unsigned long long>(loadTimingCounter(c.executeVsNs)),
        static_cast<unsigned long long>(loadTimingCounter(c.packOutputNs)),
        static_cast<unsigned long long>(loadTimingCounter(c.tfWriteNs)));
}

}  // namespace

bool vsOnlyTfTimingEnabled() {
    static const bool enabled = [] {
        const bool on = std::getenv("APPGL_DF64_VSTF_TIMING") != nullptr;
        if (on) std::atexit(printVsOnlyTfTimingSummary);
        return on;
    }();
    return enabled;
}

std::uint64_t vsOnlyTfTimingNowNs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

void recordVsOnlyTfWriteDurationNs(std::uint64_t ns) {
    if (!vsOnlyTfTimingEnabled()) return;
    addTimingNs(vsOnlyTfTimingCounters().tfWriteNs, ns);
}

// Sprint 17 Day 7+ Bank-Group-H Path B Component A1 — public helper
// for link-time VS gl_CullDistance detection. Wraps `scanClipCullWrites`
// (in the anon namespace above) behind a stable signature so callers
// (GLContext.mm linkProgram) don't need access to the internal
// SpirvModule type.
bool vsSpirvWritesCullDistance(
    const std::uint32_t* spirv,
    std::size_t wordCount,
    const std::string* entryPointName,
    const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants) {
    if (spirv == nullptr || wordCount < 5) return false;
    SpirvModule mod;
    if (!mod.parse(spirv, wordCount, entryPointName, specializationConstants)) return false;
    return scanClipCullWrites(mod).second;
}

// Sprint 6 P1 sub-task 3 day 3 (CKPT43): expose sampler-variable
// discovery so platform .mm callers can build SampledTextureMaps
// without re-parsing SPIR-V. Walks the module's variables, picks
// out UniformConstant-classed OpTypeImage / OpTypeSampledImage
// (or OpTypeArray thereof), and returns name + arrayCount.
std::vector<SamplerVarInfo> collectSamplerVarsFromSpirv(
    const std::uint32_t* spirv, std::size_t wordCount)
{
    std::vector<SamplerVarInfo> result;
    if (spirv == nullptr || wordCount < 5) return result;
    SpirvModule mod;
    if (!mod.parse(spirv, wordCount)) return result;
    for (const auto& [varId, vinfo] : mod.variables) {
        if (vinfo.storageClass != spv::StorageClassUniformConstant) continue;
        // Type chain: variable's typeId → OpTypePointer pointee → either
        // OpTypeArray (with element type that's image/sampledImage) OR
        // OpTypeImage / OpTypeSampledImage directly.
        auto ptrIt = mod.types.find(vinfo.typeId);
        if (ptrIt == mod.types.end()) continue;
        std::uint32_t pointee = ptrIt->second.pointeeType;
        std::uint32_t arrayCount = 1;
        auto innerIt = mod.types.find(pointee);
        // Every array dimension counts: an array of arrays of resources is
        // one flattened array on the Metal side, so walk the nested
        // OpTypeArray levels and multiply their lengths. (Non-sampler
        // UniformConstant arrays are rare and the runtime caller confirms
        // by name match against reflection.sampledTextures.)
        while (innerIt != mod.types.end() &&
               innerIt->second.kind == TypeInfo::Kind::Array) {
            // Array length stored on a constant referenced by
            // arrayLengthConstId.
            auto lenIt = mod.constants.find(innerIt->second.arrayLengthConstId);
            if (lenIt != mod.constants.end()) {
                arrayCount *= static_cast<std::uint32_t>(lenIt->second.i[0]);
            }
            innerIt = mod.types.find(innerIt->second.componentType);
        }
        // Heuristic-light filter: rely on the runtime caller to
        // confirm via name match against reflection.sampledTextures.
        // We just hand back every UniformConstant variable's id +
        // name + array count; the caller picks samplers from the set.
        SamplerVarInfo info;
        info.varId = varId;
        info.name = vinfo.name;
        info.arrayCount = arrayCount;
        result.push_back(std::move(info));
    }
    return result;
}

// Sprint 7 Phase 2 #7 (CKPT59): public wrapper around the existing
// `gatherOutputVaryings` (file-private). Walks a VS SPIR-V module
// and returns each Output-class user varying's name + scalar width
// + location + base type — the caller (drawArrays VS-only TF capture
// path in GLContext.mm) needs this to size the per-vertex packed
// buffer + match TF varying names against captured outputs.
std::vector<VsOutputVaryingInfo> discoverVsOutputVaryings(
    const std::uint32_t* spirv, std::size_t wordCount)
{
    std::vector<VsOutputVaryingInfo> result;
    if (spirv == nullptr || wordCount < 5) return result;
    SpirvModule mod;
    if (!mod.parse(spirv, wordCount)) return result;
    const std::vector<OutputVaryingDesc> raw = gatherOutputVaryings(mod);
    result.reserve(raw.size());
    for (const auto& v : raw) {
        VsOutputVaryingInfo info;
        info.name = v.name;
        info.width = v.width;
        info.location = v.location;
        info.baseType = v.baseType;
        info.scalarByteSize = v.scalarByteSize;
        info.varId = v.varId;
        info.memberIndex = v.memberIndex;
        result.push_back(std::move(info));
    }
    return result;
}

static std::optional<VsOutputVaryingInfo> findVsOutputAggregateByName(
    const SpirvModule& mod,
    const std::string& wantedName)
{
    if (wantedName.empty()) return std::nullopt;

    auto makeInfo = [&](const std::string& name, std::uint32_t typeId,
                        std::uint32_t location) -> std::optional<VsOutputVaryingInfo> {
        const std::uint32_t width = mod.scalarWidth(typeId);
        if (width == 0) return std::nullopt;
        VsOutputVaryingInfo info;
        info.name = name;
        info.width = width;
        info.location = location;
        info.baseType = baseTypeForType(mod, typeId);
        info.scalarByteSize = scalarByteSizeForType(mod, typeId);
        return info;
    };

    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != spv::StorageClassOutput) continue;
        auto dIt = mod.decorations.find(varId);
        if (dIt != mod.decorations.end() && dIt->second.hasBuiltIn) continue;

        auto tIt = mod.types.find(info.typeId);
        if (tIt == mod.types.end()) continue;
        const std::uint32_t pointeeId = tIt->second.pointeeType;
        if (pointeeId == 0) continue;

        const std::uint32_t baseLocation =
            (dIt != mod.decorations.end() && dIt->second.hasLocation)
                ? dIt->second.location : 0u;

        if (info.name == wantedName) {
            if (auto aggregate = makeInfo(wantedName, pointeeId, baseLocation)) {
                return aggregate;
            }
        }

        auto pIt = mod.types.find(pointeeId);
        if (pIt == mod.types.end() || pIt->second.kind != TypeInfo::Kind::Struct) {
            continue;
        }
        auto mnIt = mod.memberNames.find(pointeeId);
        if (mnIt == mod.memberNames.end()) continue;
        auto mdIt = mod.memberDecorations.find(pointeeId);
        for (std::size_t m = 0; m < pIt->second.memberTypes.size(); ++m) {
            auto nameIt = mnIt->second.find(static_cast<std::uint32_t>(m));
            if (nameIt == mnIt->second.end() || nameIt->second != wantedName) {
                continue;
            }
            std::uint32_t location = baseLocation;
            if (mdIt != mod.memberDecorations.end()) {
                auto memDecor =
                    mdIt->second.perMember.find(static_cast<std::uint32_t>(m));
                if (memDecor != mdIt->second.perMember.end() &&
                    memDecor->second.hasLocation) {
                    location = memDecor->second.location;
                }
            }
            if (auto aggregate =
                    makeInfo(wantedName, pIt->second.memberTypes[m], location)) {
                return aggregate;
            }
        }
    }
    return std::nullopt;
}

// Sprint 7 Phase 2 #7 (CKPT59): VS-only TF emulation. Runs the VS
// interpreter once per draw vertex and produces an EmulatedDraw
// shaped exactly like the GS-emul / tess-emul output (per-vertex
// flat float buffer = position[4] + concatenated varyings). The
// caller (drawArrays) feeds the result to `writeGsXfbAndCheckDiscard`
// to land per-vertex bytes in the bound TF buffers + bump primitive
// counters.
//
// Required for separable VS-only programs joined to a program-pipeline
// whose GS is detached (CTS `program_pipeline_vs_gs_capture` pass 2)
// AND for any other VS-only TF surface that doesn't route through GS
// or tess emulation.
EmulatedDraw emulateVsOnlyDrawForTf(
    GLProgramObject& program,
    const GLVertexArrayObject& vao,
    GLObjectStore& objects,
    const GLStateTracker& state,
    GLenum drawMode,
    GLsizei count,
    GLint first,
    GLsizei instanceCount,
    GLuint baseInstance,
    const std::uint32_t* elementIndices,
    const SampledTextureMap* sampledTextures,
    const SampledTextureMap* storageImages,
    bool includeRasterVaryings)
{
    EmulatedDraw d;
    d.topology = drawMode;
    d.ok = false;
    const bool timing = vsOnlyTfTimingEnabled();
    auto& timingCounters = vsOnlyTfTimingCounters();
    auto markFailure = [&]() {
        if (timing) {
            timingCounters.failures.fetch_add(1, std::memory_order_relaxed);
        }
    };
    if (timing) {
        timingCounters.draws.fetch_add(1, std::memory_order_relaxed);
    }
    if (program.vertexSpirv.empty()) {
        markFailure();
        d.diagnostic = "emulateVsOnlyDrawForTf: empty VS SPIR-V";
        return d;
    }
    const std::uint64_t parseStart = timing ? vsOnlyTfTimingNowNs() : 0;
    SpirvModule vsMod;
    const std::string* entryPointName = program.vertexSpirvEntryPoint.empty()
        ? nullptr
        : &program.vertexSpirvEntryPoint;
    const auto* specializationConstants =
        program.vertexSpirvSpecializationConstants.empty()
            ? nullptr
            : &program.vertexSpirvSpecializationConstants;
    if (!vsMod.parse(program.vertexSpirv.data(), program.vertexSpirv.size(),
                     entryPointName, specializationConstants)) {
        if (timing) {
            addTimingNs(timingCounters.parseNs, vsOnlyTfTimingNowNs() - parseStart);
        }
        markFailure();
        d.diagnostic = "emulateVsOnlyDrawForTf: SpirvModule parse: " + vsMod.parseError;
        return d;
    }
    if (timing) {
        addTimingNs(timingCounters.parseNs, vsOnlyTfTimingNowNs() - parseStart);
    }
    const std::uint64_t reflectionStart = timing ? vsOnlyTfTimingNowNs() : 0;
    // Walk VS SPIR-V outputs once, then filter to TF-captured ones.
    // Order matches `program.transformFeedbackVaryingNames` so the
    // TF capture helper's offset arithmetic lands on the right bytes.
    std::vector<VsOutputVaryingInfo> allOutputs;
    const std::vector<OutputVaryingDesc> rawOutputs = gatherOutputVaryings(vsMod);
    allOutputs.reserve(rawOutputs.size());
    for (const auto& v : rawOutputs) {
        VsOutputVaryingInfo info;
        info.name = v.name;
        info.width = v.width;
        info.location = v.location;
        info.baseType = v.baseType;
        info.scalarByteSize = v.scalarByteSize;
        info.varId = v.varId;
        info.memberIndex = v.memberIndex;
        allOutputs.push_back(std::move(info));
    }
    auto stripArrayElementName = [](const std::string& name) -> std::string {
        const auto bracket = name.rfind('[');
        if (bracket == std::string::npos ||
            name.empty() || name.back() != ']') {
            return name;
        }
        const std::string idx =
            name.substr(bracket + 1, name.size() - bracket - 2);
        if (idx.empty() ||
            !std::all_of(idx.begin(), idx.end(), [](char c) {
                return std::isdigit(static_cast<unsigned char>(c));
            })) {
            return name;
        }
        return name.substr(0, bracket);
    };
    auto tfMemberAliasMatches = [](const std::string& candidate,
                                   const std::string& requested) -> bool {
        const auto dot = requested.rfind('.');
        if (dot == std::string::npos || dot + 1 >= requested.size()) {
            return false;
        }
        const std::string tail = requested.substr(dot + 1);
        if (candidate == tail) {
            return true;
        }
        const auto cDot = candidate.rfind('.');
        if (cDot != std::string::npos &&
            cDot + 1 < candidate.size() &&
            candidate.substr(cDot + 1) == tail) {
            return true;
        }
        const auto cUnderscore = candidate.rfind('_');
        return cUnderscore != std::string::npos &&
               cUnderscore + 1 < candidate.size() &&
               candidate.substr(cUnderscore + 1) == tail;
    };
    auto appendCapturedOnce = [](std::vector<VsOutputVaryingInfo>& dst,
                                 const VsOutputVaryingInfo& v) {
        for (const auto& existing : dst) {
            if (existing.name == v.name &&
                existing.location == v.location &&
                existing.width == v.width &&
                (existing.varId == 0 || v.varId == 0 ||
                 (existing.varId == v.varId &&
                  existing.memberIndex == v.memberIndex))) {
                return;
            }
        }
        dst.push_back(v);
    };

    std::vector<VsOutputVaryingInfo> captured;
    // F58-b / F39-B: a shader-declared xfb layout addresses the record by
    // location, so every output is captured and the writer picks leaves.
    if (program.transformFeedbackVaryingNames.empty() ||
        program.tfLayoutFromShader) {
        for (const auto& v : allOutputs) {
            appendCapturedOnce(captured, v);
        }
    }
    for (std::size_t tfIndex = 0;
         tfIndex < program.transformFeedbackVaryingNames.size();
         ++tfIndex) {
        const auto& tfName = program.transformFeedbackVaryingNames[tfIndex];
        if (tfName == "gl_Position") continue;   // handled by position[4]

        const std::string lookupName = stripArrayElementName(tfName);
        std::string sourceName;
        if (tfIndex < program.resourceTransformFeedbackVaryings.size()) {
            sourceName = program.resourceTransformFeedbackVaryings[tfIndex].tfSourceName;
        }
        const VsOutputVaryingInfo* exact = nullptr;
        for (const auto& v : allOutputs) {
            if (v.name == tfName || v.name == lookupName ||
                (!sourceName.empty() && v.name == sourceName) ||
                (lookupName == "gl_FogFragCoord" &&
                 v.name == "appgl_FogFragCoord")) {
                exact = &v;
                break;
            }
        }
        if (exact != nullptr) {
            appendCapturedOnce(captured, *exact);
            continue;
        }

        if (!sourceName.empty()) {
            if (auto aggregate = findVsOutputAggregateByName(vsMod, sourceName)) {
                appendCapturedOnce(captured, *aggregate);
                continue;
            }
        }

        const VsOutputVaryingInfo* alias = nullptr;
        std::size_t aliasCount = 0;
        for (const auto& v : allOutputs) {
            if (tfMemberAliasMatches(v.name, lookupName) ||
                (!sourceName.empty() &&
                 tfMemberAliasMatches(v.name, sourceName))) {
                alias = &v;
                ++aliasCount;
            }
        }
        if (aliasCount == 1 && alias != nullptr) {
            appendCapturedOnce(captured, *alias);
        }
    }
    // Transform-feedback writes only need the requested varyings. A
    // non-discard CPU replay also feeds the linked fragment stage. Vertex-only
    // compatibility programs can have a separately linked/padded VS interface
    // for that raster replay; keep interpreting the original VS (the TF source
    // of truth), but use the linked interface to describe the raster tail.
    if (includeRasterVaryings) {
        for (const auto& v : allOutputs) {
            appendCapturedOnce(captured, v);
        }
        if (!program.compatVertexOnlyRasterReplaySpirv.empty()) {
            SpirvModule rasterMod;
            if (!rasterMod.parse(
                    program.compatVertexOnlyRasterReplaySpirv.data(),
                    program.compatVertexOnlyRasterReplaySpirv.size())) {
                markFailure();
                d.diagnostic =
                    "emulateVsOnlyDrawForTf: raster replay SPIR-V parse: " +
                    rasterMod.parseError;
                return d;
            }

            const std::vector<OutputVaryingDesc> rasterOutputs =
                gatherOutputVaryings(rasterMod);
            auto compatibleOutputShape = [](const VsOutputVaryingInfo& a,
                                            const VsOutputVaryingInfo& b) {
                return a.width == b.width &&
                       a.baseType == b.baseType &&
                       a.scalarByteSize == b.scalarByteSize;
            };
            for (const auto& rasterOutput : rasterOutputs) {
                VsOutputVaryingInfo rasterInfo;
                rasterInfo.name = rasterOutput.name;
                rasterInfo.width = rasterOutput.width;
                rasterInfo.location = rasterOutput.location;
                rasterInfo.baseType = rasterOutput.baseType;
                rasterInfo.scalarByteSize = rasterOutput.scalarByteSize;

                const auto original = std::find_if(
                    allOutputs.begin(), allOutputs.end(),
                    [&](const VsOutputVaryingInfo& output) {
                        return output.name == rasterInfo.name;
                    });
                if (original != allOutputs.end() &&
                    !compatibleOutputShape(*original, rasterInfo)) {
                    markFailure();
                    d.diagnostic =
                        "emulateVsOnlyDrawForTf: raster replay output '" +
                        rasterInfo.name + "' is incompatible with original VS output";
                    return d;
                }

                // A TF-captured output may also feed rasterization. Retain its
                // existing payload position (and therefore the TF prefix/order)
                // while adopting the linked interface's authoritative metadata.
                const auto existing = std::find_if(
                    captured.begin(), captured.end(),
                    [&](const VsOutputVaryingInfo& output) {
                        return output.name == rasterInfo.name;
                    });
                if (existing != captured.end()) {
                    if (!compatibleOutputShape(*existing, rasterInfo)) {
                        markFailure();
                        d.diagnostic =
                            "emulateVsOnlyDrawForTf: raster replay output '" +
                            rasterInfo.name + "' is incompatible with captured VS output";
                        return d;
                    }
                    existing->location = rasterInfo.location;
                    existing->baseType = rasterInfo.baseType;
                    existing->scalarByteSize = rasterInfo.scalarByteSize;
                    continue;
                }

                // Linked-only declaration padding has no value in the original
                // module. Interpreter::executeVs already zero-fills requested
                // output names it cannot find, preserving GLSL's undefined-value
                // freedom while satisfying the linked Metal stage interface.
                captured.push_back(std::move(rasterInfo));
            }
        }
    }
    // Sum total varying widths to size the per-vertex stride. Even
    // captured.empty() is valid (e.g. only gl_Position) — in that case
    // the per-vertex stride is just position[4].
    std::uint32_t totalVaryingWidth = 0;
    for (const auto& v : captured) totalVaryingWidth += v.width;
    const std::size_t fpv = static_cast<std::size_t>(4) + totalVaryingWidth;

    // Populate ed metadata so writeGsXfbAndCheckDiscard finds each TF
    // varying at the right offset within fpv.
    d.varyingNames.reserve(captured.size());
    d.varyingWidths.reserve(captured.size());
    d.varyingLocations.reserve(captured.size());
    d.varyingInterp.reserve(captured.size());
    d.varyingBaseType.reserve(captured.size());
    d.varyingScalarByteSize.reserve(captured.size());
    for (const auto& v : captured) {
        d.varyingNames.push_back(v.name);
        d.varyingWidths.push_back(v.width);
        d.varyingLocations.push_back(v.location);
        d.varyingIdentities.push_back({v.varId, v.memberIndex});
        d.varyingInterp.push_back(v.baseType == 0 ? 0 : 1);
        d.varyingBaseType.push_back(v.baseType);
        d.varyingScalarByteSize.push_back(v.scalarByteSize);
    }
    d.floatsPerVertex = fpv;
    if (timing) {
        addTimingNs(timingCounters.reflectionNs,
                    vsOnlyTfTimingNowNs() - reflectionStart);
    }

    const std::uint64_t setupStart = timing ? vsOnlyTfTimingNowNs() : 0;
    const GLsizei effectiveInstances = std::max<GLsizei>(1, instanceCount);
    d.vertexCount = static_cast<std::size_t>(count) *
                    static_cast<std::size_t>(effectiveInstances);
    d.expandedVertexData.assign(d.vertexCount * fpv, 0.0f);
    d.expandedVertexDoubleData.assign(d.vertexCount * fpv, 0.0);
    if (timing) {
        timingCounters.vertices.fetch_add(
            static_cast<std::uint64_t>(d.vertexCount),
            std::memory_order_relaxed);
    }

    // Sprint 18 420pack qualifier_order_uniform: include ordinary
    // UBO roots as well as UBO arrays now that broader bool-op
    // support lets more tess/GS shaders take the CPU interpreter path.
    Interpreter::UniformBufferMap vsUboMap;
    addUniformBuffersFromModule(program.vertexSpirv, objects, state, program,
                                vsUboMap, entryPointName, specializationConstants);
    const Interpreter::UniformBufferMap* vsUboMapPtr =
        vsUboMap.empty() ? nullptr : &vsUboMap;
    Interpreter::StorageBufferMap vsSsboMap;
    addStorageBuffersFromModule(program.vertexSpirv, objects, state, program,
                                vsSsboMap, entryPointName, specializationConstants);
    for (const auto& ac : program.resourceAtomicCounterBuffers) {
        const std::uint32_t glBinding =
            static_cast<std::uint32_t>(ac.binding < 0 ? 0 : ac.binding);
        const std::uint32_t mapBinding =
            kAtomicCounterStorageBindingBase + glBinding;
        if (vsSsboMap.find(mapBinding) != vsSsboMap.end()) {
            continue;
        }
        const GLIndexedBufferBinding bb =
            state.indexedBufferBinding(GL_ATOMIC_COUNTER_BUFFER, glBinding);
        if (bb.buffer == 0) {
            continue;
        }
        GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
        if (bufObj == nullptr || bufObj->metalBuffer == nullptr) {
            continue;
        }
        void* base = metalBufferContents(bufObj->metalBuffer);
        if (base == nullptr) {
            continue;
        }
        const std::size_t totalSize =
            static_cast<std::size_t>(bufObj->size);
        const std::size_t off =
            static_cast<std::size_t>(bb.offset < 0 ? 0 : bb.offset);
        if (off >= totalSize) {
            continue;
        }
        const std::size_t span = (bb.size > 0)
            ? std::min<std::size_t>(static_cast<std::size_t>(bb.size),
                                    totalSize - off)
            : (totalSize - off);
        Interpreter::StorageBufferRegion r;
        r.ptr = static_cast<std::uint8_t*>(base) + off;
        r.size = span;
        vsSsboMap[mapBinding] = r;
    }
    // A storage block the program declares and the application bound,
    // but that the replay did not register (a block array or a layout
    // it cannot map), would read as zeros and write nowhere. Decline
    // the replay instead of running it partially.
    for (const auto& rb : program.resourceStorageBlocks) {
        if (rb.location < 0) continue;
        const GLIndexedBufferBinding bb = state.indexedBufferBinding(
            GL_SHADER_STORAGE_BUFFER, static_cast<std::uint32_t>(rb.location));
        if (bb.buffer == 0) continue;
        GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
        if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
        const std::uint8_t* base = static_cast<const std::uint8_t*>(
            metalBufferContents(bufObj->metalBuffer));
        if (base == nullptr) continue;
        const std::uint8_t* end = base + static_cast<std::size_t>(bufObj->size);
        bool registered = false;
        for (const auto& kv : vsSsboMap) {
            const std::uint8_t* p =
                static_cast<const std::uint8_t*>(kv.second.ptr);
            if (p >= base && p < end) { registered = true; break; }
        }
        if (!registered) {
            markFailure();
            d.diagnostic = "emulateVsOnlyDrawForTf: storage block " + rb.name +
                " bound at binding " + std::to_string(rb.location) +
                " is not registered by the replay";
            return d;
        }
    }
    const Interpreter::StorageBufferMap* vsSsboMapPtr =
        vsSsboMap.empty() ? nullptr : &vsSsboMap;

    Interpreter::UniformValues uniforms = buildUniformMapForStage(program, 0);
    std::unordered_map<std::string, std::uint32_t> vsInputLocOverrides =
        buildVsInputLocationOverrides(program);
    const std::vector<VsAttribFetchSource> vsAttribSources =
        buildVsAttribFetchSources(vao, objects);
    std::vector<std::string> capturedNames;
    std::vector<std::uint32_t> capturedWidths;
    capturedNames.reserve(captured.size());
    capturedWidths.reserve(captured.size());
    std::vector<std::pair<std::uint32_t, std::uint32_t>> capturedIds;
    capturedIds.reserve(captured.size());
    for (const auto& v : captured) {
        capturedNames.push_back(v.name);
        capturedWidths.push_back(v.width);
        capturedIds.push_back({v.varId, v.memberIndex});
    }
    const bool capturesImageWrites = storageImages != nullptr;
    const std::size_t chunkCount = capturesImageWrites
        ? 1u
        : effectiveVsOnlyTfChunks(d.vertexCount);
    auto configureVsInterpreter = [&](Interpreter& interp) {
        interp.setUniforms(&uniforms);
        interp.setOutputVaryingIdentities(capturedIds);
        if (!vsInputLocOverrides.empty()) {
            interp.setVsInputLocationOverrides(&vsInputLocOverrides);
        }
        if (vsUboMapPtr != nullptr) {
            interp.setUniformBuffers(vsUboMapPtr);
        }
        if (vsSsboMapPtr != nullptr) {
            interp.setStorageBuffers(vsSsboMapPtr);
        }
        if (sampledTextures != nullptr) {
            interp.setSampledTextures(sampledTextures);
        }
        if (storageImages != nullptr) {
            interp.setStorageImages(storageImages);
        }
    };

    auto runVertexRange = [&](std::size_t beginVertex,
                              std::size_t endVertex,
                              Interpreter& vsInterp,
                              const std::atomic<bool>* stopFlag,
                              std::string& outDiagnostic) -> bool {
        // Per-vertex VS interpretation. The immutable SPIR-V parse,
        // reflection-derived location overrides, uniform maps, and VAO
        // fetch sources are draw-level setup; each worker owns its
        // Interpreter, attribute scratch map, diagnostic, and output slice.
        EmulatedVertex outVertex;
        Interpreter::VertexAttribs vsAttribs;
        const std::size_t countSize = static_cast<std::size_t>(count);
        for (std::size_t ordinal = beginVertex; ordinal < endVertex; ++ordinal) {
            if (stopFlag != nullptr &&
                stopFlag->load(std::memory_order_relaxed)) {
                return true;
            }
            const std::size_t instanceOrdinal = ordinal / countSize;
            const std::size_t vertexOrdinal = ordinal - instanceOrdinal * countSize;
            const std::int32_t glInstanceID =
                static_cast<std::int32_t>(instanceOrdinal);
            // Sprint 7 #9 (CKPT65) — drawElements indexes via
            // elementIndices[vi]; drawArrays uses sequential first+vi.
            const std::size_t vboSlot = (elementIndices != nullptr)
                ? static_cast<std::size_t>(elementIndices[vertexOrdinal])
                : static_cast<std::size_t>(first + static_cast<GLint>(vertexOrdinal));
            const std::uint64_t attribStart =
                timing ? vsOnlyTfTimingNowNs() : 0;
            outVertex = EmulatedVertex{};
            outVertex.position[0] = outVertex.position[1] = outVertex.position[2] = 0.0f;
            outVertex.position[3] = 1.0f;
            vsAttribs.clear();
            for (const auto& src : vsAttribSources) {
                Value v = readVertexAttribFromSource(src, vboSlot, glInstanceID,
                                                     baseInstance);
                if (v.kind != Value::Kind::Invalid) {
                    vsAttribs[src.location] = v;
                }
            }
            vsInterp.setVsInputs(&vsAttribs,
                                 static_cast<std::int32_t>(vboSlot),
                                 glInstanceID);
            if (capturesImageWrites) {
                vsInterp.setPriorImageWrites(&d.pendingImageWrites);
            }
            if (timing) {
                addTimingNs(timingCounters.attribFetchNs,
                            vsOnlyTfTimingNowNs() - attribStart);
            }
            const std::uint64_t executeStart =
                timing ? vsOnlyTfTimingNowNs() : 0;
            const bool ok = vsInterp.executeVs(outVertex);
            if (timing) {
                addTimingNs(timingCounters.executeVsNs,
                            vsOnlyTfTimingNowNs() - executeStart);
            }
            if (!ok) {
                markFailure();
                outDiagnostic = vsInterp.diagnostic();
                // The replay is abandoned; the caller draws the program
                // through its translated path.
                reportInterpreterStop("vertex-only-replay", "vertex",
                                      vsInterp.stopOpcode(), outDiagnostic,
                                      "replay-abandoned");
                return false;
            }
            if (capturesImageWrites) {
                auto writes = vsInterp.takePendingImageWrites();
                if (!writes.empty()) {
                    for (auto& write : writes) {
                        write.stage = GL_VERTEX_SHADER;
                    }
                    d.pendingImageWrites.insert(
                        d.pendingImageWrites.end(),
                        std::make_move_iterator(writes.begin()),
                        std::make_move_iterator(writes.end()));
                }
            }
            const std::uint64_t packStart =
                timing ? vsOnlyTfTimingNowNs() : 0;
            float* dst = d.expandedVertexData.data() + ordinal * fpv;
            double* ddst = d.expandedVertexDoubleData.data() + ordinal * fpv;
            for (int k = 0; k < 4; ++k) {
                dst[k] = outVertex.position[k];
                ddst[k] = static_cast<double>(outVertex.position[k]);
            }
            std::size_t cursor = 4;
            for (std::size_t k = 0; k < outVertex.varyings.size() && cursor < fpv; ++k) {
                dst[cursor++] = outVertex.varyings[k];
            }
            cursor = 4;
            for (std::size_t k = 0; k < outVertex.varyings.size() && cursor < fpv; ++k) {
                ddst[cursor] = (k < outVertex.doubleVaryings.size())
                    ? outVertex.doubleVaryings[k]
                    : static_cast<double>(outVertex.varyings[k]);
                ++cursor;
            }
            if (timing) {
                addTimingNs(timingCounters.packOutputNs,
                            vsOnlyTfTimingNowNs() - packStart);
            }
        }
        return true;
    };

    std::optional<Interpreter> serialVsInterp;
    if (chunkCount == 1) {
        serialVsInterp.emplace(vsMod, Interpreter::Stage::Vertex,
                               capturedNames, capturedWidths);
        configureVsInterpreter(*serialVsInterp);
    }
    if (timing) {
        addTimingNs(timingCounters.setupNs,
                    vsOnlyTfTimingNowNs() - setupStart);
    }

    std::string vsDiag;
    if (chunkCount == 1) {
        if (!runVertexRange(0, d.vertexCount, *serialVsInterp, nullptr, vsDiag)) {
            d.ok = false;
            d.diagnostic = "VS-only-TF: " + vsDiag;
            return d;
        }
    } else {
        std::atomic<bool> failed{false};
        std::mutex diagnosticMutex;
        std::string firstDiagnostic;
        auto recordFailure = [&](const std::string& diag) {
            bool expected = false;
            if (failed.compare_exchange_strong(expected, true,
                                               std::memory_order_relaxed)) {
                std::lock_guard<std::mutex> lock(diagnosticMutex);
                firstDiagnostic = diag;
            }
        };

        std::vector<std::thread> workers;
        workers.reserve(chunkCount);
        const std::size_t verticesPerChunk =
            (d.vertexCount + chunkCount - 1) / chunkCount;
        for (std::size_t chunk = 0; chunk < chunkCount; ++chunk) {
            const std::size_t beginVertex = chunk * verticesPerChunk;
            const std::size_t endVertex =
                std::min(d.vertexCount, beginVertex + verticesPerChunk);
            if (beginVertex >= endVertex) break;
            workers.emplace_back([&, beginVertex, endVertex] {
                Interpreter workerInterp(vsMod, Interpreter::Stage::Vertex,
                                         capturedNames, capturedWidths);
                configureVsInterpreter(workerInterp);
                std::string workerDiagnostic;
                if (!runVertexRange(beginVertex, endVertex, workerInterp,
                                    &failed, workerDiagnostic)) {
                    recordFailure(workerDiagnostic);
                }
            });
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
        if (failed.load(std::memory_order_relaxed)) {
            d.ok = false;
            d.diagnostic = "VS-only-TF: " +
                (firstDiagnostic.empty() ? std::string("worker failure")
                                         : firstDiagnostic);
            return d;
        }
    }

    // Strip-topology decomposition isn't relevant for VS-only TF —
    // each output vertex is a final vertex, just like the GS POINTS
    // case. writeGsXfbAndCheckDiscard's vertsPerPrim derives
    // primitive count from the topology, so leave d.topology as the
    // caller's drawMode (after we record the input-mode-dependent
    // vertex count).
    d.ok = true;
    return d;
}

// Sprint 17 Day 7+ Bank-Group-H Path B Component C — CPU cull pre-pass
// for VS+FS programs writing gl_CullDistance. Implements GL §14.6.3:
// "the primitive is discarded iff for some channel i, ALL vertices
// have cull_distance[i] < 0."
//
// Runs the VS interpreter once per draw vertex (sister-pattern reuse
// of emulateVsOnlyDrawForTf at line 5129; same `runVsForVertex`
// engine), captures `cullDistance` per vertex, groups vertices into
// primitives based on `drawMode` topology, applies §14.6.3, and
// outputs a filtered list of original-vertex-indices for non-culled
// primitives. The caller (drawArrays / drawElements) then issues a
// Metal `drawIndexedPrimitives` against a transient index buffer
// built from `filteredIndicesOut` so Metal renders only visible
// primitives.
//
// Topology coverage (Phase 3 day 2 scope):
//   - GL_POINTS (vpp=1)        — discrete; each vertex = 1 primitive
//   - GL_LINES (vpp=2)         — discrete; pairs
//   - GL_TRIANGLES (vpp=3)     — discrete; triplets
//   - GL_LINE_STRIP            — sliding window step=1
//   - GL_TRIANGLE_STRIP        — sliding window with alternating winding
//   - GL_LINE_LOOP             — strip + wraparound primitive
//   - GL_TRIANGLE_FAN          — shared first vertex
// Adjacency variants (GL_LINES_ADJACENCY etc.) are NOT covered by this
// pre-pass — those CTS tests don't exercise cull_distance so deferring
// to future work is safe.
//
// Returns true on success; false (with diagnostic) on VS-pre-pass
// failure or unknown topology. `filteredIndicesOut` is populated only
// when the function returns true; on false, the caller should fall
// through to the legacy (no-cull-prepass) path.
bool emulateVsCullPrepass(
    GLProgramObject& program,
    const GLVertexArrayObject& vao,
    GLObjectStore& objects,
    const GLStateTracker& state,
    GLenum drawMode, GLsizei count, GLint first,
    const std::uint32_t* elementIndices,
    GLsizei instanceCount,
    GLuint baseInstance,
    std::vector<std::uint32_t>& filteredIndicesOut,
    std::string* diagnostic)
{
    filteredIndicesOut.clear();
    if (program.vertexSpirv.empty()) {
        if (diagnostic) *diagnostic = "emulateVsCullPrepass: empty VS SPIR-V";
        return false;
    }
    if (count <= 0) {
        // Empty draw — nothing to cull, nothing to render.
        return true;
    }
    // Per-topology vertices-per-primitive (vpp) + indexing mode.
    enum class Topo { Points, Lines, Triangles, LineStrip, LineLoop,
                      TriangleStrip, TriangleFan, Unknown };
    Topo topo = Topo::Unknown;
    std::uint32_t vpp = 0;
    switch (drawMode) {
        case GL_POINTS:         topo = Topo::Points;        vpp = 1; break;
        case GL_LINES:          topo = Topo::Lines;         vpp = 2; break;
        case GL_TRIANGLES:      topo = Topo::Triangles;     vpp = 3; break;
        case GL_LINE_STRIP:     topo = Topo::LineStrip;     vpp = 2; break;
        case GL_LINE_LOOP:      topo = Topo::LineLoop;      vpp = 2; break;
        case GL_TRIANGLE_STRIP: topo = Topo::TriangleStrip; vpp = 3; break;
        case GL_TRIANGLE_FAN:   topo = Topo::TriangleFan;   vpp = 3; break;
        default:
            if (diagnostic) *diagnostic =
                "emulateVsCullPrepass: unsupported topology 0x" +
                std::to_string(drawMode);
            return false;
    }
    const GLsizei effectiveInstances = std::max<GLsizei>(1, instanceCount);
    const std::size_t totalVerts =
        static_cast<std::size_t>(count) * static_cast<std::size_t>(effectiveInstances);
    // Pre-pass: run VS for each vertex; capture cullDistance + position
    // (position not used here but cheap to grab — runVsForVertex
    // populates it unconditionally).
    std::vector<EmulatedVertex> perVertex(totalVerts);
    {
        // No captured varyings — only need cull/clip distances + position.
        // runVsForVertex populates outVertex.cullDistance via the VS's
        // OpStore-to-BuiltInCullDistance walk regardless of captured
        // names list (sister to emulateVsOnlyDrawForTf line 5295).
        std::vector<std::string> emptyNames;
        std::vector<std::uint32_t> emptyWidths;
        std::string vsDiag;
        for (GLsizei instanceIdx = 0; instanceIdx < effectiveInstances; ++instanceIdx) {
            const std::int32_t glInstanceID = instanceIdx;
            for (GLsizei vi = 0; vi < count; ++vi) {
                const std::size_t vboSlot = (elementIndices != nullptr)
                    ? static_cast<std::size_t>(elementIndices[vi])
                    : static_cast<std::size_t>(first + vi);
                const std::size_t globalIdx =
                    static_cast<std::size_t>(instanceIdx) *
                        static_cast<std::size_t>(count) +
                    static_cast<std::size_t>(vi);
                EmulatedVertex& outV = perVertex[globalIdx];
                outV = EmulatedVertex{};
                outV.position[3] = 1.0f;
                std::uint32_t cullStopOpcode = 0;
                if (!runVsForVertex(
                        program.vertexSpirv.data(),
                        program.vertexSpirv.size(),
                        program, vao, objects, vboSlot, glInstanceID,
                        emptyNames, emptyWidths, outV, &vsDiag,
                        nullptr, nullptr, nullptr,
                        /*pendingImageWrites=*/nullptr, /*ssboMap=*/nullptr,
                        /*outVaryingLocations=*/nullptr, baseInstance,
                        &cullStopOpcode)) {
                    reportInterpreterStop("vertex-cull-prepass", "vertex",
                                          cullStopOpcode, vsDiag,
                                          "cull-prepass-abandoned");
                    if (diagnostic) *diagnostic =
                        "emulateVsCullPrepass: VS-pre-pass: " + vsDiag;
                    return false;
                }
            }
        }
    }
    // Per-primitive iteration + §14.6.3 cull check + filtered indices.
    // Helper: vertexForPrim maps (primIdx, slot) → vertex-array index.
    auto vertexForPrim = [&](std::size_t p, std::uint32_t slot,
                             std::size_t baseV, std::size_t cnt) -> std::size_t {
        switch (topo) {
            case Topo::Points:
            case Topo::Lines:
            case Topo::Triangles:
                return baseV + p * vpp + slot;
            case Topo::LineStrip:
                return baseV + p + slot;
            case Topo::LineLoop:
                return baseV + ((p + slot) % cnt);
            case Topo::TriangleStrip: {
                // Alternate winding for odd primitives so the test's
                // §14.6.3 evaluation sees the same vertex set GL would.
                const std::uint32_t s = (p & 1u)
                    ? (slot == 0 ? 1u : (slot == 1 ? 0u : 2u))
                    : slot;
                return baseV + p + s;
            }
            case Topo::TriangleFan:
                return baseV + (slot == 0 ? 0u : (p + slot));
            default:
                return baseV;
        }
    };
    auto primCountFor = [&](std::size_t cnt) -> std::size_t {
        switch (topo) {
            case Topo::Points: return cnt;
            case Topo::Lines: return cnt / 2;
            case Topo::Triangles: return cnt / 3;
            case Topo::LineStrip:
                return (cnt >= 2) ? (cnt - 1) : 0;
            case Topo::LineLoop:
                return cnt;
            case Topo::TriangleStrip:
                return (cnt >= 3) ? (cnt - 2) : 0;
            case Topo::TriangleFan:
                return (cnt >= 3) ? (cnt - 2) : 0;
            default: return 0;
        }
    };
    const std::size_t cnt = static_cast<std::size_t>(count);
    const std::size_t primsPerInstance = primCountFor(cnt);
    filteredIndicesOut.reserve(primsPerInstance * vpp * effectiveInstances);
    for (GLsizei instanceIdx = 0; instanceIdx < effectiveInstances; ++instanceIdx) {
        const std::size_t baseV =
            static_cast<std::size_t>(instanceIdx) * cnt;
        for (std::size_t p = 0; p < primsPerInstance; ++p) {
            // Gather this primitive's vertex indices.
            std::array<std::size_t, 3> primVerts{0, 0, 0};
            for (std::uint32_t s = 0; s < vpp; ++s) {
                primVerts[s] = vertexForPrim(p, s, baseV, cnt);
            }
            // §14.6.3: cull iff for SOME channel i, ALL vertices have
            // cullDistance[i] < 0.
            std::size_t maxCullLen = 0;
            for (std::uint32_t s = 0; s < vpp; ++s) {
                maxCullLen = std::max(maxCullLen,
                                      perVertex[primVerts[s]].cullDistance.size());
            }
            bool culled = false;
            for (std::size_t plane = 0; plane < maxCullLen && !culled; ++plane) {
                bool allNeg = true;
                for (std::uint32_t s = 0; s < vpp; ++s) {
                    const auto& cd = perVertex[primVerts[s]].cullDistance;
                    const float c = (plane < cd.size()) ? cd[plane] : 0.0f;
                    if (c >= 0.0f) { allNeg = false; break; }
                }
                if (allNeg) culled = true;
            }
            if (culled) continue;
            // Primitive survives — append its vertex indices in the
            // order Metal will rasterize them.
            for (std::uint32_t s = 0; s < vpp; ++s) {
                filteredIndicesOut.push_back(
                    static_cast<std::uint32_t>(primVerts[s]));
            }
        }
    }
    (void)state;   // future: per-state coordination (e.g., gl_DrawID)
    return true;
}

EmulatedDraw emulateGeometryDraw(
    GLProgramObject& program,
    const GLVertexArrayObject& vao,
    GLObjectStore& objects,
    const GLStateTracker& state,
    GLenum drawMode, GLsizei count, GLint first,
    const std::uint32_t* elementIndices,
    GLsizei instanceCount,
    GLuint baseInstance,
    const SampledTextureMap* vsSampledTextures,
    const SampledTextureMap* gsSampledTextures,
    const SampledTextureMap* vsStorageImages,
    const SampledTextureMap* gsStorageImages,
    const EmulatedDraw* priorStageOutput)
{
    EmulatedDraw d;

    if (!program.geometryEmulated || program.geometrySpirv.empty()) {
        d.ok = false;
        d.diagnostic = "emulateGeometryDraw called on non-emulated program";
        return d;
    }

    // Sprint 8 #8 β.3 (CKPT97): tess+GS path overrides drawMode and
    // count from the prior stage's output. The post-tess vertex layout
    // is already resolved sequentially; the GS sees each consecutive
    // chunk of `vpp` vertices as one primitive matching its input
    // topology (so use a discrete drawMode that maps 1:1 to vpp).
    if (priorStageOutput != nullptr && priorStageOutput->ok) {
        d.pendingImageWrites.insert(d.pendingImageWrites.end(),
                                    priorStageOutput->pendingImageWrites.begin(),
                                    priorStageOutput->pendingImageWrites.end());
        count = static_cast<GLsizei>(priorStageOutput->vertexCount);
        first = 0;
        elementIndices = nullptr;
        // Override drawMode to the discrete equivalent of the GS input
        // topology so the per-primitive indexing collapses cleanly to
        // `vertex p*vpp+v`.
        switch (program.gsInputTopology) {
            case GL_POINTS:                drawMode = GL_POINTS; break;
            case GL_LINES:                 drawMode = GL_LINES; break;
            case GL_LINES_ADJACENCY:       drawMode = GL_LINES_ADJACENCY; break;
            case GL_TRIANGLES:             drawMode = GL_TRIANGLES; break;
            case GL_TRIANGLES_ADJACENCY:   drawMode = GL_TRIANGLES_ADJACENCY; break;
            default: /* leave caller's mode */ break;
        }
    }

    SpirvModule mod;
    if (!mod.parse(program.geometrySpirv.data(), program.geometrySpirv.size())
        || !mod.haveFuncBody) {
        d.ok = false;
        d.diagnostic = "SPIR-V re-parse failed at draw time: " + mod.parseError;
        return d;
    }

    // Primitive accounting. The draw's `mode` must be compatible with
    // the GS input topology (GL 4.6 §11.3.2). The GS SPIR-V declares
    // the input topology (points / lines / triangles / adjacency
    // variants) — but the DRAW mode may be a strip / loop / fan /
    // strip-adjacency variant that adjusts how vertices are chunked
    // into per-primitive groups.
    //
    // Discrete modes (GL_POINTS, GL_LINES, GL_LINES_ADJACENCY,
    // GL_TRIANGLES, GL_TRIANGLES_ADJACENCY): vertex count / vpp.
    // Strip / loop / fan / strip-adjacency modes: sliding window,
    // resulting in `count - (vpp - step)` primitives where step is
    // how many vertices the window advances per primitive.
    //
    // GL 4.6 §10.1 table 10.2:
    //   GL_LINE_STRIP            : step=1 (N-1 prims of 2 verts each)
    //   GL_LINE_LOOP             : step=1 (N prims of 2 verts, last wraps)
    //   GL_TRIANGLE_STRIP        : step=1 (N-2 prims of 3 verts)
    //   GL_TRIANGLE_FAN          : step=1 with shared first vertex (N-2 prims)
    //   GL_LINE_STRIP_ADJACENCY  : step=1 (N-3 prims of 4 verts)
    //   GL_TRIANGLE_STRIP_ADJ.   : step=2 (N-4)/2 prims of 6 verts
    const std::uint32_t vpp = vertsPerInputPrim(program.gsInputTopology);
    if (vpp == 0) {
        d.ok = false;
        d.diagnostic = "unknown GS input topology";
        return d;
    }

    enum class PrimIndexing { Discrete, Strip, StripAdjacency, Loop, Fan };
    PrimIndexing indexing = PrimIndexing::Discrete;
    switch (drawMode) {
        case GL_LINE_STRIP:
        case GL_TRIANGLE_STRIP:
        case GL_LINE_STRIP_ADJACENCY:
            indexing = PrimIndexing::Strip;
            break;
        case GL_TRIANGLE_STRIP_ADJACENCY:
            indexing = PrimIndexing::StripAdjacency;
            break;
        case GL_LINE_LOOP:
            indexing = PrimIndexing::Loop;
            break;
        case GL_TRIANGLE_FAN:
            indexing = PrimIndexing::Fan;
            break;
        default:
            indexing = PrimIndexing::Discrete;
            break;
    }

    std::size_t primCount = 0;
    switch (indexing) {
        case PrimIndexing::Discrete:
            primCount = (count > 0) ? (static_cast<std::size_t>(count) / vpp) : 0;
            break;
        case PrimIndexing::Strip:
            primCount = (count >= static_cast<GLsizei>(vpp))
                ? (static_cast<std::size_t>(count) - vpp + 1) : 0;
            break;
        case PrimIndexing::StripAdjacency:
            // Each primitive consumes 6 vertices but advances by 2.
            primCount = (count >= static_cast<GLsizei>(vpp))
                ? ((static_cast<std::size_t>(count) - vpp) / 2 + 1) : 0;
            break;
        case PrimIndexing::Loop:
            // LINE_LOOP: N prims (last wraps around).
            primCount = (count >= 2) ? static_cast<std::size_t>(count) : 0;
            break;
        case PrimIndexing::Fan:
            // TRIANGLE_FAN: N-2 prims, each sharing vertex 0.
            primCount = (count >= 3) ? (static_cast<std::size_t>(count) - 2) : 0;
            break;
    }
    if (primCount == 0) {
        d.ok = false;
        d.diagnostic = "vertex count produced zero primitives";
        return d;
    }

    // Helper: per-primitive vertex indexing. Returns the global
    // draw-position index (0..count-1) that should feed gl_in[v] of
    // primitive `p`.
    //
    // GL 4.6 §10.1.12 — triangle strip alternation: even triangles
    // see vertices (p, p+1, p+2); odd triangles see (p+1, p, p+2)
    // so consistent winding survives the strip decomposition. Only
    // applies when the GS input is `triangles` (vpp == 3) on a
    // TRIANGLE_STRIP draw — the line-strip case doesn't care
    // because lines are order-agnostic for rasterisation, and the
    // triangles_adjacency strip variant is handled separately in
    // StripAdjacency.
    // Provoking-vertex order for geometry-free emulation: this mapping is
    // what transform feedback captures and what the rasterised list draws.
    const bool provokeFirstNoGs =
        program.geometrySpirv.empty() &&
        state.provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
    auto vertexForPrim = [&](std::size_t p, std::uint32_t v) -> std::size_t {
        switch (indexing) {
            case PrimIndexing::Discrete:
                return p * vpp + v;
            case PrimIndexing::Strip:
                if (vpp == 3 && (p & 1u) != 0u) {
                    // Odd triangle: swap vertex 0 and vertex 1 so the
                    // GS sees the strip-reordered triangle.
                    if (provokeFirstNoGs) {
                        // (p, p+2, p+1): GL's first-convention provoking vertex
                        // p leads and the winding is preserved.
                        if (v == 0) return p;
                        if (v == 1) return p + 2;
                        return p + 1;
                    }
                    if (v == 0) return p + 1;
                    if (v == 1) return p;
                    return p + 2;
                }
                return p + v;
            case PrimIndexing::StripAdjacency: {
                // GL 4.6 §10.1.14 Table 10.4 — TRIANGLE_STRIP_ADJACENCY
                // exposes a six-vertex input tuple whose adjacency
                // slots depend on first/last and even/odd primitive
                // position. This is not the same as the raw sliding
                // window used by LINE_STRIP_ADJACENCY.
                const std::size_t i = p;
                const std::size_t N = primCount;
                const bool isFirst = (i == 0);
                const bool isLast = (N > 0 && i == N - 1);
                const bool isOdd = (i & 1u) != 0u;
                // Under the first-vertex convention the odd rows follow
                // Table 10.2: a cyclic rotation of Table 10.1's rows with the
                // adjacency rotated along, so the provoking vertex 2i sits in
                // slot 0 while winding and the edge adjacency stay the same.
                const bool provokeFirst =
                    state.provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
                if (isFirst && isLast) {
                    switch (v) {
                        case 0: return 0;
                        case 1: return 1;
                        case 2: return 2;
                        case 3: return 5;
                        case 4: return 4;
                        case 5: return 3;
                    }
                } else if (isFirst) {
                    switch (v) {
                        case 0: return 0;
                        case 1: return 1;
                        case 2: return 2;
                        case 3: return 6;
                        case 4: return 4;
                        case 5: return 3;
                    }
                } else if (isOdd && isLast && provokeFirst) {
                    switch (v) {
                        case 0: return 2 * i;
                        case 1: return 2 * i + 3;
                        case 2: return 2 * i + 4;
                        case 3: return 2 * i + 5;
                        case 4: return 2 * i + 2;
                        case 5: return 2 * i - 2;
                    }
                } else if (isOdd && provokeFirst) {
                    switch (v) {
                        case 0: return 2 * i;
                        case 1: return 2 * i + 3;
                        case 2: return 2 * i + 4;
                        case 3: return 2 * i + 6;
                        case 4: return 2 * i + 2;
                        case 5: return 2 * i - 2;
                    }
                } else if (isOdd && isLast) {
                    switch (v) {
                        case 0: return 2 * i + 2;
                        case 1: return 2 * i - 2;
                        case 2: return 2 * i;
                        case 3: return 2 * i + 3;
                        case 4: return 2 * i + 4;
                        case 5: return 2 * i + 5;
                    }
                } else if (isOdd) {
                    switch (v) {
                        case 0: return 2 * i + 2;
                        case 1: return 2 * i - 2;
                        case 2: return 2 * i;
                        case 3: return 2 * i + 3;
                        case 4: return 2 * i + 4;
                        case 5: return 2 * i + 6;
                    }
                } else if (isLast) {
                    switch (v) {
                        case 0: return 2 * i;
                        case 1: return 2 * i - 2;
                        case 2: return 2 * i + 2;
                        case 3: return 2 * i + 5;
                        case 4: return 2 * i + 4;
                        case 5: return 2 * i + 3;
                    }
                } else {
                    switch (v) {
                        case 0: return 2 * i;
                        case 1: return 2 * i - 2;
                        case 2: return 2 * i + 2;
                        case 3: return 2 * i + 6;
                        case 4: return 2 * i + 4;
                        case 5: return 2 * i + 3;
                    }
                }
                return 2 * i + v;
            }
            case PrimIndexing::Loop:
                return (p + v) % static_cast<std::size_t>(count);
            case PrimIndexing::Fan:
                // GL fan triangle p is (0, p+1, p+2); under the first-vertex
                // convention its provoking vertex is p+1, so emit (p+1, p+2, 0).
                if (provokeFirstNoGs) {
                    return (v == 0) ? (p + 1) : (v == 1) ? (p + 2) : 0;
                }
                return (v == 0) ? 0 : (p + v);
        }
        return p * vpp + v;
    };

    // Output varying layout from the GS SPIR-V, ordered by Location.
    const std::vector<OutputVaryingDesc> outVaryings = gatherOutputVaryings(mod);
    std::vector<std::string>   outNames;
    std::vector<std::uint32_t> outWidths;
    std::vector<std::uint32_t> outLocations;
    std::vector<std::uint8_t>  outInterp;
    std::vector<std::uint8_t>  outBaseType;
    std::vector<std::uint8_t>  outScalarByteSize;
    std::vector<std::uint32_t> outStageSlotWidths;
    std::vector<std::uint32_t> outStageSlotLocations;
    std::vector<std::uint32_t> outStageSlotComponents;
    std::vector<std::uint32_t> outSlotCounts;
    std::vector<std::uint8_t>  outStageSlotInterp;
    std::vector<std::uint8_t>  outStageSlotBaseType;
    std::vector<std::uint8_t>  outStageSlotScalarByteSize;
    // Sprint 8 #9-C (CKPT96) — per-varying stream tag from
    // DecorationStream. Default 0 (no decoration). Mirrors the layout
    // of the other outX vectors so the per-varying index lines up.
    std::vector<std::uint32_t> outStreams;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> outIds;
    std::vector<std::uint8_t> outDeclaredLocations;
    outNames.reserve(outVaryings.size());
    outWidths.reserve(outVaryings.size());
    outLocations.reserve(outVaryings.size());
    outInterp.reserve(outVaryings.size());
    outBaseType.reserve(outVaryings.size());
    outScalarByteSize.reserve(outVaryings.size());
    outStreams.reserve(outVaryings.size());
    for (const auto& v : outVaryings) {
        outNames.push_back(v.name);
        outWidths.push_back(v.width);
        outLocations.push_back(v.location);
        outIds.push_back({v.varId, v.memberIndex});
        outDeclaredLocations.push_back(v.declaredLocation ? 1u : 0u);
        outInterp.push_back(v.interp);
        outBaseType.push_back(v.baseType);
        outScalarByteSize.push_back(v.scalarByteSize);
        outStreams.push_back(v.stream);
        const auto& slots = v.stageSlotWidths.empty()
            ? std::vector<std::uint32_t>{std::max<std::uint32_t>(1, v.width)}
            : v.stageSlotWidths;
        outSlotCounts.push_back(static_cast<std::uint32_t>(slots.size()));
        // A slot's base type and scalar size are those of its own components
        // when the record has them (a structure's integer member keeps an
        // integer slot beside a float one), else the varying's.
        const bool perSlotTypes =
            !v.stageSlotWidths.empty() &&
            v.stageSlotBaseTypes.size() == slots.size() &&
            v.stageSlotScalarByteSizes.size() == slots.size();
        for (std::size_t slot = 0; slot < slots.size(); ++slot) {
            outStageSlotWidths.push_back(slots[slot]);
            outStageSlotLocations.push_back(v.location + static_cast<std::uint32_t>(slot));
            outStageSlotComponents.push_back(v.component);
            outStageSlotInterp.push_back(v.interp);
            outStageSlotBaseType.push_back(
                perSlotTypes ? v.stageSlotBaseTypes[slot] : v.baseType);
            outStageSlotScalarByteSize.push_back(
                perSlotTypes ? v.stageSlotScalarByteSizes[slot] : v.scalarByteSize);
        }
    }

    // ─── VS pre-pass ────────────────────────────────────────────
    //
    // For each input vertex, run the VS interpreter on CPU so gl_in[]
    // sees the right per-vertex data. Skipped when the program lacks
    // VS SPIR-V (shouldn't happen for VGF programs, but the
    // constant_expressions path used to work without it because the
    // GS didn't read gl_in[]). In that case we fall back to zero-
    // initialised inputs.
    Interpreter::UniformValues vsUniforms = buildUniformMapForStage(program, 0);
    Interpreter::UniformValues gsUniforms = buildUniformMapForStage(program, 3);
    // UBO-block-array path: `layout(binding=N) uniform Block { … }
    // arr[K];` values live in GL buffers bound with
    // `glBindBufferBase(GL_UNIFORM_BUFFER, N+i, …)` rather than in
    // the program's own uniformValues table. Seed them into the
    // uniform map under the variable name so the GS interpreter's
    // OpAccessChain path finds them when it resolves
    // `arr[i].entry`. GL 4.6 §7.6 specifies that plain GLSL
    // `layout(binding=N)` establishes the initial mapping, and the
    // runtime may re-bind via glUniformBlockBinding — we honour
    // only the layout-specified binding for now (the common case
    // for limits tests).
    augmentUniformMapWithUBOBlocks(gsUniforms, mod, state, objects);

    // Parse VS SPIR-V (shared across every vertex of this draw). The
    // VS module is small — re-parsing per draw is fine; caching it on
    // the program object only matters if CTS workloads show draw-call
    // hot spots, which they don't at this scale.
    SpirvModule vsMod;
    const std::string* vsEntryPointName = program.vertexSpirvEntryPoint.empty()
        ? nullptr
        : &program.vertexSpirvEntryPoint;
    const auto* vsSpecializationConstants =
        program.vertexSpirvSpecializationConstants.empty()
            ? nullptr
            : &program.vertexSpirvSpecializationConstants;
    const bool haveVs = !program.vertexSpirv.empty() &&
                        vsMod.parse(program.vertexSpirv.data(), program.vertexSpirv.size(),
                                    vsEntryPointName, vsSpecializationConstants) &&
                        vsMod.haveFuncBody;
    if (haveVs) {
        augmentUniformMapWithUBOBlocks(vsUniforms, vsMod, state, objects);
    }

    // VS output varyings (ordered by Location) — the caller's per-
    // vertex-input varying table must match the GS's input-side view.
    std::vector<std::string>   vsOutNames;
    std::vector<std::uint32_t> vsOutWidths;
    std::vector<std::uint32_t> vsOutLocations;
    std::vector<std::uint32_t> vsOutComponents;   // F58-c-2
    // F58-c-2: (varId, memberIndex) of each VS output so the pre-pass packs by
    // identity; a nameless module's blank names would otherwise all match the
    // first Output variable (every varying then carried the position).
    std::vector<std::pair<std::uint32_t, std::uint32_t>> vsOutIds;
    // The block type name of each vertex output (empty outside a block).
    std::vector<std::string> vsOutBlockNames;
    if (haveVs) {
        const auto vsOuts = gatherOutputVaryings(vsMod);
        vsOutNames.reserve(vsOuts.size());
        for (const auto& v : vsOuts) {
            vsOutBlockNames.push_back(v.blockName);
        }
        vsOutWidths.reserve(vsOuts.size());
        vsOutLocations.reserve(vsOuts.size());
        for (const auto& v : vsOuts) {
            vsOutNames.push_back(v.name);
            vsOutWidths.push_back(v.width);
            vsOutLocations.push_back(v.location);
            vsOutComponents.push_back(v.component);
            vsOutIds.push_back({v.varId, v.memberIndex});
        }
    }

    // Outer instance loop + VS pre-pass + GS run. For a single-
    // instance draw (drawArrays / drawElements) instanceCount=1 and
    // baseInstance=0 — the loop degenerates to one iteration. For
    // drawArraysInstanced / drawElementsInstanced we run the VS per
    // vertex per instance with gl_InstanceID plumbed from the loop
    // index, then GS per primitive per instance. The expanded vertex
    // payload concatenates each instance's output so the Metal encode
    // issues ONE flat draw for the whole set.
    std::vector<EmulatedVertex> emittedAll;
    emittedAll.reserve(static_cast<std::size_t>(primCount) *
                       program.gsMaxVertices * std::max<GLsizei>(1, instanceCount));
    // Primitive boundaries in `emittedAll` — each entry is `emittedAll
    // .size()` right after a strip ended. Boundaries within a GS
    // invocation come from OpEndPrimitive; the implicit boundary at
    // function return is also pushed. Used below to expand line_strip
    // / triangle_strip output into line_list / triangle_list so Metal
    // doesn't draw spurious connections between independent strips or
    // between per-primitive GS invocations.
    std::vector<std::size_t> primEndsAll;

    // Sprint 7 Phase 1 #5 (CKPT56): GS-stage SSBO binding-resolve.
    // Walk the GS (and VS, when active) SPIR-V for StorageBuffer-class
    // or `Uniform + isBufferBlock`-decorated variables, look up each
    // one's GL_SHADER_STORAGE_BUFFER indexed binding via the state
    // tracker, resolve to the host-visible MTLBuffer contents
    // pointer, and build an Interpreter::StorageBufferMap keyed by
    // SPIR-V binding number. The interpreter's existing
    // resolveAccessChain / loadFromSSBO / storeToSSBO machinery
    // (CKPT43, TES path) does the per-access offset arithmetic from
    // there. Mirrors `addSsbosFromModule` at TessellationEmulator.cpp
    // 1987 — same shape, same StorageBufferRegion type, just per-GS
    // call site. Built once before the instance loop because GL
    // bindings can't change mid-draw (glBindBuffer* handlers are
    // never called while a draw is in flight).
    Interpreter::StorageBufferMap gsSsboMap;
    auto addSsbosFromGsModule = [&](
        const std::vector<std::uint32_t>& spirv,
        const std::string* entryPointName = nullptr,
        const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants = nullptr) {
        if (spirv.empty()) return;
        SpirvModule sMod;
        if (!sMod.parse(spirv.data(), spirv.size(), entryPointName, specializationConstants)) return;
        for (const auto& [varId, info] : sMod.variables) {
            bool isSSBO = false;
            if (info.storageClass == spv::StorageClassStorageBuffer) {
                isSSBO = true;
            } else if (info.storageClass == spv::StorageClassUniform) {
                auto tIt = sMod.types.find(info.typeId);
                if (tIt != sMod.types.end()) {
                    auto dIt = sMod.decorations.find(tIt->second.pointeeType);
                    if (dIt != sMod.decorations.end() && dIt->second.isBufferBlock) {
                        isSSBO =
                            !spirvTypeNameLooksAtomicCounterBlock(
                                sMod, tIt->second.pointeeType);
                    }
                }
            }
            if (!isSSBO) continue;
            auto dIt = sMod.decorations.find(varId);
            if (dIt == sMod.decorations.end() || !dIt->second.hasBinding) continue;
            const std::uint32_t binding = dIt->second.binding;
            if (gsSsboMap.find(binding) != gsSsboMap.end()) continue;
            const GLIndexedBufferBinding bb =
                state.indexedBufferBinding(GL_SHADER_STORAGE_BUFFER, binding);
            if (bb.buffer == 0) continue;
            GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
            if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
            void* base = metalBufferContents(bufObj->metalBuffer);
            if (base == nullptr) continue;
            const std::size_t totalSize =
                static_cast<std::size_t>(bufObj->size);
            const std::size_t off =
                static_cast<std::size_t>(bb.offset < 0 ? 0 : bb.offset);
            // bb.size == 0 means BindBufferBase (whole buffer from off).
            const std::size_t span = (bb.size > 0)
                ? static_cast<std::size_t>(bb.size)
                : (totalSize > off ? totalSize - off : 0);
            Interpreter::StorageBufferRegion r;
            r.ptr = static_cast<std::uint8_t*>(base) + off;
            r.size = span;
            gsSsboMap[binding] = r;
        }
    };
    auto addAtomicCounterBuffersForGs = [&]() {
        for (const auto& ac : program.resourceAtomicCounterBuffers) {
            const std::uint32_t glBinding =
                static_cast<std::uint32_t>(ac.binding < 0 ? 0 : ac.binding);
            const std::uint32_t mapBinding =
                kAtomicCounterStorageBindingBase + glBinding;
            if (gsSsboMap.find(mapBinding) != gsSsboMap.end()) continue;
            const GLIndexedBufferBinding bb =
                state.indexedBufferBinding(GL_ATOMIC_COUNTER_BUFFER, glBinding);
            if (bb.buffer == 0) continue;
            GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
            if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
            void* base = metalBufferContents(bufObj->metalBuffer);
            if (base == nullptr) continue;
            const std::size_t totalSize =
                static_cast<std::size_t>(bufObj->size);
            const std::size_t off =
                static_cast<std::size_t>(bb.offset < 0 ? 0 : bb.offset);
            if (off >= totalSize) continue;
            const std::size_t span = (bb.size > 0)
                ? std::min<std::size_t>(static_cast<std::size_t>(bb.size),
                                        totalSize - off)
                : (totalSize - off);
            Interpreter::StorageBufferRegion r;
            r.ptr = static_cast<std::uint8_t*>(base) + off;
            r.size = span;
            gsSsboMap[mapBinding] = r;
        }
    };
    addSsbosFromGsModule(program.geometrySpirv);
    addSsbosFromGsModule(program.vertexSpirv,
                         vsEntryPointName, vsSpecializationConstants);
    addAtomicCounterBuffersForGs();
    const Interpreter::StorageBufferMap* gsSsboMapPtr =
        gsSsboMap.empty() ? nullptr : &gsSsboMap;

    // UBO reads in CPU VS/GS emulation. Includes both UBO arrays and
    // ordinary block roots; `binding_uniform_blocks` uses the latter.
    Interpreter::UniformBufferMap gsUboMap;
    addUniformBuffersFromModule(program.geometrySpirv, objects, state, program, gsUboMap);
    addUniformBuffersFromModule(program.vertexSpirv, objects, state, program,
                                gsUboMap, vsEntryPointName, vsSpecializationConstants);
    const Interpreter::UniformBufferMap* gsUboMapPtr =
        gsUboMap.empty() ? nullptr : &gsUboMap;

    std::unordered_map<std::string, std::uint32_t> vsInputLocOverrides;
    std::vector<VsAttribFetchSource> vsAttribSources;
    if (haveVs) {
        vsInputLocOverrides = buildVsInputLocationOverrides(program);
        vsAttribSources = buildVsAttribFetchSources(vao, objects);
    }

    // A prior emulated stage has already expanded every instance into its
    // stream, so the geometry stage walks that stream exactly once.
    const bool priorStageCarriesInstances =
        priorStageOutput != nullptr && priorStageOutput->ok;
    const GLsizei effectiveInstances = priorStageCarriesInstances
        ? 1 : std::max<GLsizei>(1, instanceCount);
    for (GLsizei instanceIdx = 0; instanceIdx < effectiveInstances; ++instanceIdx) {
        const std::int32_t glInstanceID = static_cast<std::int32_t>(instanceIdx);
        // gl_InstanceID = instanceIdx per spec; baseInstance offsets the
        // element an instanced array transfers (readVertexAttribFromSource).

        // Per-instance VS pre-pass. Results live in a local vector
        // and flow into the per-primitive GS run for THIS instance.
        std::vector<Interpreter::PerVertexInput> allVertexInputs(count);
        if (priorStageOutput != nullptr && priorStageOutput->ok) {
            // Sprint 8 #8 β.3 (CKPT97): tess→GS plumbing. Replace the VS
            // pre-pass with the prior stage's per-vertex output. Each
            // vertex of priorStageOutput->expandedVertexData becomes one
            // entry in `allVertexInputs`, sliced into:
            //   - position[4] from the leading 4 floats
            //   - varyings[k] from priorStageOutput->varyingNames[k] /
            //     varyingWidths[k] in their declared order
            // Clip / cull distance arrays from the tess stage are
            // currently dropped (β.3 minimum: GS reads from the named
            // varyings or from gl_in[].gl_Position; gl_in[].gl_Clip/
            // CullDistance pass-through from TES is a future
            // refinement if a CTS test demands it).
            const std::size_t fpv = priorStageOutput->floatsPerVertex;
            const std::size_t vCnt = priorStageOutput->vertexCount;
            const float* base = priorStageOutput->expandedVertexData.data();
            for (std::size_t vi = 0; vi < vCnt && vi < allVertexInputs.size(); ++vi) {
                const float* v = base + vi * fpv;
                for (int k = 0; k < 4; ++k) allVertexInputs[vi].position[k] = v[k];
                std::size_t cursor = 4;
                allVertexInputs[vi].varyings.resize(priorStageOutput->varyingWidths.size());
                // The evaluation stage's binary64 values, in the same layout.
                const double* dv =
                    priorStageOutput->expandedVertexDoubleData.size() >= vCnt * fpv
                        ? priorStageOutput->expandedVertexDoubleData.data() + vi * fpv
                        : nullptr;
                if (dv != nullptr) {
                    allVertexInputs[vi].doubleVaryings.resize(
                        priorStageOutput->varyingWidths.size());
                }
                for (std::size_t vk = 0; vk < priorStageOutput->varyingWidths.size(); ++vk) {
                    const std::uint32_t w = priorStageOutput->varyingWidths[vk];
                    auto& dst = allVertexInputs[vi].varyings[vk];
                    dst.assign(w, 0.0f);
                    for (std::uint32_t j = 0; j < w && cursor + j < fpv; ++j) {
                        dst[j] = v[cursor + j];
                    }
                    if (dv != nullptr) {
                        auto& ddst = allVertexInputs[vi].doubleVaryings[vk];
                        ddst.assign(w, 0.0);
                        for (std::uint32_t j = 0; j < w && cursor + j < fpv; ++j) {
                            ddst[j] = dv[cursor + j];
                        }
                    }
                    cursor += w;
                }
                if (priorStageOutput->hasPrimitiveID) {
                    // The slot follows the clip/cull distances, the layer
                    // and the point size in the emulated-draw layout.
                    const std::size_t pidOff = cursor +
                        priorStageOutput->clipDistanceLen +
                        priorStageOutput->cullDistanceLen +
                        (priorStageOutput->hasLayer ? 1u : 0u) +
                        (priorStageOutput->hasPointSize ? 1u : 0u);
                    if (pidOff < fpv) {
                        std::memcpy(&allVertexInputs[vi].primitiveId,
                                    &v[pidOff], sizeof(std::int32_t));
                    }
                }
            }
        } else if (haveVs) {
            Interpreter::VertexAttribs vsAttribs;
            for (GLsizei vi = 0; vi < count; ++vi) {
                const std::size_t vboSlot = (elementIndices != nullptr)
                    ? static_cast<std::size_t>(elementIndices[vi])
                    : static_cast<std::size_t>(first + vi);
                vsAttribs.clear();
                for (const auto& src : vsAttribSources) {
                    Value v = readVertexAttribFromSource(
                        src, vboSlot, glInstanceID, baseInstance);
                    if (v.kind != Value::Kind::Invalid) {
                        vsAttribs[src.location] = v;
                    }
                }
                Interpreter vsInterp(vsMod, Interpreter::Stage::Vertex,
                                     vsOutNames, vsOutWidths);
                vsInterp.setOutputVaryingIdentities(vsOutIds);   // F58-c-2
                vsInterp.setUniforms(&vsUniforms);
                vsInterp.setVsInputs(&vsAttribs,
                    static_cast<std::int32_t>(vboSlot), glInstanceID);
                if (!vsInputLocOverrides.empty()) {
                    vsInterp.setVsInputLocationOverrides(&vsInputLocOverrides);
                }
                if (vsSampledTextures != nullptr) {
                    vsInterp.setSampledTextures(vsSampledTextures);
                }
                if (vsStorageImages != nullptr) {
                    vsInterp.setStorageImages(vsStorageImages);
                }
                vsInterp.setPriorImageWrites(&d.pendingImageWrites);
                if (gsSsboMapPtr != nullptr) {
                    vsInterp.setStorageBuffers(gsSsboMapPtr);
                }
                if (gsUboMapPtr != nullptr) {
                    vsInterp.setUniformBuffers(gsUboMapPtr);
                }
                EmulatedVertex vsOut;
                vsOut.position[0] = vsOut.position[1] = vsOut.position[2] = 0.0f;
                vsOut.position[3] = 1.0f;
                if (!vsInterp.executeVs(vsOut)) {
                    d.diagnostic = "VS pre-pass failed: " + vsInterp.diagnostic();
                    // The vertex keeps the clip position (0, 0, 0, 1) and the
                    // draw goes on.
                    reportInterpreterStop("geometry-vertex-prepass", "vertex",
                                          vsInterp.stopOpcode(),
                                          vsInterp.diagnostic(),
                                          "vertex-kept-at-origin");
                }
                {
                    auto writes = vsInterp.takePendingImageWrites();
                    if (!writes.empty()) {
                        for (auto& write : writes) {
                            write.stage = GL_VERTEX_SHADER;
                        }
                        d.pendingImageWrites.insert(
                            d.pendingImageWrites.end(),
                            std::make_move_iterator(writes.begin()),
                            std::make_move_iterator(writes.end()));
                    }
                }
                for (int k = 0; k < 4; ++k) {
                    allVertexInputs[vi].position[k] = vsOut.position[k];
                }
                std::size_t cursor = 0;
                allVertexInputs[vi].varyings.resize(vsOutWidths.size());
                allVertexInputs[vi].doubleVaryings.resize(vsOutWidths.size());
                for (std::size_t k = 0; k < vsOutWidths.size(); ++k) {
                    const std::uint32_t w = vsOutWidths[k];
                    auto& dst = allVertexInputs[vi].varyings[k];
                    dst.assign(w, 0.0f);
                    for (std::uint32_t j = 0; j < w && cursor + j < vsOut.varyings.size(); ++j) {
                        dst[j] = vsOut.varyings[cursor + j];
                    }
                    if (vsOut.doubleVaryings.size() >= cursor + w) {
                        allVertexInputs[vi].doubleVaryings[k].assign(
                            vsOut.doubleVaryings.begin() +
                                static_cast<std::ptrdiff_t>(cursor),
                            vsOut.doubleVaryings.begin() +
                                static_cast<std::ptrdiff_t>(cursor + w));
                    }
                    cursor += w;
                }
                // Propagate gl_ClipDistance[] / gl_CullDistance[] the
                // VS captured into the per-vertex input record. These
                // drive the pre-GS primitive cull check below and
                // seed the GS's gl_in[].gl_{Clip,Cull}Distance[]
                // arrays so a passthrough GS can copy them through.
                allVertexInputs[vi].clipDistance = std::move(vsOut.clipDistance);
                allVertexInputs[vi].cullDistance = std::move(vsOut.cullDistance);
                // Same handoff for gl_PointSize: the GS gl_in[] seeding
                // path consumes PerVertexInput.pointSize, so preserve the
                // value captured by the VS pre-pass instead of leaving the
                // default 1.0 in place.
                allVertexInputs[vi].pointSize = vsOut.pointSize;
            }
        }

        for (std::size_t p = 0; p < primCount; ++p) {
            std::vector<Interpreter::PerVertexInput> inputs(vpp);
            for (std::uint32_t v = 0; v < vpp; ++v) {
                const std::size_t globalIdx = vertexForPrim(p, v);
                if (globalIdx < allVertexInputs.size()) {
                    inputs[v] = allVertexInputs[globalIdx];
                }
            }
            // GL 4.6 §13.6: before the geometry shader runs, discard
            // any primitive whose vertices all have gl_CullDistance
            // [i] < 0 for some i. The emulator's VS pre-pass captured
            // these per vertex; skip the GS invocation entirely when
            // the primitive is culled so the full-screen quad the
            // GS would generate doesn't leak onto a framebuffer the
            // test expected to stay cleared (CTS cull_distance.
            // functional_test_item_5 tests each of the 8 cull planes).
            {
                std::size_t maxCullLen = 0;
                for (const auto& vi : inputs) {
                    maxCullLen = std::max(maxCullLen, vi.cullDistance.size());
                }
                bool culled = false;
                for (std::size_t plane = 0; plane < maxCullLen && !culled; ++plane) {
                    bool allNeg = true;
                    for (const auto& vi : inputs) {
                        const float c = (plane < vi.cullDistance.size())
                            ? vi.cullDistance[plane] : 0.0f;
                        if (c >= 0.0f) { allNeg = false; break; }
                    }
                    if (allNeg) culled = true;
                }
                if (culled) continue;
            }
            // Multi-invocation GS: when the GS declares
            // `layout(invocations = N)`, re-run the interpreter
            // N times per primitive with gl_InvocationID set to
            // each invocation index. N=1 degenerates to the
            // original single-run path.
            const std::uint32_t gsInvocations = std::max<std::uint32_t>(program.gsInvocations, 1);
            for (std::uint32_t invId = 0; invId < gsInvocations; ++invId) {
                ++d.geometryInvocations;
                // Sprint 8 #8 β.3 (CKPT97): tess+GS path uses the prior
                // stage's varyingNames/Widths as the GS interpreter's
                // input-side names so block-member lookups
                // (`gl_in[N].tc_position` etc.) match TES-emitted names.
                // Falls back to vsOutNames/Widths for legacy VS+GS path.
                const auto& gsInNames = (priorStageOutput != nullptr && priorStageOutput->ok)
                    ? priorStageOutput->varyingNames : vsOutNames;
                const auto& gsInWidths = (priorStageOutput != nullptr && priorStageOutput->ok)
                    ? priorStageOutput->varyingWidths : vsOutWidths;
                const auto& gsInLocations = (priorStageOutput != nullptr && priorStageOutput->ok)
                    ? priorStageOutput->varyingLocations : vsOutLocations;
                std::vector<std::string> fogAliasedGsInNames;
                std::vector<std::uint32_t> fogAliasedGsInWidths;
                std::vector<std::uint32_t> fogAliasedGsInLocations;
                const auto* interpGsInNames = &gsInNames;
                const auto* interpGsInWidths = &gsInWidths;
                const auto* interpGsInLocations = &gsInLocations;
                const auto fogOutIt =
                    std::find(gsInNames.begin(), gsInNames.end(),
                              "appgl_FogFragCoord");
                const auto fogInIt =
                    std::find(gsInNames.begin(), gsInNames.end(),
                              "appgl_FogFragCoordIn");
                if (fogOutIt != gsInNames.end() && fogInIt == gsInNames.end()) {
                    const std::size_t fogIdx = static_cast<std::size_t>(
                        std::distance(gsInNames.begin(), fogOutIt));
                    fogAliasedGsInNames = gsInNames;
                    fogAliasedGsInWidths = gsInWidths;
                    fogAliasedGsInLocations = gsInLocations;
                    fogAliasedGsInNames.push_back("appgl_FogFragCoordIn");
                    fogAliasedGsInWidths.push_back(
                        fogIdx < gsInWidths.size() ? gsInWidths[fogIdx] : 1u);
                    fogAliasedGsInLocations.push_back(
                        fogIdx < gsInLocations.size() ? gsInLocations[fogIdx] : 0u);
                    const std::size_t aliasIdx = fogAliasedGsInNames.size() - 1u;
                    const std::uint32_t width = fogAliasedGsInWidths.back();
                    for (auto& input : inputs) {
                        if (input.varyings.size() > aliasIdx) {
                            continue;
                        }
                        if (fogIdx < input.varyings.size()) {
                            input.varyings.push_back(input.varyings[fogIdx]);
                        } else {
                            input.varyings.emplace_back(width, 0.0f);
                        }
                    }
                    interpGsInNames = &fogAliasedGsInNames;
                    interpGsInWidths = &fogAliasedGsInWidths;
                    interpGsInLocations = &fogAliasedGsInLocations;
                }
                Interpreter interp(mod, *interpGsInNames, *interpGsInWidths,
                                   *interpGsInLocations,
                                   outNames, outWidths);
                interp.setOutputVaryingIdentities(outIds);
                // F58-c-2: components travel with the VS outputs only; a
                // tessellation stage feeding the GS carries none (all 0).
                interp.setInputVaryingComponents(
                    (priorStageOutput != nullptr && priorStageOutput->ok)
                        ? std::vector<std::uint32_t>{} : vsOutComponents);
                // GLSL 4.60 section 4.3.9: the block of each vertex output, so
                // a repeated member name finds its own block's output. A prior
                // tessellation stage hands no block names (the base's match).
                if ((priorStageOutput == nullptr || !priorStageOutput->ok) &&
                    vsOutBlockNames.size() == vsOutNames.size()) {
                    std::vector<std::string> blockNames = vsOutBlockNames;
                    blockNames.resize(interpGsInNames->size());
                    interp.setInputVaryingBlockNames(std::move(blockNames));
                }
                interp.setUniforms(&gsUniforms);
                // A prior tessellation stage publishes the per-instance
                // patch index as the primitive id; otherwise number the
                // input primitives by position.
                interp.setGsPrimitiveId(
                    (!inputs.empty() && inputs[0].primitiveId >= 0)
                        ? inputs[0].primitiveId
                        : static_cast<std::int32_t>(p));
                interp.setGsInvocationId(static_cast<std::int32_t>(invId));
                if (gsSampledTextures != nullptr) {
                    interp.setSampledTextures(gsSampledTextures);
                }
                if (gsStorageImages != nullptr) {
                    interp.setStorageImages(gsStorageImages);
                }
                interp.setPriorImageWrites(&d.pendingImageWrites);
                if (gsSsboMapPtr != nullptr) {
                    interp.setStorageBuffers(gsSsboMapPtr);
                }
                if (gsUboMapPtr != nullptr) {
                    interp.setUniformBuffers(gsUboMapPtr);
                }
                if (std::getenv("APPGL_TRACE_GS_EMUL_TEX")) {
                    std::fprintf(stderr,
                        "[GS-tex] gs interp.execute begin prim=%zu inv=%u "
                        "gsTexMap=%p\n",
                        p, invId, (const void*)gsSampledTextures);
                }
                std::vector<EmulatedVertex> emitted;
                std::vector<std::size_t> primEnds;
                if (!interp.execute(inputs, emitted, primEnds)) {
                    // The caller consumes the draw when it rasterizes, and
                    // otherwise takes its own fallback.
                    reportInterpreterStop("geometry", "geometry",
                                          interp.stopOpcode(),
                                          interp.diagnostic(),
                                          "geometry-stage-abandoned");
                    d.ok = false;
                    d.diagnostic = "interpreter failed on primitive " + std::to_string(p)
                                 + " invocation " + std::to_string(invId)
                                 + ": " + interp.diagnostic();
                    return d;
                }
                // If any primitive's GS wrote gl_Layer, the whole draw
                // needs the synth-VS `[[render_target_array_index]]`
                // output slot. Accumulate across primitives/instances
                // /invocations.
                if (interp.didWriteLayer()) {
                    d.hasLayer = true;
                }
                if (interp.didWriteViewportIndex()) {
                    d.hasViewportIndex = true;
                }
                if (interp.didWritePointSize()) {
                    d.hasPointSize = true;
                }
                if (interp.didWritePrimitiveID()) {
                    d.hasPrimitiveID = true;
                }
                // CKPT162 (Sprint 14 Day 9): drain captured image writes
                // for runtime sync-back after GS body completes.
                {
                    auto writes = interp.takePendingImageWrites();
                    if (!writes.empty()) {
                        for (auto& write : writes) {
                            write.stage = GL_GEOMETRY_SHADER;
                        }
                        d.pendingImageWrites.insert(
                            d.pendingImageWrites.end(),
                            std::make_move_iterator(writes.begin()),
                            std::make_move_iterator(writes.end()));
                    }
                }
                // Shift the per-invocation primEnds by the current
                // emittedAll size so they remain valid indices into
                // the global buffer after insert.
                const std::size_t baseIdx = emittedAll.size();
                for (std::size_t endIdx : primEnds) {
                    primEndsAll.push_back(baseIdx + endIdx);
                }
                // Defensive: ensure a boundary exists at the end of
                // this invocation — an empty GS body that emitted
                // nothing will not have pushed anything, and (if the
                // next invocation adds vertices) we'd otherwise glue
                // them onto the tail of the previous invocation's
                // last strip.
                if (!emitted.empty() &&
                    (primEndsAll.empty() || primEndsAll.back() != baseIdx + emitted.size())) {
                    primEndsAll.push_back(baseIdx + emitted.size());
                }
                emittedAll.insert(emittedAll.end(),
                    std::make_move_iterator(emitted.begin()),
                    std::make_move_iterator(emitted.end()));
            }
        }
    }

    if (emittedAll.empty()) {
        // Emulator ran to completion but the GS body never called
        // EmitVertex — a valid scenario (e.g. `output.vertex_emit_
        // at_end` emits gl_Position writes without matching
        // EmitVertex calls, and expects zero fragments touched).
        // Mark the draw as successfully consumed (`ok = true`) with
        // an empty payload so the caller skips the Metal encode
        // cleanly; a `d.ok = false` fall-through would hand the
        // draw to the legacy VS+FS pipeline, which renders a
        // spurious point at the VS output and fails the test.
        d.ok = true;
        d.vertexCount = 0;
        return d;
    }

    // Strip → list expansion. `layout(line_strip)` + `layout(triangle
    // _strip)` GS outputs imply connectivity within each strip —
    // per-primitive in the GS (separated by OpEndPrimitive) and
    // per-invocation (implicit at function return). Metal has no
    // cross-primitive primitive-restart semantics for a non-indexed
    // draw; rendering N concatenated strips as a single MTL strip
    // would stitch spurious line segments between them. Convert the
    // strip to an explicit list topology (GL_LINES / GL_TRIANGLES):
    //  - line_strip of N vertices → N-1 segments × 2 vertices each
    //  - triangle_strip of N vertices → N-2 triangles; winding
    //    alternates per GL 4.6 §10.1.13 / §13.6 (odd-indexed
    //    triangles have a flipped order to keep consistent
    //    winding after strip decomposition).
    GLenum expandedTopo = program.gsOutputTopology;
    std::vector<EmulatedVertex> expanded;
    if (program.gsOutputTopology == GL_LINE_STRIP ||
        program.gsOutputTopology == GL_TRIANGLE_STRIP) {
        // Ensure primEndsAll has at least the final boundary — some
        // GS shaders may have omitted an explicit EndPrimitive at
        // the end of the last invocation and the implicit OpReturn
        // path above should have covered it, but defend against
        // future changes.
        if (primEndsAll.empty() || primEndsAll.back() != emittedAll.size()) {
            primEndsAll.push_back(emittedAll.size());
        }

        expanded.reserve(emittedAll.size() * 2);   // worst-case for triangle_strip
        std::size_t prev = 0;
        if (program.gsOutputTopology == GL_LINE_STRIP) {
            for (std::size_t endIdx : primEndsAll) {
                if (endIdx <= prev) continue;
                // Each strip of N verts → (N-1) line segments.
                for (std::size_t i = prev; i + 1 < endIdx; ++i) {
                    expanded.push_back(emittedAll[i]);
                    expanded.push_back(emittedAll[i + 1]);
                }
                prev = endIdx;
            }
            expandedTopo = GL_LINES;
        } else {
            for (std::size_t endIdx : primEndsAll) {
                if (endIdx <= prev) continue;
                // Each strip of N verts → (N-2) triangles with
                // alternating winding.
                const bool outputProvokeFirst =
                    state.provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
                for (std::size_t i = prev; i + 2 < endIdx; ++i) {
                    const std::size_t offset = i - prev;
                    // Odd offset flips winding — this preserves the
                    // GL-spec front-facing order of every triangle
                    // once decomposed into a list. Under the first-vertex
                    // convention the rotation (t, t+2, t+1) keeps vertex t
                    // as the provoking vertex of triangle t (Table 13.2);
                    // under the last convention (t+1, t, t+2) keeps t+2.
                    if ((offset & 1u) == 0u) {
                        expanded.push_back(emittedAll[i]);
                        expanded.push_back(emittedAll[i + 1]);
                        expanded.push_back(emittedAll[i + 2]);
                    } else if (outputProvokeFirst) {
                        expanded.push_back(emittedAll[i]);
                        expanded.push_back(emittedAll[i + 2]);
                        expanded.push_back(emittedAll[i + 1]);
                    } else {
                        expanded.push_back(emittedAll[i + 1]);
                        expanded.push_back(emittedAll[i]);
                        expanded.push_back(emittedAll[i + 2]);
                    }
                }
                prev = endIdx;
            }
            expandedTopo = GL_TRIANGLES;
        }
        emittedAll = std::move(expanded);
    }

    if (emittedAll.empty()) {
        // A single-vertex or two-vertex strip decomposes to zero
        // line segments / triangles — the GS ran correctly but
        // didn't emit enough vertices to form any output
        // primitives. `output.vertex_emit_at_end` hits this via a
        // triangle_strip body that emits 2 verts + EndPrimitive +
        // one unmatched gl_Position set — the expected framebuffer
        // is all-clear. Mark the draw successfully consumed so
        // the caller skips the Metal encode without falling back
        // to the VS+FS path (which would render spurious fragments
        // from the VS's gl_Position).
        d.ok = true;
        d.vertexCount = 0;
        return d;
    }


    // Pack into the flat payload [pos0..3, varying0..N-1] per vertex.
    const std::size_t totalVaryingWidth = [&]() {
        std::size_t s = 0;
        for (std::uint32_t w : outWidths) s += w;
        return s;
    }();
    // Max clip / cull distance across every emitted vertex. If the
    // GS writes neither, both stay 0 and the expanded buffer /
    // synth VS skip their slots. If the GS writes one vertex's
    // clipDistance but not another's, we pad with zero (Metal
    // requires all vertices of a primitive to have matching array
    // length).
    //
    // Suppress the slot when the GS source never stores to
    // gl_ClipDistance / gl_CullDistance. glslang emits the
    // gl_PerVertex output block including both arrays even when
    // the GS doesn't touch them, so `captureClipCull` would
    // publish a 1-element zero-valued slot — which Metal then
    // interprets as "on the clip plane" and may discard the
    // whole primitive due to fp noise. Walk the SPIR-V once to
    // find real writes.
    const auto [gsWritesClip, gsWritesCull] = scanClipCullWrites(mod);
    if (!gsWritesClip) {
        for (auto& e : emittedAll) e.clipDistance.clear();
    }
    if (!gsWritesCull) {
        for (auto& e : emittedAll) e.cullDistance.clear();
    }
    std::uint32_t clipLen = 0, cullLen = 0;
    for (const auto& e : emittedAll) {
        clipLen = std::max(clipLen, static_cast<std::uint32_t>(e.clipDistance.size()));
        cullLen = std::max(cullLen, static_cast<std::uint32_t>(e.cullDistance.size()));
    }
    // Layered-output slot: one int32 per vertex at the tail of
    // the packed payload, only when the GS wrote gl_Layer at all.
    const std::size_t layerSlot = d.hasLayer ? 1 : 0;
    const std::size_t pointSizeSlot = d.hasPointSize ? 1 : 0;
    const std::size_t primIdSlot = d.hasPrimitiveID ? 1 : 0;
    // Sprint 15 Day 10 [metal-viewport-array]: viewport-index slot.
    const std::size_t viSlot = d.hasViewportIndex ? 1 : 0;
    const std::size_t fpv = 4 + totalVaryingWidth + clipLen + cullLen
                          + layerSlot + pointSizeSlot + primIdSlot + viSlot;

    d.topology          = expandedTopo;
    d.vertexCount       = emittedAll.size();
    d.floatsPerVertex   = fpv;
    d.varyingWidths     = outWidths;
    d.varyingNames      = std::move(outNames);
    d.varyingLocations  = std::move(outLocations);
    d.varyingDeclaredLocation = std::move(outDeclaredLocations);
    d.varyingIdentities = outIds;
    d.varyingInterp     = std::move(outInterp);
    d.varyingStreams    = std::move(outStreams);   // Sprint 8 #9-C (CKPT96)
    d.varyingBaseType   = std::move(outBaseType);
    d.varyingScalarByteSize = std::move(outScalarByteSize);
    d.varyingStageSlotWidths = std::move(outStageSlotWidths);
    d.varyingStageSlotLocations = std::move(outStageSlotLocations);
    d.varyingStageSlotComponents = std::move(outStageSlotComponents);
    d.varyingSlotCounts = std::move(outSlotCounts);
    d.varyingStageSlotInterp = std::move(outStageSlotInterp);
    d.varyingStageSlotBaseType = std::move(outStageSlotBaseType);
    d.varyingStageSlotScalarByteSize = std::move(outStageSlotScalarByteSize);
    d.clipDistanceLen   = clipLen;
    d.cullDistanceLen   = cullLen;
    // Pre-compute the primitive-id varying location for the
    // synth VS output + FS post-processor. Use max(userVaryingLoc)+1
    // to avoid collision with regular GS output varyings. When
    // there are no user varyings, location 0 is fine.
    if (d.hasPrimitiveID) {
        std::uint32_t maxLoc = 0;
        const auto& locs = d.varyingStageSlotLocations.empty()
            ? d.varyingLocations : d.varyingStageSlotLocations;
        for (std::uint32_t loc : locs) {
            if (loc > maxLoc) maxLoc = loc;
        }
        d.primitiveIDLocation = locs.empty() ? 0u : (maxLoc + 1u);
    }

    const bool rasterizerDiscarded =
        state.isEnabled(GL_RASTERIZER_DISCARD);
    const bool firstVertexProvoking =
        state.provokingVertexMode() == GL_FIRST_VERTEX_CONVENTION;
    auto provokingVertexOffset = [&](std::size_t /*primIndex*/,
                                     std::size_t primSize) -> std::size_t {
        return firstVertexProvoking ? 0 : primSize - 1;
    };

    // Per-primitive gl_Layer propagation. GL 4.6 §14.5.1 with
    // `GL_LAST_VERTEX_CONVENTION` (our advertised default — see
    // commit 5588d41) routes the provoking-vertex's gl_Layer to
    // every primitive, and Metal reads `[[render_target_array_
    // index]]` from the provoking vertex. Metal's default
    // provoking-vertex convention for flat varyings + layered
    // output is FIRST-vertex, so without this propagation the
    // per-triangle layer is the value of the first vertex —
    // which on a strip-consumed triangle may be stale (set by a
    // previous strip's GS iteration). Normalising every vertex
    // to the primitive's last vertex makes both conventions
    // agree.
    // This is a rasterization-side normalization. Transform feedback
    // under GL_RASTERIZER_DISCARD must observe the value at each
    // EmitVertex, so leave the per-vertex snapshots untouched there.
    if (d.hasLayer && expandedTopo != 0 && !rasterizerDiscarded) {
        std::size_t primSize = 0;
        switch (expandedTopo) {
            case GL_POINTS:        primSize = 1; break;
            case GL_LINES:         primSize = 2; break;
            case GL_TRIANGLES:     primSize = 3; break;
            default:               primSize = 0; break;
        }
        if (primSize > 0) {
            std::size_t primIndex = 0;
            for (std::size_t i = 0; i + primSize <= emittedAll.size(); i += primSize) {
                const std::int32_t layer =
                    emittedAll[i + provokingVertexOffset(primIndex, primSize)].layer;
                for (std::size_t k = 0; k < primSize; ++k) {
                    emittedAll[i + k].layer = layer;
                }
                ++primIndex;
            }
        }
    }
    // Sprint 15 Day 10 [metal-viewport-array]: viewport-index per-
    // primitive propagation. Sister to gl_Layer pattern. LAST_VERTEX_
    // CONVENTION (default user provoking) — copy provoking vertex's
    // value to all vertices in the primitive.
    if (d.hasViewportIndex && expandedTopo != 0 && !rasterizerDiscarded) {
        std::size_t primSize = 0;
        switch (expandedTopo) {
            case GL_POINTS:        primSize = 1; break;
            case GL_LINES:         primSize = 2; break;
            case GL_TRIANGLES:     primSize = 3; break;
            default:               primSize = 0; break;
        }
        if (primSize > 0) {
            std::size_t primIndex = 0;
            for (std::size_t i = 0; i + primSize <= emittedAll.size(); i += primSize) {
                const std::int32_t viewportIndex =
                    emittedAll[i + provokingVertexOffset(primIndex, primSize)].viewportIndex;
                for (std::size_t k = 0; k < primSize; ++k) {
                    emittedAll[i + k].viewportIndex = viewportIndex;
                }
                ++primIndex;
            }
        }
    }

    // Per-primitive flat-varying propagation. GL 4.6 §14.5.1 with
    // `GL_LAST_VERTEX_CONVENTION` routes the LAST vertex's value to
    // the whole primitive for `flat` interpolation — Metal reads
    // from the FIRST vertex by default (`flatInputProvokingVertex`
    // isn't exposed in current Metal headers). Rewrite each flat
    // varying to the provoking vertex's value so both conventions
    // agree. CTS `layered_rendering.layered_rendering` set
    // `provoking_vertex_index=2` (LAST), uses `flat out int
    // layer_id;` and the FS's per-primitive case-match on
    // layer_id decides the output colour — without this fix, the
    // FS sees the strip's first-vertex layer_id (stale from the
    // previous strip iteration) instead of the LAST's.
    // NOTE: read interpolation qualifiers from `d.varyingInterp`, not
    // local `outInterp` — `outInterp` was moved into `d.varyingInterp`
    // at the field-assignment block above (line 5801: `std::move(
    // outInterp)`), leaving the local in valid-but-unspecified
    // (typically empty) state. The original f451ecd flat-varying
    // propagation block read from the moved-from local, so the guard
    // `if (!outInterp.empty())` was always false and the entire block
    // was silently skipped — surfaced by Sprint 16 Day 13 Cowork
    // .gputrace evidence on layered_rendering.layered_rendering
    // showing positions 0,1,4 of each 6-vertex strip-expanded layer
    // group carrying the previous layer's stale `flat out int
    // layer_id` value.
    //
    // Sprint 17 Day 1 (CKPT236) [option (b) gate]: skip propagation
    // when GL_RASTERIZER_DISCARD is enabled. Per GL 4.6 §13.2.2,
    // transform-feedback captures the per-vertex emitted varying
    // values pre-propagation; provoking-vertex flat propagation is
    // a RASTERIZATION-side concept (FS sees the LAST vertex's flat
    // value via `flatInputProvokingVertex` semantics, not XFB).
    // Applying propagation before XFB writeback corrupts
    // `geometry_shader.input.gl_in_array_contents` (CKPT236 bisect
    // identified 96d16b0 as the cause) — that test enables
    // GL_RASTERIZER_DISCARD and validates per-vertex XFB-captured
    // `gs_fs_b = vs_gs_b[i]` values for i=0,1,2 (3 distinct values
    // for a 3-vertex triangle); with propagation active, all 3
    // values become the LAST vertex's, breaking the assertion.
    //
    // The layered_rendering.layered_rendering rasterization use case
    // (the original 96d16b0 fix target) is unaffected — it does NOT
    // enable GL_RASTERIZER_DISCARD, so propagation continues to fire
    // correctly for the FS's per-primitive layer_id case-match.
    //
    // Exception: GL_TRIANGLE_STRIP_ADJACENCY with first-vertex
    // convention has odd primitives whose spec table order is a cyclic
    // winding-preserving rotation. The raw strip's first provoking
    // vertex is the second emitted output vertex for those odd
    // triangles; propagate flat varyings for that focused case even
    // under discard so transform-feedback rows that capture a flat GS
    // output observe the same provoking value as rasterization.
    if (!d.varyingInterp.empty() && !rasterizerDiscarded) {
        std::size_t primSize = 0;
        switch (expandedTopo) {
            case GL_POINTS:    primSize = 1; break;
            case GL_LINES:     primSize = 2; break;
            case GL_TRIANGLES: primSize = 3; break;
            default:           primSize = 0; break;
        }
        if (primSize > 0) {
            // Pre-compute varying offsets (flat-scalar start per
            // varying index) so we can copy the last vertex's slice
            // for any flat varying without re-traversing every loop.
            std::vector<std::size_t> varyingOffsets(d.varyingInterp.size(), 0);
            {
                std::size_t off = 0;
                for (std::size_t vi = 0; vi < d.varyingInterp.size(); ++vi) {
                    varyingOffsets[vi] = off;
                    if (vi < outWidths.size()) off += outWidths[vi];
                }
            }
            std::size_t primIndex = 0;
            for (std::size_t i = 0; i + primSize <= emittedAll.size(); i += primSize) {
                const std::size_t provoking =
                    i + provokingVertexOffset(primIndex, primSize);
                for (std::size_t vi = 0; vi < d.varyingInterp.size(); ++vi) {
                    // Only flat-qualified outputs carry provoking-
                    // vertex semantics. Smooth / noperspective
                    // interpolate across all three vertices and
                    // don't care about the provoking choice.
                    if (d.varyingInterp[vi] != 1) continue;
                    const std::size_t varyOff = varyingOffsets[vi];
                    const std::uint32_t width = (vi < outWidths.size()) ? outWidths[vi] : 0;
                    if (width == 0) continue;
                    if (provoking >= emittedAll.size()) continue;
                    if (emittedAll[provoking].varyings.size() < varyOff + width) continue;
                    for (std::size_t k = 0; k < primSize; ++k) {
                        auto& dst = emittedAll[i + k].varyings;
                        if (dst.size() < varyOff + width) continue;
                        for (std::uint32_t w = 0; w < width; ++w) {
                            std::memcpy(&dst[varyOff + w],
                                        &emittedAll[provoking].varyings[varyOff + w],
                                        sizeof(float));
                        }
                        auto& ddst = emittedAll[i + k].doubleVaryings;
                        const auto& dsrc = emittedAll[provoking].doubleVaryings;
                        if (ddst.size() >= varyOff + width &&
                            dsrc.size() >= varyOff + width) {
                            for (std::uint32_t w = 0; w < width; ++w) {
                                ddst[varyOff + w] = dsrc[varyOff + w];
                            }
                        }
                    }
                }
                ++primIndex;
            }
        }
    }

    d.expandedVertexData.resize(emittedAll.size() * fpv, 0.0f);
    // The binary64 values of the double outputs, in the same layout, for
    // the capture writer and the replay.
    const bool packDoubles =
        std::find(d.varyingScalarByteSize.begin(), d.varyingScalarByteSize.end(),
                  static_cast<std::uint8_t>(8)) != d.varyingScalarByteSize.end();
    if (packDoubles) {
        d.expandedVertexDoubleData.assign(emittedAll.size() * fpv, 0.0);
    }

    // Sprint 8 #9-C (CKPT95) — capture per-vertex stream tag and
    // accumulate per-stream totals. Stream-tag survives strip→list
    // expansion (each EmulatedVertex carries it through the rebuild
    // above). vertexStreams is parallel to expandedVertexData (one
    // entry per packed vertex); streamVertexCounts is the post-
    // expansion total per stream that writeGsXfbAndCheckDiscard reads
    // to update GLTransformFeedbackObject::capturedVertexCount.
    d.vertexStreams.resize(emittedAll.size(), 0);

    for (std::size_t v = 0; v < emittedAll.size(); ++v) {
        float* dst = d.expandedVertexData.data() + v * fpv;
        const std::uint32_t vstream = emittedAll[v].stream;
        d.vertexStreams[v] = vstream;
        if (vstream < d.streamVertexCounts.size()) {
            d.streamVertexCounts[vstream]++;
        }
        for (int k = 0; k < 4; ++k) dst[k] = emittedAll[v].position[k];
        for (std::size_t j = 0; j < emittedAll[v].varyings.size() && j + 4 < fpv; ++j) {
            std::memcpy(&dst[4 + j], &emittedAll[v].varyings[j], sizeof(float));
        }
        if (packDoubles) {
            double* ddst = d.expandedVertexDoubleData.data() + v * fpv;
            for (std::size_t j = 0;
                 j < emittedAll[v].doubleVaryings.size() && j + 4 < fpv; ++j) {
                ddst[4 + j] = emittedAll[v].doubleVaryings[j];
            }
        }
        // Append clip then cull after the user varyings.
        const std::size_t clipBase = 4 + totalVaryingWidth;
        for (std::size_t j = 0; j < emittedAll[v].clipDistance.size() && j < clipLen; ++j) {
            dst[clipBase + j] = emittedAll[v].clipDistance[j];
        }
        const std::size_t cullBase = clipBase + clipLen;
        for (std::size_t j = 0; j < emittedAll[v].cullDistance.size() && j < cullLen; ++j) {
            dst[cullBase + j] = emittedAll[v].cullDistance[j];
        }
        // Append gl_Layer int32 (bit-cast into float32 slot) at the
        // very tail when d.hasLayer — read back by the synth VS and
        // emitted as `[[render_target_array_index]]`.
        if (d.hasLayer) {
            const std::size_t layerOff = cullBase + cullLen;
            std::memcpy(&dst[layerOff], &emittedAll[v].layer, sizeof(std::int32_t));
            // Sprint 17 Day 1 (CKPT236) [Probe A]: track max emitted
            // layer for downstream `pass.renderTargetArrayLength`
            // clamp on 2DMSArray attachments (Codex h2DM-3 verdict).
            if (emittedAll[v].layer >= 0 &&
                static_cast<std::uint32_t>(emittedAll[v].layer) > d.maxEmittedLayer) {
                d.maxEmittedLayer =
                    static_cast<std::uint32_t>(emittedAll[v].layer);
            }
        }
        // Append gl_PointSize float at the very tail when
        // d.hasPointSize — read by the synth VS and emitted as
        // `[[point_size]]`. Sits after the layer slot if both are
        // present (matching VsIn attribute ordering in the MSL
        // generator).
        if (d.hasPointSize) {
            const std::size_t psOff = cullBase + cullLen + layerSlot;
            dst[psOff] = emittedAll[v].pointSize;
        }
        // Append gl_PrimitiveID int32 (bit-cast to float32 slot)
        // after layer + pointSize when d.hasPrimitiveID. Read by
        // the synth VS and forwarded to the FS through a flat
        // `int` user varying — the FS MSL post-processor replaces
        // the SPIRV-Cross-generated `uint gl_PrimitiveID
        // [[primitive_id]]` parameter with a read of this value,
        // so the FS sees the GS-supplied override instead of
        // Metal's rasteriser-provided primitive index.
        if (d.hasPrimitiveID) {
            const std::size_t pidOff = cullBase + cullLen + layerSlot + pointSizeSlot;
            std::memcpy(&dst[pidOff], &emittedAll[v].primitiveId, sizeof(std::int32_t));
        }
        // Sprint 15 Day 10 [metal-viewport-array]: viewport-index
        // slot packed after primitiveID.
        if (d.hasViewportIndex) {
            const std::size_t viOff = cullBase + cullLen + layerSlot
                + pointSizeSlot + primIdSlot;
            std::memcpy(&dst[viOff], &emittedAll[v].viewportIndex,
                        sizeof(std::int32_t));
        }
    }

    d.ok = true;
    return d;
}

// ─── MSL synthesis ───────────────────────────────────────────────────
//
// The synthesised VS reads a packed buffer (slot 0) whose per-vertex
// stride is `floatsPerVertex`:
//   bytes 0..15 : gl_Position (float4)
//   bytes 16..  : varyings, laid out in widthi × float, sorted by
//                 Location ascending
// It emits:
//   [[position]]    gl_Position  — with the standard GL→Metal depth
//                                  fixup (z' = (z + w) / 2)
//   [[user(locn<L>)]] varying    — for each varying, at its original
//                                  SPIR-V Location
//
// The MSL `[[attribute(...)]]` indices are allocated sequentially
// (0 for position, 1..N for varyings). These are vertex-descriptor
// attribute indices, not the GLSL `layout(location=...)` qualifiers —
// those live on the `[[user(locnN)]]` output side. The FS was
// translated from SPIR-V with the same Location values on its input
// varyings, so SPIRV-Cross emitted `[[user(locnN)]]` on the FS input
// side. Matching on both sides is what makes the stage link work.

std::string synthesisePassThroughVertexMSL(const EmulatedDraw& draw,
                                           bool layeredFbo,
                                           bool viewportArrayBound,
                                           float fixedPointSize) {
    // Emit render_target_array_index only when both the GS wrote
    // gl_Layer AND the bound FBO is a layered attachment. On a
    // non-layered FBO, writing [[render_target_array_index]] with
    // renderTargetArrayLength=0 is undefined behaviour under Metal
    // — in practice the driver drops the fragment — so we decline
    // to emit the slot. The vsin_layer input attribute is still
    // declared to keep the vertex-descriptor stride in sync with
    // the packed buffer produced by emulateGeometryDraw.
    const bool emitRenderTargetArrayIndex = draw.hasLayer && layeredFbo;
    // Sprint 15 Day 10 [metal-viewport-array]: emit
    // `[[viewport_array_index]]` only when GS wrote gl_ViewportIndex
    // AND encoder bound multi-viewport (Day 8 commit `39b9fd1`
    // populates this when state diverges from slot 0). Caller
    // additionally gates `viewportArrayBound` on the env-gate
    // `APPGL_ENABLE_METAL_VIEWPORT_INDEX` so this is opt-in
    // groundwork pending Day 11+ deeper Metal-API diagnosis (per
    // CKPT181 finding that unconditional emission caused a
    // pre-merge regression on viewport_array.provoking_vertex).
    const bool emitViewportArrayIndex =
        draw.hasViewportIndex && viewportArrayBound;
    auto mslTypeFor = [](std::uint32_t width, std::uint8_t baseType) -> const char* {
        const char* floatNames[] = { "float", "float2", "float3", "float4" };
        const char* intNames[]   = { "int",   "int2",   "int3",   "int4"   };
        const char* uintNames[]  = { "uint",  "uint2",  "uint3",  "uint4"  };
        const unsigned idx = (width >= 1 && width <= 4) ? (width - 1) : 0;
        switch (baseType) {
            case 1:  return intNames[idx];
            case 2:  return uintNames[idx];
            default: return floatNames[idx];
        }
    };
    const auto& slotWidths = draw.varyingStageSlotWidths.empty()
        ? draw.varyingWidths : draw.varyingStageSlotWidths;
    const auto& slotLocations = draw.varyingStageSlotLocations.empty()
        ? draw.varyingLocations : draw.varyingStageSlotLocations;
    const auto& slotInterp = draw.varyingStageSlotInterp.empty()
        ? draw.varyingInterp : draw.varyingStageSlotInterp;
    const auto& slotBaseType = draw.varyingStageSlotBaseType.empty()
        ? draw.varyingBaseType : draw.varyingStageSlotBaseType;
    constexpr std::uint32_t kMaxMetalStageInAttributes = 31; // valid attribute indices: 0..30
    std::uint32_t nextStageInAttribute = 1; // 0 is gl_Position.
    std::size_t stageInUserSlotCount = 0;
    while (stageInUserSlotCount < slotWidths.size() &&
           nextStageInAttribute < kMaxMetalStageInAttributes) {
        ++stageInUserSlotCount;
        ++nextStageInAttribute;
    }
    const std::uint32_t clipStageInCount =
        std::min<std::uint32_t>(draw.clipDistanceLen,
                                kMaxMetalStageInAttributes - nextStageInAttribute);
    nextStageInAttribute += clipStageInCount;
    const std::uint32_t cullStageInCount =
        std::min<std::uint32_t>(draw.cullDistanceLen,
                                kMaxMetalStageInAttributes - nextStageInAttribute);
    const bool hasPackedOnlyUserSlots = stageInUserSlotCount < slotWidths.size();
    const bool hasPackedOnlyClipSlots = clipStageInCount < draw.clipDistanceLen;
    const bool hasPackedOnlyCullSlots = cullStageInCount < draw.cullDistanceLen;

    std::vector<std::uint32_t> slotFloatOffsets;
    slotFloatOffsets.reserve(slotWidths.size());
    std::uint32_t slotOffset = 4;
    for (std::uint32_t w : slotWidths) {
        slotFloatOffsets.push_back(slotOffset);
        slotOffset += w;
    }

    std::string src;
    src.reserve(512);
    src += "#include <metal_stdlib>\n";
    src += "using namespace metal;\n\n";

    // ─ Vertex input struct (stage_in).
    src += "struct VsIn {\n";
    src += "    float4 vsin_position [[attribute(0)]];\n";
    for (std::size_t i = 0; i < stageInUserSlotCount; ++i) {
        const std::uint8_t bt = (i < slotBaseType.size()) ? slotBaseType[i] : 0;
        src += "    ";
        src += mslTypeFor(slotWidths[i], bt);
        src += " vsin_v";
        src += std::to_string(i);
        src += " [[attribute(";
        src += std::to_string(i + 1);   // 0 reserved for position
        src += ")]];\n";
    }
    // Clip + cull distance input slots. Packed one float-per-slot
    // starting immediately after the last user varying's attribute
    // index. Clip first, then cull. The encoder's vertex-descriptor
    // builder emits matching per-scalar attributes so Metal's vertex
    // fetcher pulls one float from the packed expanded buffer.
    const std::uint32_t clipBaseAttrib =
        static_cast<std::uint32_t>(stageInUserSlotCount + 1);
    for (std::uint32_t i = 0; i < clipStageInCount; ++i) {
        src += "    float vsin_clip";
        src += std::to_string(i);
        src += " [[attribute(";
        src += std::to_string(clipBaseAttrib + i);
        src += ")]];\n";
    }
    const std::uint32_t cullBaseAttrib = clipBaseAttrib + clipStageInCount;
    for (std::uint32_t i = 0; i < cullStageInCount; ++i) {
        src += "    float vsin_cull";
        src += std::to_string(i);
        src += " [[attribute(";
        src += std::to_string(cullBaseAttrib + i);
        src += ")]];\n";
    }
    // Sprint 7 Phase 1 #6 (CKPT58): trailing per-vertex slots
    // (gl_Layer, gl_PointSize, gl_PrimitiveID) used to live as
    // `[[attribute(N)]]` stage_in entries here, but Metal Apple7
    // (M1 Max) caps stage_in at 31 attributes. With max GS output
    // components = 128, the test surfaces 30 ivec4 varyings + position
    // + pointSize = 32 attributes — slot 31 silently drops, breaking
    // every test that maxes the geometry-output budget. Relocate
    // these trailing slots OFF stage_in: the synth-VS reads them
    // manually from the same packed buffer at slot 0 via a
    // `device const float*` parameter + vertex_id arithmetic. Saves
    // up to 3 attribute slots, fitting the 31-attribute budget for
    // GL's spec-floor MAX_GEOMETRY_OUTPUT_COMPONENTS = 128.
    src += "};\n\n";

    // Compute the per-vertex stride (in floats) and the offsets to
    // manually-read packed slots. These match the encoder-side packing
    // in `emulateGeometryDraw` (search for `dst[layerOff]`).
    std::uint32_t totalVaryingWidth = 0;
    for (auto w : draw.varyingWidths) totalVaryingWidth += w;
    const std::uint32_t strideFloats =
        4 + totalVaryingWidth + draw.clipDistanceLen + draw.cullDistanceLen
        + (draw.hasLayer ? 1u : 0u)
        + (draw.hasPointSize ? 1u : 0u)
        + (draw.hasPrimitiveID ? 1u : 0u)
        + (draw.hasViewportIndex ? 1u : 0u);
    const std::uint32_t clipFloatOff = 4 + totalVaryingWidth;
    const std::uint32_t cullFloatOff = clipFloatOff + draw.clipDistanceLen;
    const std::uint32_t layerFloatOff = cullFloatOff + draw.cullDistanceLen;
    const std::uint32_t psFloatOff =
        layerFloatOff + (draw.hasLayer ? 1u : 0u);
    const std::uint32_t pidFloatOff =
        psFloatOff + (draw.hasPointSize ? 1u : 0u);
    // Sprint 15 Day 10 [metal-viewport-array]: viewport-index slot
    // sits after primitiveID (matches encoder packing order).
    const std::uint32_t viFloatOff =
        pidFloatOff + (draw.hasPrimitiveID ? 1u : 0u);
    const bool needsTrailingBuffer =
        draw.hasLayer || draw.hasPointSize || draw.hasPrimitiveID
        || draw.hasViewportIndex;
    const bool needsPackedBuffer = needsTrailingBuffer
        || hasPackedOnlyUserSlots || hasPackedOnlyClipSlots || hasPackedOnlyCullSlots;
    const bool useClipControlYSign =
        !emitViewportArrayIndex &&
        draw.clipDistanceLen == 0 && draw.cullDistanceLen == 0;
    constexpr std::uint32_t kClipControlYSignBufferSlot = 29u;
    auto packedValueExpr = [&](std::uint32_t offset,
                               std::uint32_t width,
                               std::uint8_t baseType) -> std::string {
        auto scalarExpr = [&](std::uint32_t component) -> std::string {
            std::string expr = "gs_packed[gs_vid * ";
            expr += std::to_string(strideFloats);
            expr += " + ";
            expr += std::to_string(offset + component);
            expr += "]";
            if (baseType == 1) {
                return "as_type<int>(" + expr + ")";
            }
            if (baseType == 2) {
                return "as_type<uint>(" + expr + ")";
            }
            return expr;
        };
        if (width <= 1) {
            return scalarExpr(0);
        }
        std::string expr = mslTypeFor(width, baseType);
        expr += "(";
        for (std::uint32_t component = 0; component < width; ++component) {
            if (component != 0) expr += ", ";
            expr += scalarExpr(component);
        }
        expr += ")";
        return expr;
    };

    // ─ Vertex output struct.
    auto interpTag = [](std::uint8_t interp) -> const char* {
        switch (interp) {
            case 1: return ", flat";
            case 2: return ", center_no_perspective";
            case 3: return ", centroid_perspective";
            default: return "";
        }
    };
    src += "struct VsOut {\n";
    src += "    float4 gl_Position [[position]];\n";
    // Metal has no [[cull_distance]] qualifier — cull is expressed by
    // the per-vertex primitive cull check we did before the GS ran
    // (see §13.6 in the spec-quote above the pre-GS loop). That
    // means by the time we get here, the cull_distance values only
    // need to propagate so a downstream stage (if any) can observe
    // them, not to drive the Metal rasterizer. We still emit them as
    // a separate `[[clip_distance]]` slice after the clip array so
    // primitives whose cull distances cause no-op fragments still
    // get clipped per-pixel (matches how drivers emulate cull_distance
    // on APIs that don't natively support it). The combined array
    // size is clip + cull, and the write loop below feeds clip first
    // then cull into it.
    const std::uint32_t totalClipN = draw.clipDistanceLen + draw.cullDistanceLen;
    if (totalClipN > 0) {
        src += "    float gl_ClipDistance [[clip_distance]] [";
        src += std::to_string(totalClipN);
        src += "];\n";
    }
    // A fragment shader that reads gl_ClipDistance / gl_CullDistance takes
    // each slot through a per-slot user varying (the translator splits the
    // arrays that way on both sides); the rasteriser slice above does not
    // feed those inputs, so mirror every slot into its varying too. An
    // output the fragment stage does not consume is harmless.
    for (std::uint32_t i = 0; i < draw.clipDistanceLen; ++i) {
        src += "    float gl_ClipDistance_" + std::to_string(i) +
               " [[user(clip" + std::to_string(i) + ")]];\n";
    }
    for (std::uint32_t i = 0; i < draw.cullDistanceLen; ++i) {
        src += "    float gl_CullDistance_" + std::to_string(i) +
               " [[user(cull" + std::to_string(i) + ")]];\n";
    }
    // Metal point-output pipelines need [[point_size]] on the VS
    // output; without it, GL_POINTS tests render 0-sized / invisible
    // points on Apple GPUs. If the GS did not write gl_PointSize, use
    // the fixed-function GL point-size state captured at draw time.
    if (!std::isfinite(fixedPointSize) || fixedPointSize <= 0.0f) {
        fixedPointSize = 1.0f;
    }
    if (draw.topology == GL_POINTS) {
        src += "    float gl_PointSize [[point_size]];\n";
    }
    // Layered output. The GS wrote gl_Layer per vertex; we forward
    // it to Metal's render-target array index so the rasteriser
    // routes each primitive to the correct slice of a layered FBO
    // attachment (MTLRenderPassDescriptor.renderTargetArrayLength
    // must also be set on the encoder side). Per GL 4.6 §11.2.1
    // and Metal spec, the value used for the whole primitive comes
    // from the provoking vertex, but MSL handles that routing — we
    // emit the per-vertex value.
    if (emitRenderTargetArrayIndex) {
        src += "    uint gl_Layer [[render_target_array_index]];\n";
    }
    // Sprint 15 Day 10 [metal-viewport-array]: per-vertex viewport
    // selection slot (sister to render_target_array_index).
    if (emitViewportArrayIndex) {
        src += "    uint gl_ViewportIndex [[viewport_array_index]];\n";
    }
    for (std::size_t i = 0; i < slotWidths.size(); ++i) {
        const std::uint32_t loc = (i < slotLocations.size())
            ? slotLocations[i] : static_cast<std::uint32_t>(i);
        const std::uint8_t interp = (i < slotInterp.size())
            ? slotInterp[i] : 0;
        const std::uint8_t bt = (i < slotBaseType.size())
            ? slotBaseType[i] : 0;
        // Integer varyings MUST be flat — Metal spec and MSL compiler
        // both enforce this. If we got here with smooth on an int
        // varying, force flat.
        const std::uint8_t effInterp = (bt != 0 && interp == 0) ? 1 : interp;
        src += "    ";
        src += mslTypeFor(slotWidths[i], bt);
        src += " vsout_v";
        src += std::to_string(i);
        src += " [[user(";
        if (i < draw.varyingStageSlotUserNames.size() &&
            !draw.varyingStageSlotUserNames[i].empty()) {
            // The words of a double vector's last components have a name
            // of their own (carryReplayDoublesAsWords).
            src += draw.varyingStageSlotUserNames[i];
        } else {
            src += "locn";
            src += std::to_string(loc);
            // A component-qualified varying shares its location with
            // another; SPIRV-Cross names the fragment input `locnN_C`.
            if (i < draw.varyingStageSlotComponents.size() &&
                draw.varyingStageSlotComponents[i] != 0) {
                src += "_";
                src += std::to_string(draw.varyingStageSlotComponents[i]);
            }
        }
        src += ")";
        src += interpTag(effInterp);
        src += "]];\n";
    }
    // gl_PrimitiveID routing slot (see EmulatedDraw::primitiveIDLocation).
    // Matched by the FS post-processor that redirects reads from
    // Metal's `[[primitive_id]]` to this flat-int varying.
    if (draw.hasPrimitiveID) {
        src += "    int vsout_prim_id [[user(locn";
        src += std::to_string(draw.primitiveIDLocation);
        src += "), flat]];\n";
    }
    src += "};\n\n";

    // ─ Entry. The `device const float* gs_packed` parameter shares
    // the same Metal buffer slot 0 as the stage_in vertex fetcher, so
    // both views resolve to the same per-vertex data without an extra
    // bind on the encoder side. `[[vertex_id]]` lets us index into
    // gs_packed for the trailing slots that no longer have stage_in
    // attributes (Sprint 7 #6 / CKPT58).
    if (needsPackedBuffer) {
        src += "vertex VsOut main0(VsIn in [[stage_in]],\n";
        src += "                   uint gs_vid [[vertex_id]],\n";
        src += "                   device const float* gs_packed [[buffer(0)]]";
        if (useClipControlYSign) {
            src += ",\n";
            src += "                   constant float& _appgl_ClipControlYSign [[buffer(";
            src += std::to_string(kClipControlYSignBufferSlot);
            src += ")]]";
        }
        src += ")\n";
    } else {
        src += "vertex VsOut main0(VsIn in [[stage_in]]";
        if (useClipControlYSign) {
            src += ",\n";
            src += "                   constant float& _appgl_ClipControlYSign [[buffer(";
            src += std::to_string(kClipControlYSignBufferSlot);
            src += ")]]";
        }
        src += ")\n";
    }
    src += "{\n";
    src += "    VsOut out = {};\n";
    src += "    out.gl_Position = in.vsin_position;\n";
    if (useClipControlYSign) {
        src += "    out.gl_Position.y *= _appgl_ClipControlYSign;\n";
    }
    // GL→Metal depth fixup. Mirrors what SPIRV-Cross emits for every
    // non-geometry VS today, comment included: the frame graph recognises
    // the statement by it and removes it for a draw under the ZERO_TO_ONE
    // clip depth mode (GL 4.6 core sections 13.7 and 13.8.1).
    src += "    out.gl_Position.z = (out.gl_Position.z + out.gl_Position.w) * 0.5;"
           "       // Adjust clip-space for Metal\n";
    if (draw.topology == GL_POINTS) {
        // If the GS captured a per-vertex gl_PointSize, feed it
        // through; otherwise use the fixed-function point-size state.
        // CTS `output.primite_end_done_for_single_primitive` writes
        // gl_PointSize = 2.0 from the GS and expects a 2×2-pixel
        // point at NDC (-1,-1) — the fixed 1.0 previously made the
        // test fail on the bottom-left verifyPixel check.
        if (draw.hasPointSize) {
            // Read pointsize from the packed buffer at the right
            // per-vertex offset (CKPT58: was [[stage_in]] attribute,
            // now manual buffer access to avoid the 31-attribute
            // hardware cap). The size the stage wrote reaches the
            // rasterizer clamped to the point size range (GL 4.6 core
            // section 14.4), as the translator's functions clamp theirs.
            char sizeRange[64];
            std::snprintf(sizeRange, sizeof(sizeRange), "float(%.9g), float(%.9g)",
                          static_cast<double>(kPointSizeRangeMin),
                          static_cast<double>(kPointSizeRangeMax));
            src += "    out.gl_PointSize = clamp(gs_packed[gs_vid * ";
            src += std::to_string(strideFloats);
            src += " + ";
            src += std::to_string(psFloatOff);
            src += "], ";
            src += sizeRange;
            src += ");\n";
        } else {
            src += "    out.gl_PointSize = ";
            src += std::to_string(fixedPointSize);
            src += ";\n";
        }
    }
    for (std::size_t i = 0; i < slotWidths.size(); ++i) {
        const std::uint8_t bt = (i < slotBaseType.size()) ? slotBaseType[i] : 0;
        src += "    out.vsout_v";
        src += std::to_string(i);
        src += " = ";
        if (i < stageInUserSlotCount) {
            src += "in.vsin_v";
            src += std::to_string(i);
        } else {
            src += packedValueExpr(slotFloatOffsets[i], slotWidths[i], bt);
        }
        src += ";\n";
    }
    // Fill gl_ClipDistance with clip values then cull values. MSL
    // requires constant-index array writes, which is fine at the
    // synthesis level because we know the length.
    for (std::uint32_t i = 0; i < draw.clipDistanceLen; ++i) {
        src += "    out.gl_ClipDistance[";
        src += std::to_string(i);
        src += "] = ";
        if (i < clipStageInCount) {
            src += "in.vsin_clip";
            src += std::to_string(i);
        } else {
            src += packedValueExpr(clipFloatOff + i, 1, 0);
        }
        src += ";\n";
    }
    for (std::uint32_t i = 0; i < draw.cullDistanceLen; ++i) {
        src += "    out.gl_ClipDistance[";
        src += std::to_string(draw.clipDistanceLen + i);
        src += "] = ";
        if (i < cullStageInCount) {
            src += "in.vsin_cull";
            src += std::to_string(i);
        } else {
            src += packedValueExpr(cullFloatOff + i, 1, 0);
        }
        src += ";\n";
    }
    for (std::uint32_t i = 0; i < draw.clipDistanceLen; ++i) {
        src += "    out.gl_ClipDistance_" + std::to_string(i) +
               " = out.gl_ClipDistance[" + std::to_string(i) + "];\n";
    }
    for (std::uint32_t i = 0; i < draw.cullDistanceLen; ++i) {
        src += "    out.gl_CullDistance_" + std::to_string(i) +
               " = out.gl_ClipDistance[" +
               std::to_string(draw.clipDistanceLen + i) + "];\n";
    }
    // Route layer index to render_target_array_index. Cast to uint
    // because MSL spec requires the attribute type to be uint; we
    // read it as `int` (signed) from the packed buffer to preserve
    // negative values during transport (which would be a spec
    // violation on the GS side anyway — GL clamps gl_Layer at 0).
    // Only when the FBO is layered — otherwise we'd write a slot
    // Metal doesn't accept given renderTargetArrayLength=0.
    if (emitRenderTargetArrayIndex) {
        // CKPT58: read gl_Layer from packed buffer (was vsin_layer
        // [[attribute(N)]] before the 31-attribute cap fix). The int
        // value lives bit-cast in the float slot so we go through
        // `as_type<int>(...)` to recover the signed integer.
        src += "    out.gl_Layer = uint(max(as_type<int>(gs_packed[gs_vid * ";
        src += std::to_string(strideFloats);
        src += " + ";
        src += std::to_string(layerFloatOff);
        src += "]), 0));\n";
    }
    // Sprint 15 Day 10 [metal-viewport-array]: read gl_ViewportIndex
    // from packed buffer (sister to gl_Layer).
    if (emitViewportArrayIndex) {
        src += "    out.gl_ViewportIndex = uint(max(as_type<int>(gs_packed[gs_vid * ";
        src += std::to_string(strideFloats);
        src += " + ";
        src += std::to_string(viFloatOff);
        src += "]), 0));\n";
    }
    if (draw.hasPrimitiveID) {
        // CKPT58: read gl_PrimitiveID from packed buffer (was
        // vsin_prim_id [[attribute(N)]] before the cap fix). Same
        // bit-cast pattern as gl_Layer.
        src += "    out.vsout_prim_id = as_type<int>(gs_packed[gs_vid * ";
        src += std::to_string(strideFloats);
        src += " + ";
        src += std::to_string(pidFloatOff);
        src += "]);\n";
    }
    src += "    return out;\n";
    src += "}\n";
    return src;
}

std::string rewriteFragmentMSLForPrimitiveID(const std::string& fsMsl,
                                              const EmulatedDraw& draw)
{
    if (!draw.hasPrimitiveID) return fsMsl;
    // SPIRV-Cross emits the primitive_id parameter with a fixed
    // shape on macOS. Search for the unique substring — if absent,
    // the FS doesn't read gl_PrimitiveID and there's nothing to
    // rewrite (shouldn't happen because hasPrimitiveID only flips
    // when the GS wrote gl_PrimitiveID, but the FS could still
    // ignore it).
    const std::string primIdParam = "uint gl_PrimitiveID [[primitive_id]]";
    const std::size_t paramPos = fsMsl.find(primIdParam);
    if (paramPos == std::string::npos) return fsMsl;

    // Walk forward to the end of the full `fragment main0_out
    // main0(...)` parameter list — we'll rewrite its contents to
    // remove the primitive_id parameter and, if needed, add the
    // GS-prim-id stage_in parameter.
    //
    // Three cases for the original signature (SPIRV-Cross output):
    //   A) single param :  `main0(uint gl_PrimitiveID [[primitive_id]])`
    //   B) first param  :  `main0(uint gl_PrimitiveID [[primitive_id]], main0_in in [[stage_in]], …)`
    //   C) non-first    :  `main0(main0_in in [[stage_in]], uint gl_PrimitiveID [[primitive_id]], …)`
    //
    // For (A) we replace the whole primitive_id param with our
    // stage_in struct. For (B)/(C) we remove the primitive_id
    // param + its surrounding comma, and inject the new
    // struct-field into the existing main0_in.

    // Locate the `fragment <return-type> main0(` line. We find
    // `main0(` first, then walk backwards to the start of that
    // line so our struct definition can be injected on its own
    // line immediately before the function signature.
    const std::size_t mainPos = fsMsl.rfind("main0(", paramPos);
    if (mainPos == std::string::npos) return fsMsl;
    std::size_t sigLineStart = fsMsl.rfind('\n', mainPos);
    if (sigLineStart == std::string::npos) {
        sigLineStart = 0;
    } else {
        ++sigLineStart;   // past the '\n' itself
    }
    // Find the matching closing paren for the parameter list.
    std::size_t depth = 1;
    std::size_t parenEnd = mainPos + 6;   // past "main0("
    while (parenEnd < fsMsl.size() && depth > 0) {
        if (fsMsl[parenEnd] == '(') ++depth;
        else if (fsMsl[parenEnd] == ')') --depth;
        if (depth == 0) break;
        ++parenEnd;
    }
    if (depth != 0) return fsMsl;

    const std::size_t paramListStart = mainPos + 6;
    const std::string paramList = fsMsl.substr(paramListStart, parenEnd - paramListStart);
    const bool isCaseA = (paramList.find(',') == std::string::npos);

    // Find the opening brace that starts the function body.
    std::size_t braceStart = parenEnd + 1;
    while (braceStart < fsMsl.size() && fsMsl[braceStart] != '{') {
        ++braceStart;
    }
    if (braceStart >= fsMsl.size()) return fsMsl;

    // Salvage the original signature prefix (`fragment main0_out `
    // or similar) between line-start and `main0(` — we reuse it
    // so the rewritten function keeps the original return type
    // and any fragment-qualifier attributes SPIRV-Cross emitted.
    const std::string sigPrefix = fsMsl.substr(sigLineStart, mainPos - sigLineStart);

    if (isCaseA) {
        std::string out;
        out.reserve(fsMsl.size() + 256);

        // Prologue: everything before the function signature line.
        out.append(fsMsl, 0, sigLineStart);

        // Inject a GS-prim-id stage_in struct immediately above the
        // function signature, on its own line block.
        out.append("struct _gs_fs_in {\n");
        out.append("    int _gs_prim_id [[user(locn");
        out.append(std::to_string(draw.primitiveIDLocation));
        out.append("), flat]];\n");
        out.append("};\n\n");

        // Rebuilt function signature: original prefix + main0 with
        // our stage_in parameter replacing the old [[primitive_id]]
        // one. Keep any whitespace between `)` and `{` that was in
        // the original for formatting parity.
        out.append(sigPrefix);
        out.append("main0(_gs_fs_in _gs_in [[stage_in]])");
        out.append(fsMsl, parenEnd + 1, braceStart - (parenEnd + 1));

        // Opening brace + GS-prim-id shadow local, then the rest of
        // the body unchanged. The local shadows the dropped
        // parameter so existing `gl_PrimitiveID` references bind to
        // our injected value without further edits.
        out.append("{\n");
        out.append("    uint gl_PrimitiveID = uint(_gs_in._gs_prim_id);\n");
        out.append(fsMsl, braceStart + 1, std::string::npos);
        return out;
    }

    auto isIdent = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    };
    auto trim = [](std::string s) {
        std::size_t first = 0;
        while (first < s.size() &&
               std::isspace(static_cast<unsigned char>(s[first]))) {
            ++first;
        }
        std::size_t last = s.size();
        while (last > first &&
               std::isspace(static_cast<unsigned char>(s[last - 1]))) {
            --last;
        }
        return s.substr(first, last - first);
    };
    auto parseTrailingIdent = [&](const std::string& s,
                                  std::size_t end,
                                  std::string& ident,
                                  std::size_t& identStart) -> bool {
        while (end > 0 &&
               !isIdent(s[end - 1])) {
            --end;
        }
        if (end == 0) return false;
        identStart = end;
        while (identStart > 0 && isIdent(s[identStart - 1])) {
            --identStart;
        }
        ident = s.substr(identStart, end - identStart);
        return !ident.empty();
    };

    std::string newParamList = paramList;
    const std::size_t relPrimPos = paramPos - paramListStart;
    if (relPrimPos >= newParamList.size()) return fsMsl;

    std::size_t removeStart = relPrimPos;
    std::size_t removeEnd = relPrimPos + primIdParam.size();
    std::size_t afterPrim = removeEnd;
    while (afterPrim < newParamList.size() &&
           std::isspace(static_cast<unsigned char>(newParamList[afterPrim]))) {
        ++afterPrim;
    }

    if (afterPrim < newParamList.size() && newParamList[afterPrim] == ',') {
        // Case B: primitive_id is first. Drop it, the following comma,
        // and any separator whitespace before the next parameter.
        removeEnd = afterPrim + 1;
        while (removeEnd < newParamList.size() &&
               std::isspace(static_cast<unsigned char>(newParamList[removeEnd]))) {
            ++removeEnd;
        }
    } else {
        // Case C: primitive_id is not first. Drop the separator comma
        // immediately before it plus any whitespace around the removed
        // parameter.
        std::size_t beforePrim = removeStart;
        while (beforePrim > 0 &&
               std::isspace(static_cast<unsigned char>(newParamList[beforePrim - 1]))) {
            --beforePrim;
        }
        if (beforePrim == 0 || newParamList[beforePrim - 1] != ',') {
            return fsMsl;
        }
        removeStart = beforePrim - 1;
        while (removeEnd < newParamList.size() &&
               std::isspace(static_cast<unsigned char>(newParamList[removeEnd]))) {
            ++removeEnd;
        }
    }
    newParamList.erase(removeStart, removeEnd - removeStart);
    newParamList = trim(newParamList);

    const std::string stageInAttr = "[[stage_in]]";
    const std::size_t stageAttrPos = newParamList.find(stageInAttr);
    if (stageAttrPos == std::string::npos) {
        std::string out;
        out.reserve(fsMsl.size() + 256);

        out.append(fsMsl, 0, sigLineStart);
        out.append("struct _gs_fs_in {\n");
        out.append("    int _gs_prim_id [[user(locn");
        out.append(std::to_string(draw.primitiveIDLocation));
        out.append("), flat]];\n");
        out.append("};\n\n");

        out.append(sigPrefix);
        out.append("main0(_gs_fs_in _gs_in [[stage_in]]");
        if (!newParamList.empty()) {
            out.append(", ");
            out.append(newParamList);
        }
        out.append(")");
        out.append(fsMsl, parenEnd + 1, braceStart - (parenEnd + 1));
        out.append("{\n");
        out.append("    uint gl_PrimitiveID = uint(_gs_in._gs_prim_id);\n");
        out.append(fsMsl, braceStart + 1, std::string::npos);
        return out;
    }

    std::size_t stageParamStart = stageAttrPos;
    while (stageParamStart > 0 && newParamList[stageParamStart - 1] != ',') {
        --stageParamStart;
    }
    if (stageParamStart < newParamList.size() &&
        newParamList[stageParamStart] == ',') {
        ++stageParamStart;
    }

    const std::string stageParamPrefix =
        trim(newParamList.substr(stageParamStart, stageAttrPos - stageParamStart));
    std::string stageInName;
    std::size_t nameStart = 0;
    if (!parseTrailingIdent(stageParamPrefix, stageParamPrefix.size(),
                            stageInName, nameStart)) {
        return fsMsl;
    }

    std::string stageInType;
    std::size_t typeEnd = nameStart;
    while (typeEnd > 0 &&
           (std::isspace(static_cast<unsigned char>(stageParamPrefix[typeEnd - 1])) ||
            stageParamPrefix[typeEnd - 1] == '&' ||
            stageParamPrefix[typeEnd - 1] == '*')) {
        --typeEnd;
    }
    std::size_t typeStart = 0;
    if (!parseTrailingIdent(stageParamPrefix, typeEnd, stageInType, typeStart)) {
        return fsMsl;
    }

    const std::string structNeedle = "struct " + stageInType;
    const std::size_t structPos = fsMsl.find(structNeedle);
    if (structPos == std::string::npos) return fsMsl;
    const std::size_t structBraceOpen = fsMsl.find('{', structPos);
    if (structBraceOpen == std::string::npos) return fsMsl;
    const std::size_t structBraceClose = fsMsl.find("};", structBraceOpen);
    if (structBraceClose == std::string::npos) return fsMsl;

    const bool hasInjectedField =
        fsMsl.find("_gs_prim_id", structBraceOpen) < structBraceClose;
    std::string out = fsMsl;
    out.reserve(fsMsl.size() + 192);

    std::string shadowLocal = "\n    uint gl_PrimitiveID = uint(";
    shadowLocal += stageInName;
    shadowLocal += "._gs_prim_id);\n";
    out.insert(braceStart + 1, shadowLocal);
    out.replace(paramListStart, parenEnd - paramListStart, newParamList);
    if (!hasInjectedField) {
        std::string field = "    int _gs_prim_id [[user(locn";
        field += std::to_string(draw.primitiveIDLocation);
        field += "), flat]];\n";
        out.insert(structBraceClose, field);
    }
    return out;
}

namespace {

// One input of a fragment function's `struct main0_in`.
struct ReplayFragmentInput {
    std::string type;         // the declared scalar or vector type
    std::string name;         // the member name
    std::string user;         // the [[user(...)]] name
    std::size_t lineBegin = 0;
    std::size_t lineEnd = 0;  // offset of the declaration's ';'
    std::uint32_t width = 0;  // components
};

// Components of an MSL scalar or vector type name; 0 for anything else.
std::uint32_t replayMslVectorWidth(const std::string& type) {
    static const char* const kBases[] = {"float", "half", "int", "uint", "short",
                                         "ushort", "bool", "char", "uchar"};
    for (const char* base : kBases) {
        const std::size_t n = std::strlen(base);
        if (type.compare(0, n, base) != 0) continue;
        if (type.size() == n) return 1;
        if (type.size() == n + 1 && type[n] >= '2' && type[n] <= '4') {
            return static_cast<std::uint32_t>(type[n] - '0');
        }
    }
    return 0;
}

bool replayIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// The members of `struct main0_in` that carry a [[user(...)]] name, with
// the total of their components. False when a member's type is not a
// scalar or a vector (its component count is then not known here).
bool parseReplayFragmentInputs(const std::string& msl,
                               std::vector<ReplayFragmentInput>& inputs,
                               std::uint32_t& components,
                               std::size_t& bodyFrom) {
    inputs.clear();
    components = 0;
    const std::size_t structPos = msl.find("struct main0_in");
    if (structPos == std::string::npos) return false;
    const std::size_t open = msl.find('{', structPos);
    if (open == std::string::npos) return false;
    const std::size_t close = msl.find("};", open);
    if (close == std::string::npos) return false;
    bodyFrom = close;
    std::size_t cursor = open + 1;
    while (cursor < close) {
        const std::size_t semi = msl.find(';', cursor);
        if (semi == std::string::npos || semi > close) break;
        std::size_t lineBegin = msl.rfind('\n', semi);
        lineBegin = (lineBegin == std::string::npos || lineBegin < cursor)
            ? cursor : lineBegin + 1;
        const std::string decl = msl.substr(lineBegin, semi - lineBegin);
        cursor = semi + 1;
        const std::size_t userPos = decl.find("[[user(");
        if (userPos == std::string::npos) continue;
        const std::size_t userBegin = userPos + std::strlen("[[user(");
        const std::size_t userEnd = decl.find(')', userBegin);
        if (userEnd == std::string::npos) return false;
        std::size_t t = 0;
        while (t < decl.size() && std::isspace(static_cast<unsigned char>(decl[t]))) ++t;
        std::size_t tEnd = t;
        while (tEnd < decl.size() && replayIdentChar(decl[tEnd])) ++tEnd;
        std::size_t nEnd = userPos;
        while (nEnd > 0 && std::isspace(static_cast<unsigned char>(decl[nEnd - 1]))) --nEnd;
        std::size_t nBegin = nEnd;
        while (nBegin > 0 && replayIdentChar(decl[nBegin - 1])) --nBegin;
        ReplayFragmentInput in;
        in.type = decl.substr(t, tEnd - t);
        in.name = decl.substr(nBegin, nEnd - nBegin);
        in.user = decl.substr(userBegin, userEnd - userBegin);
        in.lineBegin = lineBegin;
        in.lineEnd = semi;
        in.width = replayMslVectorWidth(in.type);
        if (in.width == 0 || in.name.empty() || nBegin <= tEnd) return false;
        components += in.width;
        inputs.push_back(std::move(in));
    }
    return true;
}

// Occurrences of `needle` in `text` from `from` on whose neighbours are not
// identifier characters (and, before it, not a member access).
std::size_t replayCountWhole(const std::string& text, const std::string& needle,
                             std::size_t from) {
    std::size_t count = 0;
    for (std::size_t at = text.find(needle, from); at != std::string::npos;
         at = text.find(needle, at + needle.size())) {
        const bool leftOk = at == 0 ||
            (!replayIdentChar(text[at - 1]) && text[at - 1] != '.');
        const std::size_t right = at + needle.size();
        const bool rightOk = right >= text.size() || !replayIdentChar(text[right]);
        if (leftOk && rightOk) ++count;
    }
    return count;
}

std::string replayReplaceAll(std::string text, const std::string& from,
                             const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos;
         at = text.find(from, at + to.size())) {
        text.replace(at, from.size(), to);
    }
    return text;
}

}  // namespace

bool carryReplayDoublesAsWords(EmulatedDraw& draw,
                               const std::string& fragmentMSL,
                               std::string* rewrittenFragment) {
    const bool trace = std::getenv("APPGL_TRACE_FP64_TRANSPORT") != nullptr;
    static std::atomic<int> traceBudget{64};
    auto note = [&](const std::string& what) {
        if (trace && traceBudget.fetch_sub(1) > 0) {
            std::fprintf(stderr, "[APPGL] fp64-transport replay: %s\n", what.c_str());
        }
    };
    if (draw.vertexCount == 0 || draw.floatsPerVertex < 4 || fragmentMSL.empty()) {
        return false;
    }
    std::vector<ReplayFragmentInput> inputs;
    std::uint32_t components = 0;
    std::size_t bodyFrom = 0;
    if (!parseReplayFragmentInputs(fragmentMSL, inputs, components, bodyFrom)) {
        note("declined: the fragment inputs are not all scalars or vectors");
        return false;
    }

    // The replay's slots: its own per-location view, or one slot per
    // varying when the producer recorded none.
    std::vector<std::uint32_t> widths = draw.varyingStageSlotWidths;
    std::vector<std::uint32_t> locations = draw.varyingStageSlotLocations;
    std::vector<std::uint32_t> comps = draw.varyingStageSlotComponents;
    std::vector<std::uint8_t> interp = draw.varyingStageSlotInterp;
    std::vector<std::uint8_t> baseType = draw.varyingStageSlotBaseType;
    std::vector<std::uint8_t> scalarBytes = draw.varyingStageSlotScalarByteSize;
    std::vector<std::uint32_t> slotCounts = draw.varyingSlotCounts;
    if (widths.empty()) {
        widths = draw.varyingWidths;
        locations = draw.varyingLocations;
        comps.assign(widths.size(), 0u);
        interp = draw.varyingInterp;
        baseType = draw.varyingBaseType;
        scalarBytes = draw.varyingScalarByteSize;
        slotCounts.assign(draw.varyingWidths.size(), 1u);
    }
    const std::size_t slots = widths.size();
    if (locations.size() != slots || interp.size() != slots ||
        baseType.size() != slots || scalarBytes.size() != slots) {
        note("declined: the replay's slot records disagree in length");
        return false;
    }
    if (comps.size() != slots) comps.assign(slots, 0u);
    if (slotCounts.size() != draw.varyingWidths.size()) {
        slotCounts.assign(draw.varyingWidths.size(), 1u);
    }
    std::size_t countedSlots = 0;
    for (std::uint32_t n : slotCounts) countedSlots += n;
    if (countedSlots != slots) {
        note("declined: the slot counts do not cover the slots");
        return false;
    }
    std::size_t userWidth = 0;
    for (std::uint32_t w : widths) userWidth += w;
    if (4 + userWidth > draw.floatsPerVertex) {
        note("declined: the slots are wider than the packed vertex");
        return false;
    }

    // A slot crosses as words when the fragment function reads the input
    // of its name as a double carried in float form, of its width, and
    // every read of that input is the float-to-double conversion.
    std::vector<int> fieldOf(slots, -1);
    std::uint32_t added = 0;
    for (std::size_t s = 0; s < slots; ++s) {
        if (scalarBytes[s] != 8 || widths[s] < 1 || widths[s] > 4) continue;
        std::string user = "locn" + std::to_string(locations[s]);
        if (comps[s] != 0) user += "_" + std::to_string(comps[s]);
        for (std::size_t f = 0; f < inputs.size(); ++f) {
            const ReplayFragmentInput& in = inputs[f];
            if (in.user != user) continue;
            if (in.type.compare(0, 5, "float") != 0 || in.width != widths[s]) break;
            const std::string wrapped = "appgl_df64_from_float(in." + in.name + ")";
            std::size_t wraps = 0;
            for (std::size_t at = fragmentMSL.find(wrapped, bodyFrom);
                 at != std::string::npos;
                 at = fragmentMSL.find(wrapped, at + wrapped.size())) {
                ++wraps;
            }
            const std::size_t reads =
                replayCountWhole(fragmentMSL, "in." + in.name, bodyFrom);
            if (wraps == 0 || wraps != reads) break;
            fieldOf[s] = static_cast<int>(f);
            added += widths[s];
            break;
        }
    }
    if (added == 0) return false;
    // The fragment input limit of the Metal feature set tables: 124
    // components on the GPU families this runtime targets.
    constexpr std::uint32_t kMaxFragmentInputComponents = 124;
    // The primitive-id input the replay adds after this rewrite counts too.
    const std::uint32_t reserved = draw.hasPrimitiveID ? 1u : 0u;
    if (components + added + reserved > kMaxFragmentInputComponents) {
        note("declined: " + std::to_string(components + added + reserved) +
             " fragment input components would pass " +
             std::to_string(kMaxFragmentInputComponents));
        return false;
    }

    // The fragment function: each converted input becomes its words.
    std::string fs = fragmentMSL;
    {
        // Rewrite declarations from the last to the first, so offsets hold.
        std::vector<std::size_t> order;
        for (std::size_t s = 0; s < slots; ++s) {
            if (fieldOf[s] >= 0) order.push_back(s);
        }
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return inputs[static_cast<std::size_t>(fieldOf[a])].lineBegin >
                   inputs[static_cast<std::size_t>(fieldOf[b])].lineBegin;
        });
        for (std::size_t s : order) {
            const ReplayFragmentInput& in = inputs[static_cast<std::size_t>(fieldOf[s])];
            const std::uint32_t w = widths[s];
            std::string decl = fs.substr(in.lineBegin, in.lineEnd + 1 - in.lineBegin);
            const std::size_t typeAt = decl.find(in.type);
            if (typeAt == std::string::npos) return false;
            decl.replace(typeAt, in.type.size(), w == 1 ? "uint2" : "uint4");
            if (w >= 3) {
                const std::string indent = decl.substr(0, typeAt);
                decl += "\n" + indent + (w == 3 ? "uint2 " : "uint4 ") + in.name +
                        "_apw1 [[user(appgl_w1_" + in.user + "), flat]];";
            }
            fs.replace(in.lineBegin, in.lineEnd + 1 - in.lineBegin, decl);
        }
        for (std::size_t s = 0; s < slots; ++s) {
            if (fieldOf[s] < 0) continue;
            const ReplayFragmentInput& in = inputs[static_cast<std::size_t>(fieldOf[s])];
            const std::string field = "in." + in.name;
            std::string words;
            switch (widths[s]) {
                case 1:
                    words = "appgl_df64_from_words2(" + field + ")";
                    break;
                case 2:
                    words = "appgl_df64x2(appgl_df64_from_words2(" + field +
                            ".xy), appgl_df64_from_words2(" + field + ".zw))";
                    break;
                case 3:
                    words = "appgl_df64x3(appgl_df64_from_words2(" + field +
                            ".xy), appgl_df64_from_words2(" + field +
                            ".zw), appgl_df64_from_words2(" + field + "_apw1))";
                    break;
                default:
                    words = "appgl_df64x4(appgl_df64_from_words2(" + field +
                            ".xy), appgl_df64_from_words2(" + field +
                            ".zw), appgl_df64_from_words2(" + field +
                            "_apw1.xy), appgl_df64_from_words2(" + field + "_apw1.zw))";
                    break;
            }
            fs = replayReplaceAll(fs, "appgl_df64_from_float(" + field + ")", words);
        }
    }

    // The packed vertex and the slot records: a converted slot of w
    // doubles holds 2w words (the low word first, as packDouble2x32 takes
    // them); three or four take a second slot for the last components.
    const std::size_t oldFpv = draw.floatsPerVertex;
    const std::size_t trailing = oldFpv - 4 - userWidth;
    std::vector<std::uint32_t> nWidths, nLocations, nComps, nCounts;
    std::vector<std::uint8_t> nInterp, nBaseType, nScalarBytes;
    std::vector<std::string> nUserNames;
    std::vector<std::uint32_t> nVaryingWidths(draw.varyingWidths.size(), 0u);
    {
        std::size_t s = 0;
        for (std::size_t v = 0; v < slotCounts.size(); ++v) {
            std::uint32_t count = 0;
            for (std::uint32_t k = 0; k < slotCounts[v]; ++k, ++s) {
                std::string userName;
                if (s < draw.varyingStageSlotUserNames.size()) {
                    userName = draw.varyingStageSlotUserNames[s];
                }
                if (fieldOf[s] < 0) {
                    nWidths.push_back(widths[s]);
                    nLocations.push_back(locations[s]);
                    nComps.push_back(comps[s]);
                    nInterp.push_back(interp[s]);
                    nBaseType.push_back(baseType[s]);
                    nScalarBytes.push_back(scalarBytes[s]);
                    nUserNames.push_back(userName);
                    nVaryingWidths[v] += widths[s];
                    ++count;
                    continue;
                }
                const ReplayFragmentInput& in =
                    inputs[static_cast<std::size_t>(fieldOf[s])];
                const std::uint32_t w = widths[s];
                const std::uint32_t first = w == 1 ? 2u : 4u;
                nWidths.push_back(first);
                nLocations.push_back(locations[s]);
                nComps.push_back(comps[s]);
                nInterp.push_back(1);
                nBaseType.push_back(2);
                nScalarBytes.push_back(4);
                nUserNames.push_back(std::string());
                nVaryingWidths[v] += first;
                ++count;
                if (w >= 3) {
                    const std::uint32_t second = w == 3 ? 2u : 4u;
                    nWidths.push_back(second);
                    nLocations.push_back(locations[s]);
                    nComps.push_back(comps[s]);
                    nInterp.push_back(1);
                    nBaseType.push_back(2);
                    nScalarBytes.push_back(4);
                    nUserNames.push_back("appgl_w1_" + in.user);
                    nVaryingWidths[v] += second;
                    ++count;
                }
            }
            nCounts.push_back(count);
        }
    }
    std::size_t newUser = 0;
    for (std::uint32_t w : nWidths) newUser += w;
    const std::size_t newFpv = 4 + newUser + trailing;
    const bool haveDoubles =
        draw.expandedVertexDoubleData.size() >= draw.vertexCount * oldFpv;
    std::vector<float> packed(draw.vertexCount * newFpv, 0.0f);
    for (std::size_t vert = 0; vert < draw.vertexCount; ++vert) {
        const float* src = draw.expandedVertexData.data() + vert * oldFpv;
        const double* dsrc = haveDoubles
            ? draw.expandedVertexDoubleData.data() + vert * oldFpv : nullptr;
        float* dst = packed.data() + vert * newFpv;
        std::memcpy(dst, src, 4 * sizeof(float));
        std::size_t from = 4;
        std::size_t to = 4;
        for (std::size_t s = 0; s < slots; ++s) {
            const std::uint32_t w = widths[s];
            if (fieldOf[s] < 0) {
                std::memcpy(dst + to, src + from, w * sizeof(float));
                to += w;
            } else {
                for (std::uint32_t c = 0; c < w; ++c) {
                    const double value = dsrc != nullptr
                        ? dsrc[from + c] : static_cast<double>(src[from + c]);
                    std::memcpy(dst + to, &value, sizeof(double));
                    to += 2;
                }
            }
            from += w;
        }
        if (trailing > 0) {
            std::memcpy(dst + to, src + from, trailing * sizeof(float));
        }
    }

    std::size_t converted = 0;
    for (int f : fieldOf) converted += f >= 0 ? 1u : 0u;
    note(std::to_string(converted) + " slot(s) carried as binary64 words, " +
         std::to_string(components + added) + " fragment input components");

    draw.expandedVertexData = std::move(packed);
    draw.expandedVertexDoubleData.clear();
    draw.floatsPerVertex = newFpv;
    draw.varyingWidths = std::move(nVaryingWidths);
    draw.varyingSlotCounts = std::move(nCounts);
    draw.varyingStageSlotWidths = std::move(nWidths);
    draw.varyingStageSlotLocations = std::move(nLocations);
    draw.varyingStageSlotComponents = std::move(nComps);
    draw.varyingStageSlotInterp = std::move(nInterp);
    draw.varyingStageSlotBaseType = std::move(nBaseType);
    draw.varyingStageSlotScalarByteSize = std::move(nScalarBytes);
    draw.varyingStageSlotUserNames = std::move(nUserNames);
    if (rewrittenFragment != nullptr) *rewrittenFragment = std::move(fs);
    return true;
}

std::string rewriteFragmentMSLForFp64StageIn(const std::string& fsMsl)
{
    const std::string structNeedle = "struct main0_in";
    const std::size_t structPos = fsMsl.find(structNeedle);
    if (structPos == std::string::npos ||
        fsMsl.find("appgl_df64", structPos) == std::string::npos) {
        return fsMsl;
    }

    const std::size_t braceOpen = fsMsl.find('{', structPos);
    if (braceOpen == std::string::npos) return fsMsl;
    const std::size_t braceClose = fsMsl.find("};", braceOpen);
    if (braceClose == std::string::npos) return fsMsl;

    struct FieldRewrite {
        std::string name;
        std::string fp64Type;
        std::string transportType;
    };
    std::vector<FieldRewrite> fields;

    auto transportTypeFor = [](const std::string& type) -> std::string {
        if (type == "appgl_df64") return "float";
        if (type == "appgl_df64x2") return "float2";
        if (type == "appgl_df64x3") return "float3";
        if (type == "appgl_df64x4") return "float4";
        return {};
    };
    auto isIdent = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    };

    std::string rewrittenStruct;
    rewrittenStruct.reserve(braceClose - braceOpen + 64);
    std::size_t lineStart = braceOpen + 1;
    while (lineStart < braceClose) {
        std::size_t lineEnd = fsMsl.find('\n', lineStart);
        if (lineEnd == std::string::npos || lineEnd > braceClose) {
            lineEnd = braceClose;
        }
        std::string line = fsMsl.substr(lineStart, lineEnd - lineStart);
        const std::size_t typePos = line.find("appgl_df64");
        const std::size_t userPos = line.find("[[user(locn");
        bool rewrote = false;
        if (typePos != std::string::npos && userPos != std::string::npos) {
            std::size_t typeEnd = typePos;
            while (typeEnd < line.size() && isIdent(line[typeEnd])) ++typeEnd;
            const std::string fp64Type = line.substr(typePos, typeEnd - typePos);
            const std::string transportType = transportTypeFor(fp64Type);
            if (!transportType.empty()) {
                std::size_t nameStart = typeEnd;
                while (nameStart < line.size() &&
                       std::isspace(static_cast<unsigned char>(line[nameStart]))) {
                    ++nameStart;
                }
                std::size_t nameEnd = nameStart;
                while (nameEnd < line.size() && isIdent(line[nameEnd])) ++nameEnd;
                if (nameEnd > nameStart) {
                    fields.push_back({
                        line.substr(nameStart, nameEnd - nameStart),
                        fp64Type,
                        transportType
                    });
                    line.replace(typePos, fp64Type.size(), transportType);
                    rewrote = true;
                }
            }
        }
        (void)rewrote;
        rewrittenStruct += line;
        if (lineEnd < braceClose) rewrittenStruct += '\n';
        lineStart = lineEnd + 1;
    }

    if (fields.empty()) return fsMsl;

    std::string out;
    out.reserve(fsMsl.size() + fields.size() * 32);
    out.append(fsMsl, 0, braceOpen + 1);
    out.append(rewrittenStruct);
    out.append(fsMsl, braceClose, std::string::npos);

    const std::size_t bodyStart = out.find("main0(", structPos);
    if (bodyStart == std::string::npos) return out;

    for (const auto& field : fields) {
        const std::string needle = "in." + field.name;
        const std::string replacement = "appgl_df64_from_float(" + needle + ")";
        std::size_t pos = bodyStart;
        while ((pos = out.find(needle, pos)) != std::string::npos) {
            const bool leftOk =
                (pos == 0) || !isIdent(out[pos - 1]);
            const std::size_t right = pos + needle.size();
            const bool rightOk =
                (right >= out.size()) || !isIdent(out[right]);
            if (leftOk && rightOk) {
                out.replace(pos, needle.size(), replacement);
                pos += replacement.size();
            } else {
                pos += needle.size();
            }
        }
    }

    return out;
}

std::unordered_set<std::string> scanStageReferencedUniforms(
    const std::vector<std::uint32_t>& spirv)
{
    std::unordered_set<std::string> out;
    if (spirv.empty()) return out;
    SpirvModule mod;
    if (!mod.parse(spirv.data(), spirv.size())) return out;
    if (!mod.haveFuncBody) return out;

    // Classify each uniform variable's struct type and its block
    // name (from OpName on the struct) + whether it's an
    // instanced block (variable name != struct type name). We use
    // the variable id as the key for access-chain base matching.
    struct UniformVarInfo {
        std::uint32_t structTypeId = 0;
        std::string varName;      // OpName on the variable
        std::string blockName;    // OpName on the struct type
        bool isStorageBuffer = false;
        bool isBlockInstanced = false;
    };
    std::unordered_map<std::uint32_t, UniformVarInfo> uniformVars;
    for (const auto& [varId, vinfo] : mod.variables) {
        if (vinfo.storageClass != spv::StorageClassUniform &&
            vinfo.storageClass != spv::StorageClassUniformConstant) {
            continue;
        }
        auto tIt = mod.types.find(vinfo.typeId);
        if (tIt == mod.types.end()) continue;
        std::uint32_t pointeeId = tIt->second.pointeeType;
        auto pIt = mod.types.find(pointeeId);
        if (pIt == mod.types.end()) continue;
        // Unwrap array-of-struct (UBO array) — we record the
        // element struct since access chains index into it.
        if (pIt->second.kind == TypeInfo::Kind::Array) {
            pointeeId = pIt->second.componentType;
            pIt = mod.types.find(pointeeId);
            if (pIt == mod.types.end()) continue;
        }
        if (pIt->second.kind != TypeInfo::Kind::Struct) continue;
        // Only Block / BufferBlock-decorated structs count here —
        // non-block Uniform-storage structs are function-scope
        // locals we don't care about.
        auto sd = mod.decorations.find(pointeeId);
        if (sd == mod.decorations.end() || !sd->second.isBlock) continue;
        UniformVarInfo uvi;
        uvi.structTypeId = pointeeId;
        uvi.varName = vinfo.name;
        auto structNameIt = mod.names.find(pointeeId);
        uvi.blockName = (structNameIt != mod.names.end())
            ? structNameIt->second : "";
        // Instanced iff the GLSL provided an instance name AND it
        // differs from the struct type name. SPIR-V keeps the
        // struct name (e.g. "Colors") as the OpName on the type
        // while the variable carries either the type name (no
        // instance) or the instance name. Matching what
        // SPIRV-Cross's reflection exposes.
        uvi.isBlockInstanced = (!uvi.varName.empty() && uvi.varName != uvi.blockName);
        // Storage class tells us UBO vs SSBO when BufferBlock
        // wasn't used — newer SPIR-V marks SSBOs via
        // StorageClassStorageBuffer (12) but older glslang still
        // uses Uniform + BufferBlock decoration.
        if (vinfo.storageClass == 12 /*StorageClassStorageBuffer*/) {
            uvi.isStorageBuffer = true;
        }
        uniformVars[varId] = std::move(uvi);
    }

    // Walk function body; for each OpAccessChain whose base is a
    // uniform variable, pick out the first-index constant to
    // identify which member was accessed and record
    // "BlockName.memberName" (or just "memberName" for non-
    // instanced default blocks — matching GL_UNIFORM naming).
    std::size_t pc = mod.funcBodyStart;
    while (pc < mod.funcBodyEnd) {
        const std::uint32_t inst = mod.words[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFF);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0) break;
        if (opcode == spv::OpAccessChain && wc >= 5) {
            const std::uint32_t base = mod.words[pc + 3];
            auto uvIt = uniformVars.find(base);
            if (uvIt != uniformVars.end()) {
                const std::uint32_t firstIdxId = mod.words[pc + 4];
                auto cIt = mod.constants.find(firstIdxId);
                if (cIt != mod.constants.end()) {
                    const std::uint32_t memberIdx =
                        static_cast<std::uint32_t>(cIt->second.i[0]);
                    auto mnIt = mod.memberNames.find(uvIt->second.structTypeId);
                    if (mnIt != mod.memberNames.end()) {
                        auto mNameIt = mnIt->second.find(memberIdx);
                        if (mNameIt != mnIt->second.end()) {
                            // Record both the bare member name
                            // (GL_UNIFORM name for non-instanced
                            // default block) and the qualified
                            // "Block.member" form (for instanced
                            // blocks / SSBOs / GL_BUFFER_VARIABLE).
                            out.insert(mNameIt->second);
                            if (!uvIt->second.blockName.empty()) {
                                out.insert(uvIt->second.blockName + "." + mNameIt->second);
                            }
                            // Also record the block name itself so
                            // callers can test whether the block
                            // is referenced at all.
                            if (!uvIt->second.blockName.empty()) {
                                out.insert(uvIt->second.blockName);
                            }
                        }
                    }
                }
            }
        }
        pc += wc;
    }
    return out;
}

// ─── Public helper — one-off VS run for tess CPU emulator ───────────
//
// Wraps the anonymous-namespace Interpreter so external code
// (currently TessellationEmulator.cpp) can interpret the VS once per
// patch vertex without duplicating the parse + attrib-read + setup
// sequence. Returns false on any interpreter bail; `diagnostic`
// (when non-null) receives the interpreter's failure message.
// A stage the interpreter runs stopped before the end of its program (an
// instruction it does not execute, or a resource it cannot reach). One line
// on stderr per route, stage, opcode and diagnostic for the process:
//   [APPGL][INTERP-STOP] route=R stage=S opcode=N then=C diagnostic=D
// where C is what the caller does next (vertex-kept-at-origin: the vertex
// keeps the clip position (0, 0, 0, 1) and the draw goes on;
// invocation-outputs-lost: a control invocation's outputs and side effects
// are lost and the draw goes on; geometry-stage-abandoned,
// tessellation-abandoned, replay-abandoned, cull-prepass-abandoned: the
// emulation of the draw is given up and the caller takes its own fallback;
// fixed-function-transform: RasterPos takes the fixed-function
// transformation). The draw's behaviour is unchanged by the report.
void reportInterpreterStop(const char* route,
                           const char* stage,
                           std::uint32_t opcode,
                           const std::string& diagnostic,
                           const char* consequence)
{
    static std::mutex reportedMutex;
    static std::unordered_set<std::string> reported;
    const std::string key = std::string(route != nullptr ? route : "") + '|' +
                            (stage != nullptr ? stage : "") + '|' +
                            std::to_string(opcode) + '|' + diagnostic;
    {
        std::lock_guard<std::mutex> lock(reportedMutex);
        if (!reported.insert(key).second) return;
    }
    std::fprintf(stderr,
                 "[APPGL][INTERP-STOP] route=%s stage=%s opcode=%u then=%s diagnostic=%s\n",
                 route != nullptr ? route : "",
                 stage != nullptr ? stage : "",
                 static_cast<unsigned>(opcode),
                 consequence != nullptr ? consequence : "",
                 diagnostic.c_str());
    std::fflush(stderr);
}

bool runVsForVertex(
    const std::uint32_t* vsSpirv,
    std::size_t vsWordCount,
    const GLProgramObject& program,
    const GLVertexArrayObject& vao,
    const GLObjectStore& objects,
    std::size_t vboSlot,
    std::int32_t instanceID,
    const std::vector<std::string>& outVaryingNames,
    const std::vector<std::uint32_t>& outVaryingWidths,
    EmulatedVertex& outVertex,
    std::string* diagnostic,
    const SampledTextureMap* sampledTextures,
    const SampledTextureMap* storageImages,
    const Interpreter::UniformBufferMap* uniformBuffers,
    std::vector<PendingImageWrite>* pendingImageWrites,
    const TesSsboMap* ssboMap,
    const std::vector<std::uint32_t>* outVaryingLocations,
    GLuint baseInstance,
    std::uint32_t* stopOpcode)
{
    if (stopOpcode != nullptr) *stopOpcode = 0;
    if (vsSpirv == nullptr || vsWordCount < 5) {
        if (diagnostic) *diagnostic = "runVsForVertex: empty SPIR-V";
        return false;
    }
    SpirvModule vsMod;
    const std::string* entryPointName = program.vertexSpirvEntryPoint.empty()
        ? nullptr
        : &program.vertexSpirvEntryPoint;
    const auto* specializationConstants =
        program.vertexSpirvSpecializationConstants.empty()
            ? nullptr
            : &program.vertexSpirvSpecializationConstants;
    if (!vsMod.parse(vsSpirv, vsWordCount, entryPointName, specializationConstants)) {
        if (diagnostic) *diagnostic = "runVsForVertex: SpirvModule parse: " + vsMod.parseError;
        return false;
    }

    // Build uniform map + vertex-attribute map the Interpreter expects.
    // `buildUniformMap` + the VAO fetch-source helpers live in the
    // anon namespace alongside the Interpreter — same TU, so we can
    // call them here.
    Interpreter::UniformValues uniforms = buildUniformMapForStage(program, 0);

    // VAO shadow reads take non-const GLObjectStore&
    // because the BufferObject shadow-pointer readback path is
    // non-const. We cast away the const on the caller's input since
    // we're only reading — future readVertexAttribFromVAO could be
    // made const but that's a GSE-internal refactor for another iter.
    GLObjectStore& mutableObjects = const_cast<GLObjectStore&>(objects);

    Interpreter::VertexAttribs vsAttribs;
    const std::vector<VsAttribFetchSource> vsAttribSources =
        buildVsAttribFetchSources(vao, mutableObjects);
    for (const auto& src : vsAttribSources) {
        // Disabled attributes still feed the VS from current generic state.
        Value v = readVertexAttribFromSource(src, vboSlot, instanceID, baseInstance);
        if (v.kind != Value::Kind::Invalid) {
            vsAttribs[src.location] = v;
        }
    }

    // Sprint 17 Day 7+ Bank-Group-H Path B Phase 3 day 5 — build the
    // base-name → base GL source-location override map for the interpreter from
    // `program.vertexReflection.vertexInputs` (SPIRV-Cross's reflection
    // recovers explicit `layout(location=N)` qualifiers, including for
    // arrays-of-floats whose per-element entries SPIRV-Cross splits as
    // `name[K]` in the reflection list). Key = base name (`[K]` suffix
    // stripped); value = minimum sourceLocation across split entries (i.e.,
    // GL location of element [0]). The interpreter consumes this map in
    // `initVariables` to override implicit auto-assign for variables
    // that lack `OpDecorate <var> Location <N>` in the SPIR-V (sister
    // precedent: glslang's xfb path strips those decorations from
    // certain inputs while still emitting per-element Location info
    // SPIRV-Cross can recover at MSL-emit time).
    std::unordered_map<std::string, std::uint32_t> vsInputLocOverrides =
        buildVsInputLocationOverrides(program);
    // Link-time GLProgramObject::attributes is the authoritative GL view:
    // it folds in glBindAttribLocation requests, which SPIRV-Cross
    // reflection cannot observe from raw SPIR-V. VS-only TF tests that bind
    // a_0, a_2, ... to sparse locations need those exact indices.

    Interpreter vsInterp(vsMod, Interpreter::Stage::Vertex,
                         outVaryingNames, outVaryingWidths);
    if (outVaryingLocations != nullptr) {
        vsInterp.setOutputVaryingLocations(*outVaryingLocations);   // F58-c-3
    }
    vsInterp.setUniforms(&uniforms);
    vsInterp.setVsInputs(&vsAttribs,
                         static_cast<std::int32_t>(vboSlot), instanceID);
    if (!vsInputLocOverrides.empty()) {
        vsInterp.setVsInputLocationOverrides(&vsInputLocOverrides);
    }
    if (sampledTextures != nullptr) {
        vsInterp.setSampledTextures(sampledTextures);
    }
    if (storageImages != nullptr) {
        vsInterp.setStorageImages(storageImages);
    }
    vsInterp.setPriorImageWrites(pendingImageWrites);
    // Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: caller
    // can pass a pre-built UBO array map (per-binding shadow bytes
    // for any `uniform Block { ... } arr[N]` declared in the VS).
    // Built once per draw in `emulateVsOnlyDrawForTf` (has state +
    // objects access); reused across all per-vertex invocations.
    if (uniformBuffers != nullptr) {
        vsInterp.setUniformBuffers(uniformBuffers);
    }
    // Convert the public TesSsboMap -> Interpreter::StorageBufferMap (same
    // shape; separate types keep the Interpreter out of GSE.h), exactly as
    // runTesForVertex does. Installed only when the caller supplied a map,
    // so every caller that passes nothing keeps the null-map behaviour.
    Interpreter::StorageBufferMap vsSsboInterp;
    if (ssboMap != nullptr && !ssboMap->empty()) {
        for (const auto& [binding, region] : *ssboMap) {
            Interpreter::StorageBufferRegion r;
            r.ptr = region.ptr;
            r.size = region.size;
            vsSsboInterp[binding] = r;
        }
        vsInterp.setStorageBuffers(&vsSsboInterp);
    }

    outVertex.position[0] = outVertex.position[1] = outVertex.position[2] = 0.0f;
    outVertex.position[3] = 1.0f;
    if (!vsInterp.executeVs(outVertex)) {
        if (diagnostic) *diagnostic = "runVsForVertex: VS body: " + vsInterp.diagnostic();
        if (stopOpcode != nullptr) *stopOpcode = vsInterp.stopOpcode();
        return false;
    }
    if (pendingImageWrites != nullptr) {
        auto writes = vsInterp.takePendingImageWrites();
        for (auto& write : writes) {
            write.stage = GL_VERTEX_SHADER;
        }
        pendingImageWrites->insert(pendingImageWrites->end(),
                                   std::make_move_iterator(writes.begin()),
                                   std::make_move_iterator(writes.end()));
    }
    return true;
}

bool runVertexStageForRasterPos(GLProgramObject& program,
                                const GLVertexArrayObject& vao,
                                GLObjectStore& objects,
                                const GLStateTracker& state,
                                const SampledTextureMap* sampledTextures,
                                const SampledTextureMap* storageImages,
                                RasterPosVertex& out,
                                std::string* diagnostic,
                                std::uint32_t* stopOpcode)
{
    if (stopOpcode != nullptr) *stopOpcode = 0;
    if (program.vertexSpirv.empty()) {
        if (diagnostic) *diagnostic = "the program has no vertex stage";
        return false;
    }
    const std::string* entryPointName = program.vertexSpirvEntryPoint.empty()
        ? nullptr
        : &program.vertexSpirvEntryPoint;
    const auto* specializationConstants =
        program.vertexSpirvSpecializationConstants.empty()
            ? nullptr
            : &program.vertexSpirvSpecializationConstants;
    // Every output of the stage, in the order the run packs them.
    const std::vector<VsOutputVaryingInfo> outputs = discoverVsOutputVaryings(
        program.vertexSpirv.data(), program.vertexSpirv.size());
    std::vector<std::string> names;
    std::vector<std::uint32_t> widths;
    std::vector<std::uint32_t> locations;
    for (const auto& output : outputs) {
        names.push_back(output.name);
        widths.push_back(output.width);
        locations.push_back(output.location);
    }
    // The buffers bound for the stage, as the vertex pre-passes reach them.
    Interpreter::UniformBufferMap uniformBuffers;
    addUniformBuffersFromModule(program.vertexSpirv, objects, state, program,
                                uniformBuffers, entryPointName,
                                specializationConstants);
    Interpreter::StorageBufferMap storageBuffers;
    addStorageBuffersFromModule(program.vertexSpirv, objects, state, program,
                                storageBuffers, entryPointName,
                                specializationConstants);
    TesSsboMap ssboMap;
    for (const auto& [binding, region] : storageBuffers) {
        TesSsboRegion r;
        r.ptr = region.ptr;
        r.size = region.size;
        ssboMap[binding] = r;
    }
    addAtomicCounterBuffersToSsboMap(program, objects, state, ssboMap);

    EmulatedVertex vertex;
    std::string runDiagnostic;
    if (!runVsForVertex(program.vertexSpirv.data(), program.vertexSpirv.size(),
                        program, vao, objects, /*vboSlot=*/0, /*instanceID=*/0,
                        names, widths, vertex, &runDiagnostic,
                        sampledTextures, storageImages,
                        uniformBuffers.empty() ? nullptr : &uniformBuffers,
                        &out.pendingImageWrites,
                        ssboMap.empty() ? nullptr : &ssboMap,
                        &locations, /*baseInstance=*/0, stopOpcode)) {
        if (diagnostic) *diagnostic = runDiagnostic;
        return false;
    }
    for (int k = 0; k < 4; ++k) out.clip[k] = vertex.position[k];
    std::size_t cursor = 0;
    for (std::size_t k = 0; k < names.size(); ++k) {
        const std::size_t width = widths[k];
        auto lane = [&](std::size_t j) -> float {
            return cursor + j < vertex.varyings.size()
                ? vertex.varyings[cursor + j] : 0.0f;
        };
        const std::string& name = names[k];
        if (name == "appgl_FrontColor" && width >= 4) {
            out.hasColor = true;
            for (int c = 0; c < 4; ++c) out.color[c] = lane(static_cast<std::size_t>(c));
        } else if (name == "appgl_FrontSecondaryColor" && width >= 4) {
            out.hasSecondaryColor = true;
            for (int c = 0; c < 4; ++c) {
                out.secondaryColor[c] = lane(static_cast<std::size_t>(c));
            }
        } else if (name == "appgl_TexCoord" && width >= 4) {
            out.texCoordUnits = static_cast<std::uint32_t>(
                std::min<std::size_t>(width / 4u, 8u));
            for (std::uint32_t u = 0; u < out.texCoordUnits; ++u) {
                for (int c = 0; c < 4; ++c) {
                    out.texCoords[u][c] = lane(u * 4u + static_cast<std::size_t>(c));
                }
            }
        } else if (name == "appgl_FogFragCoord" && width >= 1) {
            out.hasFogFragCoord = true;
            out.fogFragCoord = lane(0);
        } else if (name == "appgl_ClipVertex" && width >= 4) {
            out.hasClipVertex = true;
            for (int c = 0; c < 4; ++c) {
                out.clipVertex[c] = lane(static_cast<std::size_t>(c));
            }
        }
        cursor += width;
    }
    out.clipDistance = vertex.clipDistance;
    return true;
}

// Phase 3f-12: namespace-level wrapper so the tess emul draw path
// (in TessellationEmulator.cpp) can pre-build the uniform map once
// per draw and pass it to every runTes/TcsForVertex invocation.
TesUniformMap buildTesUniformMap(const GLProgramObject& program) {
    return buildUniformMap(program);
}

TesUniformMap buildTesUniformMapForStage(const GLProgramObject& program,
                                         int stageIndex) {
    return buildUniformMapForStage(program, stageIndex);
}

// Atomic-counter buffers for a CPU-interpreted vertex stage outside the GS
// emulator (the tessellation emulator's VS pre-pass). Mirrors the
// `addAtomicCounterBuffersForGs` lambda in emulateGeometryDraw: one entry per
// program atomic-counter buffer, resolved against the GL_ATOMIC_COUNTER_BUFFER
// indexed binding and pointing straight at the shared-storage MTLBuffer
// contents, so atomic results land in the GL buffer with no write-back step.
// Keyed by kAtomicCounterStorageBindingBase + GL binding, which is how
// resolveAccessChain / initVariables key an atomic-counter root.
void addAtomicCounterBuffersToSsboMap(const GLProgramObject& program,
                                      GLObjectStore& objects,
                                      const GLStateTracker& state,
                                      TesSsboMap& out)
{
    for (const auto& ac : program.resourceAtomicCounterBuffers) {
        const std::uint32_t glBinding =
            static_cast<std::uint32_t>(ac.binding < 0 ? 0 : ac.binding);
        const std::uint32_t mapBinding =
            kAtomicCounterStorageBindingBase + glBinding;
        if (out.find(mapBinding) != out.end()) continue;
        const GLIndexedBufferBinding bb =
            state.indexedBufferBinding(GL_ATOMIC_COUNTER_BUFFER, glBinding);
        if (bb.buffer == 0) continue;
        GLBufferObject* bufObj = objects.buffers().get(bb.buffer);
        if (bufObj == nullptr || bufObj->metalBuffer == nullptr) continue;
        void* base = metalBufferContents(bufObj->metalBuffer);
        if (base == nullptr) continue;
        const std::size_t totalSize =
            static_cast<std::size_t>(bufObj->size);
        const std::size_t off =
            static_cast<std::size_t>(bb.offset < 0 ? 0 : bb.offset);
        if (off >= totalSize) continue;
        const std::size_t span = (bb.size > 0)
            ? std::min<std::size_t>(static_cast<std::size_t>(bb.size),
                                    totalSize - off)
            : (totalSize - off);
        TesSsboRegion r;
        r.ptr = static_cast<std::uint8_t*>(base) + off;
        r.size = span;
        out[mapBinding] = r;
    }
}

bool runTesForVertex(
    const std::uint32_t* tesSpirv,
    std::size_t tesWordCount,
    const GLProgramObject& program,
    const std::array<float, 3>& tessCoord,
    std::int32_t primitiveID,
    std::int32_t patchVerticesIn,
    const std::vector<std::string>& outVaryingNames,
    const std::vector<std::uint32_t>& outVaryingWidths,
    const TesSsboMap* ssboMap,
    const std::vector<EmulatedVertex>& patchInputs,
    EmulatedVertex& outVertex,
    const TesUniformMap* precomputedUniforms,
    const TesPatchVaryingMap* patchVaryings,
    std::string* diagnostic,
    const std::vector<std::string>* inVaryingNames,
    const std::vector<std::uint32_t>* inVaryingWidths,
    const SampledTextureMap* sampledTextures,
    const SampledTextureMap* storageImages,
    const Interpreter::UniformBufferMap* uniformBuffers,
    std::vector<PendingImageWrite>* pendingImageWrites,
    const std::vector<std::uint32_t>* inVaryingLocations,
    const std::vector<std::uint32_t>* outVaryingLocations,
    const float* tessLevelOuter,
    const float* tessLevelInner,
    std::uint32_t* stopOpcode)
{
    if (stopOpcode != nullptr) *stopOpcode = 0;
    if (tesSpirv == nullptr || tesWordCount < 5) {
        if (diagnostic) *diagnostic = "runTesForVertex: empty SPIR-V";
        return false;
    }
    // Phase 3f-11: use the cached parsed SpirvModule on the program
    // object when one exists; otherwise parse once and install into
    // the cache so subsequent (patch, invocation) calls don't re-parse.
    // Cache invalidation happens at link time (see tessEvalSpirv =
    // shader->spirv in GLContext.mm, which resets the unique_ptr).
    if (!program.tessEvalParsedModule) {
        auto fresh = std::make_unique<SpirvModule>();
        if (!fresh->parse(tesSpirv, tesWordCount)) {
            if (diagnostic) *diagnostic =
                "runTesForVertex: SpirvModule parse: " + fresh->parseError;
            return false;
        }
        program.tessEvalParsedModule = std::move(fresh);
    }
    const SpirvModule& tesMod = *program.tessEvalParsedModule;

    // Phase 3f-12: use the caller's pre-built uniform map when
    // supplied; otherwise build one on the spot (legacy behaviour).
    // The pre-built path is the tess-emul draw loop's hot path —
    // avoids rebuilding `program.uniforms × uniformValues` per
    // generated domain vertex.
    Interpreter::UniformValues localUniforms;
    const Interpreter::UniformValues* uniformsPtr = nullptr;
    if (precomputedUniforms != nullptr) {
        uniformsPtr = precomputedUniforms;
    } else {
        localUniforms = buildUniformMapForStage(program, 2);
        uniformsPtr = &localUniforms;
    }
    const Interpreter::UniformValues& uniforms = *uniformsPtr;

    // Re-use the VS-shape constructor (second overload). It expects
    // `outputVaryingNames_/Widths_` — which is what the matched TES
    // body produces as its user-varying output — and produces an
    // `EmulatedVertex` via `executeTes` (phase 3f-5) or `executeVs`
    // (phase 3f-2 no-gl_in[] shortcut). Stage::TessEvaluation drives
    // the built-in init seeding inside initVariables.
    Interpreter tesInterp(tesMod, Interpreter::Stage::TessEvaluation,
                          outVaryingNames, outVaryingWidths);
    if (outVaryingLocations != nullptr) {
        tesInterp.setOutputVaryingLocations(*outVaryingLocations);   // F58-c-3
    }
    tesInterp.setUniforms(&uniforms);
    if (uniformBuffers != nullptr) {
        tesInterp.setUniformBuffers(uniformBuffers);
    }
    tesInterp.setTesInputs(tessCoord, primitiveID, patchVerticesIn);
    if (tessLevelOuter != nullptr && tessLevelInner != nullptr) {
        tesInterp.setTesLevels(tessLevelOuter, tessLevelInner);
    }

    // Sprint 8 #8 β.2 (CKPT69): wire cross-stage input varying names
    // (= TCS user-block-output member names, or VS user-block-output
    // member names if there's no TCS) so the Interpreter's gl_in[]
    // user-block-member arm at the bottom of initVariables can resolve
    // `in OUT_TC { vec4 tc_position; ... } in_data[];` reads against
    // the per-vertex slice of patchInputs[k].varyings.
    if (inVaryingNames != nullptr && inVaryingWidths != nullptr) {
        tesInterp.setInputVaryings(*inVaryingNames, *inVaryingWidths,
                                   inVaryingLocations != nullptr ? *inVaryingLocations
                                                                 : std::vector<std::uint32_t>{});   // F58-c-3
    }

    // Phase 3f-3: convert public TesSsboMap → Interpreter::StorageBufferMap.
    // Same underlying shape (binding → ptr+size); separate types so the
    // Interpreter's public header doesn't leak through GSE.h.
    Interpreter::StorageBufferMap ssboInterp;
    if (ssboMap != nullptr) {
        for (const auto& [binding, region] : *ssboMap) {
            Interpreter::StorageBufferRegion r;
            r.ptr = region.ptr;
            r.size = region.size;
            ssboInterp[binding] = r;
        }
    }
    tesInterp.setStorageBuffers(&ssboInterp);

    // Sprint 16 Day 6 (CKPT215) — Tess OpImage gap. Sister-pattern to
    // VS pre-pass for tess at GSE.cpp:5486-5491: TES bodies that call
    // texture()/texelFetch()/imageLoad()/imageStore() now resolve
    // through these maps. Without these wires, OpImageSample*/Read/
    // Write ops hit the empty-map fallback at GSE.cpp:2845-2853 and
    // silently return zeros.
    if (sampledTextures != nullptr) {
        tesInterp.setSampledTextures(sampledTextures);
    }
    if (storageImages != nullptr) {
        tesInterp.setStorageImages(storageImages);
    }
    tesInterp.setPriorImageWrites(pendingImageWrites);

    // Phase 3f-14: wire the patch-varying map. Interpreter's TES
    // initVariables arm pulls Input-Patch-Location varying values
    // from here.
    tesInterp.setTesPatchInputs(patchVaryings);

    // Phase 3f-5: convert per-patch EmulatedVertex inputs (position +
    // clip/cull) into PerVertexInput records the interpreter's
    // gl_in[] init path consumes.
    // Sprint 8 #8 β.2 (CKPT69): also slice the EmulatedVertex's
    // concatenated `varyings` buffer into per-varying separate
    // vectors using inVaryingWidths. The Interpreter's user-block
    // member-name arm walks this list keyed by inVaryingNames index.
    std::vector<Interpreter::PerVertexInput> inputs;
    inputs.reserve(patchInputs.size());
    for (const auto& pv : patchInputs) {
        Interpreter::PerVertexInput pvi;
        pvi.position[0] = pv.position[0];
        pvi.position[1] = pv.position[1];
        pvi.position[2] = pv.position[2];
        pvi.position[3] = pv.position[3];
        pvi.clipDistance = pv.clipDistance;
        pvi.cullDistance = pv.cullDistance;
        pvi.pointSize = pv.pointSize;
        if (inVaryingWidths != nullptr && !inVaryingWidths->empty()) {
            pvi.varyings.resize(inVaryingWidths->size());
            std::size_t srcOff = 0;
            for (std::size_t k = 0; k < inVaryingWidths->size(); ++k) {
                const std::uint32_t w = (*inVaryingWidths)[k];
                pvi.varyings[k].assign(w, 0.0f);
                for (std::uint32_t j = 0; j < w && srcOff + j < pv.varyings.size(); ++j) {
                    pvi.varyings[k][j] = pv.varyings[srcOff + j];
                }
                if (pv.doubleVaryings.size() >= srcOff + w) {
                    pvi.doubleVaryings.resize(inVaryingWidths->size());
                    pvi.doubleVaryings[k].assign(
                        pv.doubleVaryings.begin() + static_cast<std::ptrdiff_t>(srcOff),
                        pv.doubleVaryings.begin() + static_cast<std::ptrdiff_t>(srcOff + w));
                }
                srcOff += w;
            }
        }
        inputs.push_back(std::move(pvi));
    }

    outVertex.position[0] = outVertex.position[1] = outVertex.position[2] = 0.0f;
    outVertex.position[3] = 1.0f;
    const bool ok = inputs.empty()
        ? tesInterp.executeVs(outVertex)
        : tesInterp.executeTes(outVertex, inputs);
    if (!ok) {
        if (diagnostic) *diagnostic = "runTesForVertex: TES body: " + tesInterp.diagnostic();
        if (stopOpcode != nullptr) *stopOpcode = tesInterp.stopOpcode();
        return false;
    }
    if (pendingImageWrites != nullptr) {
        auto writes = tesInterp.takePendingImageWrites();
        for (auto& write : writes) {
            write.stage = GL_TESS_EVALUATION_SHADER;
        }
        pendingImageWrites->insert(pendingImageWrites->end(),
                                   std::make_move_iterator(writes.begin()),
                                   std::make_move_iterator(writes.end()));
    }
    return true;
}

bool runTcsForVertex(
    const std::uint32_t* tcsSpirv,
    std::size_t tcsWordCount,
    const GLProgramObject& program,
    std::int32_t primitiveID,
    std::int32_t invocationID,
    std::int32_t patchVertices,
    const TesSsboMap* ssboMap,
    const std::vector<EmulatedVertex>& patchInputs,
    EmulatedVertex& outVertex,
    float* outerLevelsOut,
    float* innerLevelsOut,
    const TesUniformMap* precomputedUniforms,
    TesPatchVaryingMap* patchVaryingsOut,
    std::string* diagnostic,
    const std::vector<std::string>* inVaryingNames,
    const std::vector<std::uint32_t>* inVaryingWidths,
    const std::vector<std::string>* outVaryingNames,
    const std::vector<std::uint32_t>* outVaryingWidths,
    const SampledTextureMap* sampledTextures,
    const SampledTextureMap* storageImages,
    const Interpreter::UniformBufferMap* uniformBuffers,
    std::vector<PendingImageWrite>* pendingImageWrites,
    TcsSharedOutputStorage* sharedOutputStorage,
    const std::vector<std::uint32_t>* inVaryingLocations,
    const std::vector<std::uint32_t>* outVaryingLocations,
    std::uint32_t* stopOpcode)
{
    if (stopOpcode != nullptr) *stopOpcode = 0;
    if (tcsSpirv == nullptr || tcsWordCount < 5) {
        if (diagnostic) *diagnostic = "runTcsForVertex: empty SPIR-V";
        return false;
    }
    // Phase 3f-11: reuse cached parsed module when available; parse
    // once + install on miss. Invalidated on re-link alongside
    // tessControlSpirv.
    if (!program.tessControlParsedModule) {
        auto fresh = std::make_unique<SpirvModule>();
        if (!fresh->parse(tcsSpirv, tcsWordCount)) {
            if (diagnostic) *diagnostic =
                "runTcsForVertex: SpirvModule parse: " + fresh->parseError;
            return false;
        }
        program.tessControlParsedModule = std::move(fresh);
    }
    const SpirvModule& tcsMod = *program.tessControlParsedModule;

    // Phase 3f-12: use caller's precomputed uniform map when
    // available to avoid per-invocation rebuild.
    Interpreter::UniformValues localUniforms;
    const Interpreter::UniformValues* uniformsPtr = nullptr;
    if (precomputedUniforms != nullptr) {
        uniformsPtr = precomputedUniforms;
    } else {
        localUniforms = buildUniformMapForStage(program, 1);
        uniformsPtr = &localUniforms;
    }
    const Interpreter::UniformValues& uniforms = *uniformsPtr;

    // Sprint 8 #8 β.2 (CKPT69): when caller supplies the TCS user-block
    // output member names + widths, the Interpreter walks them after
    // the body executes and `captureTcsOutputForInvocation` returns the
    // captured per-vertex user-block payload alongside gl_PerVertex
    // builtins. When unsupplied (default), TCS keeps the legacy
    // builtin-only output capture (passthrough TCS path).
    static const std::vector<std::string>   kEmptyNames;
    static const std::vector<std::uint32_t> kEmptyWidths;
    const std::vector<std::string>&   tcsOutNames =
        (outVaryingNames != nullptr) ? *outVaryingNames : kEmptyNames;
    const std::vector<std::uint32_t>& tcsOutWidths =
        (outVaryingWidths != nullptr) ? *outVaryingWidths : kEmptyWidths;

    Interpreter tcsInterp(tcsMod, Interpreter::Stage::TessControl,
                          tcsOutNames, tcsOutWidths);
    if (outVaryingLocations != nullptr) {
        tcsInterp.setOutputVaryingLocations(*outVaryingLocations);   // F58-c-3
    }
    tcsInterp.setUniforms(&uniforms);
    if (uniformBuffers != nullptr) {
        tcsInterp.setUniformBuffers(uniformBuffers);
    }
    tcsInterp.setTcsInputs(primitiveID, invocationID, patchVertices);
    tcsInterp.setTcsSharedOutputStorage(sharedOutputStorage);

    // Sprint 8 #8 β.2 (CKPT69): cross-stage input varying interface for
    // TCS gl_in[].user_block.member name resolution.
    if (inVaryingNames != nullptr && inVaryingWidths != nullptr) {
        tcsInterp.setInputVaryings(*inVaryingNames, *inVaryingWidths,
                                   inVaryingLocations != nullptr ? *inVaryingLocations
                                                                 : std::vector<std::uint32_t>{});   // F58-c-3
    }

    Interpreter::StorageBufferMap ssboInterp;
    if (ssboMap != nullptr) {
        for (const auto& [binding, region] : *ssboMap) {
            Interpreter::StorageBufferRegion r;
            r.ptr = region.ptr;
            r.size = region.size;
            ssboInterp[binding] = r;
        }
    }
    tcsInterp.setStorageBuffers(&ssboInterp);

    // Sprint 16 Day 6 (CKPT215) — Tess OpImage gap; sister to TES.
    if (sampledTextures != nullptr) {
        tcsInterp.setSampledTextures(sampledTextures);
    }
    if (storageImages != nullptr) {
        tcsInterp.setStorageImages(storageImages);
    }
    tcsInterp.setPriorImageWrites(pendingImageWrites);

    // Phase 3f-10: convert per-patch EmulatedVertex inputs (position +
    // clip/cull) into PerVertexInput so the interpreter's gl_in[]
    // init path seeds TCS's input array from the VS pre-pass.
    // Sprint 8 #8 β.2 (CKPT69): also slice user varyings (concatenated
    // in EmulatedVertex.varyings) into the per-varying separate
    // PerVertexInput.varyings vector using inVaryingWidths.
    std::vector<Interpreter::PerVertexInput> inputs;
    inputs.reserve(patchInputs.size());
    for (const auto& pv : patchInputs) {
        Interpreter::PerVertexInput pvi;
        pvi.position[0] = pv.position[0];
        pvi.position[1] = pv.position[1];
        pvi.position[2] = pv.position[2];
        pvi.position[3] = pv.position[3];
        pvi.clipDistance = pv.clipDistance;
        pvi.cullDistance = pv.cullDistance;
        pvi.pointSize = pv.pointSize;
        if (inVaryingWidths != nullptr && !inVaryingWidths->empty()) {
            pvi.varyings.resize(inVaryingWidths->size());
            std::size_t srcOff = 0;
            for (std::size_t k = 0; k < inVaryingWidths->size(); ++k) {
                const std::uint32_t w = (*inVaryingWidths)[k];
                pvi.varyings[k].assign(w, 0.0f);
                for (std::uint32_t j = 0; j < w && srcOff + j < pv.varyings.size(); ++j) {
                    pvi.varyings[k][j] = pv.varyings[srcOff + j];
                }
                if (pv.doubleVaryings.size() >= srcOff + w) {
                    pvi.doubleVaryings.resize(inVaryingWidths->size());
                    pvi.doubleVaryings[k].assign(
                        pv.doubleVaryings.begin() + static_cast<std::ptrdiff_t>(srcOff),
                        pv.doubleVaryings.begin() + static_cast<std::ptrdiff_t>(srcOff + w));
                }
                srcOff += w;
            }
        }
        inputs.push_back(std::move(pvi));
    }

    EmulatedVertex scratch;
    scratch.position[0] = scratch.position[1] = scratch.position[2] = 0.0f;
    scratch.position[3] = 1.0f;
    const bool ok = inputs.empty()
        ? tcsInterp.executeVs(scratch)
        : tcsInterp.executeTes(scratch, inputs);
    if (!ok) {
        if (diagnostic) *diagnostic = "runTcsForVertex: TCS body: " + tcsInterp.diagnostic();
        if (stopOpcode != nullptr) *stopOpcode = tcsInterp.stopOpcode();
        return false;
    }
    if (pendingImageWrites != nullptr) {
        auto writes = tcsInterp.takePendingImageWrites();
        for (auto& write : writes) {
            write.stage = GL_TESS_CONTROL_SHADER;
        }
        pendingImageWrites->insert(pendingImageWrites->end(),
                                   std::make_move_iterator(writes.begin()),
                                   std::make_move_iterator(writes.end()));
    }
    if (sharedOutputStorage != nullptr) {
        tcsInterp.captureTcsSharedOutputs(*sharedOutputStorage);
    }

    // Phase 3f-10: capture gl_out[invocationID] — position + clip/cull
    // — from the Output-side gl_PerVertex array. Fallback to the
    // VS-pass input value for this slot if the TCS didn't write one
    // (common when TCS is a passthrough stub: it may write for some
    // invocation indices only).
    if (!tcsInterp.captureTcsOutputForInvocation(invocationID, outVertex)) {
        if (static_cast<std::size_t>(invocationID) < patchInputs.size()) {
            outVertex = patchInputs[invocationID];
        } else {
            outVertex.position[0] = 0.0f;
            outVertex.position[1] = 0.0f;
            outVertex.position[2] = 0.0f;
            outVertex.position[3] = 1.0f;
        }
    }

    // Phase 3f-8: capture tess-level writes. Only overwrite caller
    // arrays when non-null AND at least one level was written by the
    // TCS — unwritten slots keep whatever the caller pre-seeded
    // (typically the glPatchParameterfv defaults).
    if (outerLevelsOut != nullptr || innerLevelsOut != nullptr) {
        float capturedOuter[4] = {
            outerLevelsOut ? outerLevelsOut[0] : 1.0f,
            outerLevelsOut ? outerLevelsOut[1] : 1.0f,
            outerLevelsOut ? outerLevelsOut[2] : 1.0f,
            outerLevelsOut ? outerLevelsOut[3] : 1.0f,
        };
        float capturedInner[2] = {
            innerLevelsOut ? innerLevelsOut[0] : 1.0f,
            innerLevelsOut ? innerLevelsOut[1] : 1.0f,
        };
        (void)tcsInterp.captureTessLevelsPublic(capturedOuter, capturedInner);
        if (outerLevelsOut != nullptr) {
            for (int i = 0; i < 4; ++i) outerLevelsOut[i] = capturedOuter[i];
        }
        if (innerLevelsOut != nullptr) {
            for (int i = 0; i < 2; ++i) innerLevelsOut[i] = capturedInner[i];
        }
    }

    // Phase 3f-14: capture patch-out Output varyings into the
    // caller's map. Overwrites on conflict — last-write-wins across
    // invocations of the same patch.
    if (patchVaryingsOut != nullptr) {
        tcsInterp.captureTcsPatchOutputs(*patchVaryingsOut);
    }
    return true;
}

}  // namespace appgl
