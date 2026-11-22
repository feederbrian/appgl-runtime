// Shared SPIR-V module reader + scalar-width resolver for both GS and
// tess CPU emulators. Struct definitions live in ShaderInterpreter.h.
//
// This file owns only the parse-side helpers. The body-dispatching
// Interpreter class stays in GeometryShaderEmulator.cpp for now —
// moving it is a separate refactor (next infrastructure round) that
// touches far more code.

#include "ShaderInterpreter.h"

#ifdef APPGL_HAS_SHADER_COMPILER
#include "spirv.hpp"
#else
// Minimal stub when the shader compiler isn't available. Must match
// the mirror in GeometryShaderEmulator.cpp — the enum values are
// SPIR-V spec constants so any real parse path will reach the same
// numbers regardless of which side defines the enum.
namespace spv {
    constexpr std::uint32_t MagicNumber = 0x07230203;
    enum Op : std::uint32_t {
        OpExtInstImport = 11, OpEntryPoint = 15,
        OpExecutionMode = 16,
        OpName = 5, OpMemberName = 6,
        OpDecorate = 71, OpMemberDecorate = 72,
        OpTypeVoid = 19, OpTypeBool = 20, OpTypeInt = 21,
        OpTypeFloat = 22, OpTypeVector = 23, OpTypeMatrix = 24,
        OpTypeArray = 28, OpTypeRuntimeArray = 29,
        OpTypeStruct = 30, OpTypePointer = 32,
        OpTypeFunction = 33,
        OpConstant = 43, OpConstantTrue = 41, OpConstantFalse = 42,
        OpConstantComposite = 44,
        OpSpecConstantTrue = 48, OpSpecConstantFalse = 49,
        OpSpecConstant = 50, OpSpecConstantComposite = 51,
        OpSpecConstantOp = 52,
        OpSNegate = 126,
        OpIAdd = 128, OpISub = 130, OpIMul = 132,
        OpUDiv = 134, OpSDiv = 135,
        OpUMod = 137, OpSRem = 138, OpSMod = 139,
        OpBitwiseAnd = 199, OpBitwiseOr = 197, OpBitwiseXor = 198,
        OpLogicalAnd = 167, OpLogicalOr = 166, OpLogicalNot = 168,
        OpLogicalEqual = 164, OpLogicalNotEqual = 165,
        OpSelect = 169,
        OpIEqual = 170, OpINotEqual = 171,
        OpUGreaterThan = 172, OpSGreaterThan = 173,
        OpUGreaterThanEqual = 174, OpSGreaterThanEqual = 175,
        OpULessThan = 176, OpSLessThan = 177,
        OpULessThanEqual = 178, OpSLessThanEqual = 179,
        OpFNegate = 127, OpFAdd = 129, OpFSub = 131,
        OpFMul = 133, OpFDiv = 136,
        OpFOrdEqual = 180, OpFOrdNotEqual = 182,
        OpFOrdLessThan = 184, OpFOrdGreaterThan = 186,
        OpFOrdLessThanEqual = 188, OpFOrdGreaterThanEqual = 190,
        OpFunction = 54, OpFunctionParameter = 55, OpFunctionEnd = 56,
        OpVariable = 59,
    };
    enum Decoration : std::uint32_t {
        DecorationBlock = 2, DecorationBufferBlock = 3,
        DecorationLocation = 30, DecorationBuiltIn = 11,
        DecorationComponent = 31,
        DecorationRowMajor = 4, DecorationColMajor = 5,
        DecorationArrayStride = 6,
        DecorationMatrixStride = 7,
        DecorationNoPerspective = 13, DecorationFlat = 14,
        DecorationPatch = 15,
        DecorationCentroid = 16, DecorationOffset = 35,
        DecorationDescriptorSet = 34, DecorationBinding = 33,
        DecorationSpecId = 1,
        // Sprint 8 #9-C (CKPT96) — GLSL `layout(stream=N) out` decoration.
        DecorationStream = 29,
        DecorationXfbBuffer = 36, DecorationXfbStride = 37,
    };
}
#endif

#include <cstring>
#include <unordered_set>

namespace appgl::interp {
namespace {

std::string readLiteralString(const std::uint32_t* w, std::size_t& i, std::size_t wordCount) {
    std::string out;
    while (i < wordCount) {
        std::uint32_t word = w[i++];
        for (int b = 0; b < 4; ++b) {
            char c = static_cast<char>((word >> (b * 8)) & 0xFF);
            if (c == '\0') return out;
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

std::uint32_t SpirvModule::scalarWidth(std::uint32_t typeId) const {
    auto it = types.find(typeId);
    if (it == types.end()) return 0;
    const TypeInfo& t = it->second;
    switch (t.kind) {
        case TypeInfo::Kind::Bool: case TypeInfo::Kind::Int:
        case TypeInfo::Kind::UInt: case TypeInfo::Kind::Float:
            return 1;
        case TypeInfo::Kind::Vec2: return 2;
        case TypeInfo::Kind::Vec3: return 3;
        case TypeInfo::Kind::Vec4: return 4;
        case TypeInfo::Kind::Matrix:
            return t.count * scalarWidth(t.componentType);
        case TypeInfo::Kind::Array: {
            auto cIt = constants.find(t.arrayLengthConstId);
            std::uint32_t len = 0;
            if (cIt != constants.end()) {
                len = static_cast<std::uint32_t>(cIt->second.i[0]);
            }
            return len * scalarWidth(t.componentType);
        }
        case TypeInfo::Kind::RuntimeArray:
            // Unbounded — scalar-count isn't statically known. Returning
            // 0 means "don't allocate flat storage for this type"; the
            // interpreter's initVariables skips it and the access-chain
            // path routes through StorageBuffer byte-offsets instead.
            return 0;
        case TypeInfo::Kind::Struct: {
            std::uint32_t s = 0;
            for (auto m : t.memberTypes) s += scalarWidth(m);
            return s;
        }
        case TypeInfo::Kind::Pointer:
            return scalarWidth(t.pointeeType);
        default: return 0;
    }
}

bool specializationOverride(
    const std::unordered_map<std::uint32_t, DecorationSet>& decorations,
    const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants,
    std::uint32_t resultId,
    std::uint32_t& value) {
    if (specializationConstants == nullptr) return false;
    auto decoIt = decorations.find(resultId);
    if (decoIt == decorations.end() || !decoIt->second.hasSpecId) {
        return false;
    }
    auto valueIt = specializationConstants->find(decoIt->second.specId);
    if (valueIt == specializationConstants->end()) return false;
    value = valueIt->second;
    return true;
}

Value makeScalarConstantValue(
    const std::unordered_map<std::uint32_t, TypeInfo>& types,
    std::uint32_t typeId,
    const std::uint32_t* words,
    std::size_t wordCount) {
    auto typeIt = types.find(typeId);
    Value v;
    if (typeIt == types.end()) return v;
    const TypeInfo& t = typeIt->second;
    if (t.kind == TypeInfo::Kind::Float) {
        if (t.elementScalarWidth == 8 && wordCount >= 2) {
            std::uint64_t bits =
                static_cast<std::uint64_t>(words[0]) |
                (static_cast<std::uint64_t>(words[1]) << 32u);
            double d = 0.0;
            std::memcpy(&d, &bits, sizeof(d));
            return Value::makeFloat(static_cast<float>(d));
        }
        float f = 0.0f;
        if (wordCount >= 1) {
            std::memcpy(&f, &words[0], sizeof(float));
        }
        return Value::makeFloat(f);
    }
    if (t.kind == TypeInfo::Kind::Int || t.kind == TypeInfo::Kind::UInt) {
        if (t.elementScalarWidth == 8 && wordCount >= 2) {
            // A 64-bit literal: both words, low first.
            const std::uint64_t bits =
                static_cast<std::uint64_t>(words[0]) |
                (static_cast<std::uint64_t>(words[1]) << 32u);
            return t.kind == TypeInfo::Kind::Int ? Value::makeInt64(static_cast<std::int64_t>(bits))
                                                 : Value::makeUInt64(bits);
        }
    }
    if (t.kind == TypeInfo::Kind::Int) {
        return Value::makeInt(wordCount >= 1 ? static_cast<std::int32_t>(words[0]) : 0);
    }
    if (t.kind == TypeInfo::Kind::UInt) {
        return Value::makeUInt(wordCount >= 1 ? words[0] : 0u);
    }
    if (t.kind == TypeInfo::Kind::Bool) {
        return Value::makeBool(wordCount >= 1 && words[0] != 0);
    }
    return v;
}

std::int32_t valueAsInt(const Value& v) {
    if (v.kind == Value::Kind::Bool) return v.bval ? 1 : 0;
    if (v.isFloatKind()) return static_cast<std::int32_t>(v.f[0]);
    return v.i[0];
}

std::uint32_t valueAsUInt(const Value& v) {
    return static_cast<std::uint32_t>(valueAsInt(v));
}

float valueAsFloat(const Value& v) {
    if (v.kind == Value::Kind::Bool) return v.bval ? 1.0f : 0.0f;
    if (v.isFloatKind()) return v.f[0];
    return static_cast<float>(v.i[0]);
}

bool valueAsBool(const Value& v) {
    if (v.kind == Value::Kind::Bool) return v.bval;
    if (v.isFloatKind()) return v.f[0] != 0.0f;
    return v.i[0] != 0;
}

Value typedScalarValue(const SpirvModule& module, std::uint32_t typeId,
                       std::int32_t i, std::uint32_t u, float f, bool b) {
    auto typeIt = module.types.find(typeId);
    if (typeIt == module.types.end()) return {};
    switch (typeIt->second.kind) {
        case TypeInfo::Kind::Bool:  return Value::makeBool(b);
        case TypeInfo::Kind::UInt:  return Value::makeUInt(u);
        case TypeInfo::Kind::Float: return Value::makeFloat(f);
        case TypeInfo::Kind::Int:   return Value::makeInt(i);
        default: return {};
    }
}

Value evalSpecConstantOp(const SpirvModule& module,
                         std::uint32_t resultTypeId,
                         std::uint32_t opcode,
                         const std::uint32_t* operands,
                         std::size_t operandCount) {
    auto constantAt = [&](std::size_t idx, Value& out) -> bool {
        if (idx >= operandCount) return false;
        auto it = module.constants.find(operands[idx]);
        if (it == module.constants.end()) return false;
        out = it->second;
        return true;
    };
    Value a, b, c;
    const bool haveA = constantAt(0, a);
    const bool haveB = constantAt(1, b);
    const bool haveC = constantAt(2, c);
    (void)haveC;
    if (!haveA) return {};

    switch (opcode) {
        case spv::OpSNegate:
            return typedScalarValue(module, resultTypeId, -valueAsInt(a),
                                    static_cast<std::uint32_t>(-valueAsInt(a)),
                                    -valueAsFloat(a), false);
        case spv::OpIAdd:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) + valueAsInt(b),
                                    valueAsUInt(a) + valueAsUInt(b),
                                    valueAsFloat(a) + valueAsFloat(b), false);
        case spv::OpISub:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) - valueAsInt(b),
                                    valueAsUInt(a) - valueAsUInt(b),
                                    valueAsFloat(a) - valueAsFloat(b), false);
        case spv::OpIMul:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) * valueAsInt(b),
                                    valueAsUInt(a) * valueAsUInt(b),
                                    valueAsFloat(a) * valueAsFloat(b), false);
        case spv::OpUDiv:
            if (!haveB || valueAsUInt(b) == 0u) return {};
            return typedScalarValue(module, resultTypeId, 0,
                                    valueAsUInt(a) / valueAsUInt(b),
                                    0.0f, false);
        case spv::OpSDiv:
            if (!haveB || valueAsInt(b) == 0) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) / valueAsInt(b),
                                    0, 0.0f, false);
        case spv::OpUMod:
            if (!haveB || valueAsUInt(b) == 0u) return {};
            return typedScalarValue(module, resultTypeId, 0,
                                    valueAsUInt(a) % valueAsUInt(b),
                                    0.0f, false);
        case spv::OpSRem:
        case spv::OpSMod:
            if (!haveB || valueAsInt(b) == 0) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) % valueAsInt(b),
                                    0, 0.0f, false);
        case spv::OpBitwiseAnd:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) & valueAsInt(b),
                                    valueAsUInt(a) & valueAsUInt(b),
                                    0.0f, false);
        case spv::OpBitwiseOr:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) | valueAsInt(b),
                                    valueAsUInt(a) | valueAsUInt(b),
                                    0.0f, false);
        case spv::OpBitwiseXor:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId,
                                    valueAsInt(a) ^ valueAsInt(b),
                                    valueAsUInt(a) ^ valueAsUInt(b),
                                    0.0f, false);
        case spv::OpFNegate:
            return typedScalarValue(module, resultTypeId, 0, 0u,
                                    -valueAsFloat(a), false);
        case spv::OpFAdd:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId, 0, 0u,
                                    valueAsFloat(a) + valueAsFloat(b), false);
        case spv::OpFSub:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId, 0, 0u,
                                    valueAsFloat(a) - valueAsFloat(b), false);
        case spv::OpFMul:
            if (!haveB) return {};
            return typedScalarValue(module, resultTypeId, 0, 0u,
                                    valueAsFloat(a) * valueAsFloat(b), false);
        case spv::OpFDiv:
            if (!haveB || valueAsFloat(b) == 0.0f) return {};
            return typedScalarValue(module, resultTypeId, 0, 0u,
                                    valueAsFloat(a) / valueAsFloat(b), false);
        case spv::OpLogicalAnd:
            if (!haveB) return {};
            return Value::makeBool(valueAsBool(a) && valueAsBool(b));
        case spv::OpLogicalOr:
            if (!haveB) return {};
            return Value::makeBool(valueAsBool(a) || valueAsBool(b));
        case spv::OpLogicalNot:
            return Value::makeBool(!valueAsBool(a));
        case spv::OpLogicalEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsBool(a) == valueAsBool(b));
        case spv::OpLogicalNotEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsBool(a) != valueAsBool(b));
        case spv::OpIEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsInt(a) == valueAsInt(b));
        case spv::OpINotEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsInt(a) != valueAsInt(b));
        case spv::OpUGreaterThan:
            if (!haveB) return {};
            return Value::makeBool(valueAsUInt(a) > valueAsUInt(b));
        case spv::OpUGreaterThanEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsUInt(a) >= valueAsUInt(b));
        case spv::OpULessThan:
            if (!haveB) return {};
            return Value::makeBool(valueAsUInt(a) < valueAsUInt(b));
        case spv::OpULessThanEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsUInt(a) <= valueAsUInt(b));
        case spv::OpSGreaterThan:
            if (!haveB) return {};
            return Value::makeBool(valueAsInt(a) > valueAsInt(b));
        case spv::OpSGreaterThanEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsInt(a) >= valueAsInt(b));
        case spv::OpSLessThan:
            if (!haveB) return {};
            return Value::makeBool(valueAsInt(a) < valueAsInt(b));
        case spv::OpSLessThanEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsInt(a) <= valueAsInt(b));
        case spv::OpFOrdEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsFloat(a) == valueAsFloat(b));
        case spv::OpFOrdNotEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsFloat(a) != valueAsFloat(b));
        case spv::OpFOrdLessThan:
            if (!haveB) return {};
            return Value::makeBool(valueAsFloat(a) < valueAsFloat(b));
        case spv::OpFOrdGreaterThan:
            if (!haveB) return {};
            return Value::makeBool(valueAsFloat(a) > valueAsFloat(b));
        case spv::OpFOrdLessThanEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsFloat(a) <= valueAsFloat(b));
        case spv::OpFOrdGreaterThanEqual:
            if (!haveB) return {};
            return Value::makeBool(valueAsFloat(a) >= valueAsFloat(b));
        case spv::OpSelect:
            if (!haveB || !haveC) return {};
            return valueAsBool(a) ? b : c;
        default:
            return {};
    }
}

bool SpirvModule::parse(
    const std::uint32_t* data,
    std::size_t count,
    const std::string* entryPointName,
    const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants) {
    if (count < 5 || data[0] != spv::MagicNumber) {
        parseError.clear();
        parseError = "bad SPIR-V magic";
        return false;
    }
    bound = 0;
    words.clear();
    types.clear();
    constants.clear();
    matrixConstants.clear();
    constantComposites.clear();
    variables.clear();
    decorations.clear();
    memberDecorations.clear();
    names.clear();
    memberNames0.clear();
    memberNames.clear();
    extInstImports.clear();
    entryPoint = 0;
    entryInterface.clear();
    executionModes.clear();
    functions.clear();
    funcBodyStart = 0;
    funcBodyEnd = 0;
    haveFuncBody = false;
    parseError.clear();

    bound = data[3];
    words.assign(data, data + count);

    std::size_t i = 5;
    bool inFunctionBody = false;
    std::size_t currentFuncStart = 0;
    std::uint32_t currentFuncId = 0;
    FunctionInfo currentFunc;
    const bool wantsEntryPoint =
        entryPointName != nullptr && !entryPointName->empty();
    bool haveSelectedEntryPoint = false;
    bool haveFallbackEntryPoint = false;
    std::uint32_t fallbackEntryPoint = 0;
    std::vector<std::uint32_t> fallbackEntryInterface;
    struct PendingExecutionMode {
        std::uint32_t entryPointId = 0;
        std::uint32_t mode = 0;
        std::vector<std::uint32_t> operands;
    };
    std::vector<PendingExecutionMode> pendingExecutionModes;
    while (i < count) {
        const std::uint32_t inst = data[i];
        const std::uint16_t opcode = inst & 0xFFFF;
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || i + wc > count) {
            parseError = "malformed instruction";
            return false;
        }
        const std::uint32_t* w = data + i + 1;

        switch (opcode) {
            case spv::OpExtInstImport: {
                if (wc >= 3) {
                    std::size_t j = i + 2;
                    std::string name = readLiteralString(data, j, count);
                    if (name == "GLSL.std.450") {
                        extInstImports[w[0]] = 1;
                    } else if (name == "SPV_AMD_shader_trinary_minmax") {
                        extInstImports[w[0]] = 2;
                    }
                }
                break;
            }
            case spv::OpEntryPoint: {
                if (wc >= 3) {
                    const std::uint32_t candidateEntryPoint = w[1];
                    std::size_t j = i + 3;
                    std::string candidateName = readLiteralString(data, j, count);
                    std::vector<std::uint32_t> candidateInterface;
                    while (j < i + wc) candidateInterface.push_back(data[j++]);
                    if (!haveFallbackEntryPoint) {
                        fallbackEntryPoint = candidateEntryPoint;
                        fallbackEntryInterface = candidateInterface;
                        haveFallbackEntryPoint = true;
                    }
                    const bool selectCandidate =
                        (!wantsEntryPoint && !haveSelectedEntryPoint) ||
                        (wantsEntryPoint && candidateName == *entryPointName);
                    if (selectCandidate) {
                        entryPoint = candidateEntryPoint;
                        entryInterface = std::move(candidateInterface);
                        haveSelectedEntryPoint = true;
                    }
                }
                break;
            }
            case spv::OpExecutionMode: {
                if (wc >= 3) {
                    PendingExecutionMode pending;
                    pending.entryPointId = w[0];
                    pending.mode = w[1];
                    for (std::uint32_t k = 2; k < static_cast<std::uint32_t>(wc - 1); ++k) {
                        pending.operands.push_back(w[k]);
                    }
                    pendingExecutionModes.push_back(std::move(pending));
                }
                break;
            }
            case spv::OpName: {
                if (wc >= 3) {
                    std::size_t j = i + 2;
                    names[w[0]] = readLiteralString(data, j, count);
                }
                break;
            }
            case spv::OpMemberName: {
                if (wc >= 4) {
                    const std::uint32_t structId = w[0];
                    const std::uint32_t memberIdx = w[1];
                    std::size_t j = i + 3;
                    std::string mname = readLiteralString(data, j, count);
                    if (memberIdx == 0) memberNames0[structId] = mname;
                    memberNames[structId][memberIdx] = std::move(mname);
                }
                break;
            }
            case spv::OpDecorate: {
                if (wc < 3) break;
                const std::uint32_t target = w[0];
                const std::uint32_t deco = w[1];
                if (deco == spv::DecorationLocation && wc >= 4) {
                    decorations[target].hasLocation = true;
                    decorations[target].location = w[2];
                } else if (deco == spv::DecorationComponent && wc >= 4) {
                    decorations[target].hasComponent = true;
                    decorations[target].component = w[2];
                } else if (deco == spv::DecorationBuiltIn && wc >= 4) {
                    decorations[target].hasBuiltIn = true;
                    decorations[target].builtIn = w[2];
                } else if (deco == spv::DecorationFlat) {
                    decorations[target].isFlat = true;
                } else if (deco == spv::DecorationNoPerspective) {
                    decorations[target].isNoPerspective = true;
                } else if (deco == spv::DecorationCentroid) {
                    decorations[target].isCentroid = true;
                } else if (deco == spv::DecorationPatch) {
                    decorations[target].isPatch = true;
                } else if (deco == spv::DecorationBlock) {
                    decorations[target].isBlock = true;
                } else if (deco == spv::DecorationBufferBlock) {
                    decorations[target].isBlock = true;
                    decorations[target].isBufferBlock = true;
                } else if (deco == spv::DecorationArrayStride && wc >= 4) {
                    decorations[target].hasArrayStride = true;
                    decorations[target].arrayStride = w[2];
                } else if (deco == spv::DecorationMatrixStride && wc >= 4) {
                    decorations[target].hasMatrixStride = true;
                    decorations[target].matrixStride = w[2];
                } else if (deco == spv::DecorationRowMajor) {
                    decorations[target].isRowMajor = true;
                } else if (deco == spv::DecorationColMajor) {
                    decorations[target].isColMajor = true;
                } else if (deco == spv::DecorationBinding && wc >= 4) {
                    decorations[target].hasBinding = true;
                    decorations[target].binding = w[2];
                } else if (deco == spv::DecorationDescriptorSet && wc >= 4) {
                    decorations[target].hasDescriptorSet = true;
                    decorations[target].descriptorSet = w[2];
                } else if (deco == spv::DecorationSpecId && wc >= 4) {
                    decorations[target].hasSpecId = true;
                    decorations[target].specId = w[2];
                } else if (deco == spv::DecorationOffset && wc >= 4) {
                    decorations[target].hasOffset = true;
                    decorations[target].offset = w[2];
                } else if (deco == spv::DecorationStream && wc >= 4) {
                    // Sprint 8 #9-C (CKPT96): GLSL `layout(stream=N) out`
                    // → DecorationStream on the OpVariable. Used by
                    // writeGsXfbAndCheckDiscard to route per-stream BO
                    // writes for multi-stream GS programs.
                    decorations[target].hasStream = true;
                    decorations[target].stream = w[2];
                } else if (deco == spv::DecorationXfbBuffer && wc >= 4) {
                    decorations[target].hasXfbBuffer = true;
                    decorations[target].xfbBuffer = w[2];
                } else if (deco == spv::DecorationXfbStride && wc >= 4) {
                    decorations[target].hasXfbStride = true;
                    decorations[target].xfbStride = w[2];
                }
                break;
            }
            case spv::OpMemberDecorate: {
                if (wc < 4) break;
                const std::uint32_t target = w[0];
                const std::uint32_t member = w[1];
                const std::uint32_t deco = w[2];
                if (deco == spv::DecorationBuiltIn && wc >= 5) {
                    memberDecorations[target].perMember[member].hasBuiltIn = true;
                    memberDecorations[target].perMember[member].builtIn = w[3];
                } else if (deco == spv::DecorationLocation && wc >= 5) {
                    memberDecorations[target].perMember[member].hasLocation = true;
                    memberDecorations[target].perMember[member].location = w[3];
                } else if (deco == spv::DecorationComponent && wc >= 5) {
                    memberDecorations[target].perMember[member].hasComponent = true;
                    memberDecorations[target].perMember[member].component = w[3];
                } else if (deco == spv::DecorationPatch) {
                    memberDecorations[target].perMember[member].isPatch = true;
                } else if (deco == spv::DecorationOffset && wc >= 5) {
                    memberDecorations[target].perMember[member].hasOffset = true;
                    memberDecorations[target].perMember[member].offset = w[3];
                } else if (deco == spv::DecorationXfbBuffer && wc >= 5) {
                    memberDecorations[target].perMember[member].hasXfbBuffer = true;
                    memberDecorations[target].perMember[member].xfbBuffer = w[3];
                } else if (deco == spv::DecorationXfbStride && wc >= 5) {
                    memberDecorations[target].perMember[member].hasXfbStride = true;
                    memberDecorations[target].perMember[member].xfbStride = w[3];
                } else if (deco == spv::DecorationArrayStride && wc >= 5) {
                    memberDecorations[target].perMember[member].hasArrayStride = true;
                    memberDecorations[target].perMember[member].arrayStride = w[3];
                } else if (deco == spv::DecorationMatrixStride && wc >= 5) {
                    memberDecorations[target].perMember[member].hasMatrixStride = true;
                    memberDecorations[target].perMember[member].matrixStride = w[3];
                } else if (deco == spv::DecorationRowMajor) {
                    memberDecorations[target].perMember[member].isRowMajor = true;
                } else if (deco == spv::DecorationColMajor) {
                    memberDecorations[target].perMember[member].isColMajor = true;
                }
                break;
            }
            case spv::OpTypeVoid:  types[w[0]] = {TypeInfo::Kind::Void};  break;
            case spv::OpTypeBool:  types[w[0]] = {TypeInfo::Kind::Bool};  break;
            case spv::OpTypeInt: {
                TypeInfo t;
                const bool isSigned = (wc >= 4 && w[2] != 0);
                t.kind = isSigned ? TypeInfo::Kind::Int : TypeInfo::Kind::UInt;
                t.elementScalarWidth = (wc >= 3 && w[1] >= 8) ? (w[1] / 8) : 4;
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeFloat: {
                TypeInfo t;
                t.kind = TypeInfo::Kind::Float;
                t.elementScalarWidth = (wc >= 3 && w[1] >= 8) ? (w[1] / 8) : 4;
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeVector: {
                TypeInfo t;
                t.componentType = w[1];
                t.count = w[2];
                if      (t.count == 2) t.kind = TypeInfo::Kind::Vec2;
                else if (t.count == 3) t.kind = TypeInfo::Kind::Vec3;
                else if (t.count == 4) t.kind = TypeInfo::Kind::Vec4;
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeMatrix: {
                TypeInfo t;
                t.kind = TypeInfo::Kind::Matrix;
                t.componentType = w[1];
                t.count = w[2];
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeArray: {
                TypeInfo t;
                t.kind = TypeInfo::Kind::Array;
                t.componentType = w[1];
                t.arrayLengthConstId = w[2];
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeRuntimeArray: {
                // Unbounded array. Only meaningful inside StorageBuffer /
                // UBO blocks. Byte stride lives in the DecorationArrayStride
                // decoration (already parsed above). The element scalar
                // width is computed on demand via `scalarWidth` when
                // needed — we don't know the array length so the total
                // storage allocation is driven by the caller's buffer
                // map (phase 3f-3).
                TypeInfo t;
                t.kind = TypeInfo::Kind::RuntimeArray;
                t.componentType = w[1];
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeStruct: {
                TypeInfo t;
                t.kind = TypeInfo::Kind::Struct;
                for (std::uint32_t k = 1; k < wc - 1; ++k) {
                    t.memberTypes.push_back(w[k]);
                }
                types[w[0]] = t;
                break;
            }
            case spv::OpTypePointer: {
                TypeInfo t;
                t.kind = TypeInfo::Kind::Pointer;
                t.storageClass = w[1];
                t.pointeeType = w[2];
                types[w[0]] = t;
                break;
            }
            case spv::OpTypeFunction: {
                TypeInfo t;
                t.kind = TypeInfo::Kind::Function;
                t.returnType = w[1];
                types[w[0]] = t;
                break;
            }
            case spv::OpConstant: {
                const std::size_t literalWords = wc > 3 ? static_cast<std::size_t>(wc - 3) : 0;
                constants[w[1]] = makeScalarConstantValue(types, w[0], w + 2, literalWords);
                break;
            }
            case spv::OpConstantTrue:  constants[w[1]] = Value::makeBool(true);  break;
            case spv::OpConstantFalse: constants[w[1]] = Value::makeBool(false); break;
            case spv::OpSpecConstant: {
                std::uint32_t overrideValue = 0;
                if (specializationOverride(
                        decorations, specializationConstants, w[1], overrideValue)) {
                    constants[w[1]] = makeScalarConstantValue(types, w[0], &overrideValue, 1);
                } else {
                    const std::size_t literalWords = wc > 3 ? static_cast<std::size_t>(wc - 3) : 0;
                    constants[w[1]] = makeScalarConstantValue(types, w[0], w + 2, literalWords);
                }
                break;
            }
            case spv::OpSpecConstantTrue: {
                std::uint32_t overrideValue = 0;
                constants[w[1]] = Value::makeBool(
                    specializationOverride(decorations, specializationConstants, w[1], overrideValue)
                        ? overrideValue != 0
                        : true);
                break;
            }
            case spv::OpSpecConstantFalse: {
                std::uint32_t overrideValue = 0;
                constants[w[1]] = Value::makeBool(
                    specializationOverride(decorations, specializationConstants, w[1], overrideValue)
                        ? overrideValue != 0
                        : false);
                break;
            }
            case spv::OpConstantComposite: {
                ConstantCompositeInfo compositeInfo;
                compositeInfo.typeId = w[0];
                const std::size_t operandCount = wc > 0 ? static_cast<std::size_t>(wc - 1) : 0;
                if (operandCount > 2) {
                    compositeInfo.constituents.assign(w + 2, w + operandCount);
                }
                constantComposites[w[1]] = std::move(compositeInfo);
                auto typeIt = types.find(w[0]);
                Value v;
                if (typeIt != types.end()) {
                    const TypeInfo& t = typeIt->second;
                    if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
                        t.kind == TypeInfo::Kind::Vec4) {
                        const auto& compT = types[t.componentType];
                        const bool isFloat = (compT.kind == TypeInfo::Kind::Float);
                        if (isFloat) {
                            v.kind = (t.count == 2) ? Value::Kind::Float2 :
                                     (t.count == 3) ? Value::Kind::Float3 : Value::Kind::Float4;
                            for (std::uint32_t k = 0; k < t.count && (2 + k) < operandCount; ++k) {
                                auto cIt = constants.find(w[2 + k]);
                                if (cIt != constants.end()) v.f[k] = cIt->second.f[0];
                            }
                        } else {
                            v.kind = (t.count == 2) ? Value::Kind::Int2 :
                                     (t.count == 3) ? Value::Kind::Int3 : Value::Kind::Int4;
                            const bool isBool = (compT.kind == TypeInfo::Kind::Bool);
                            for (std::uint32_t k = 0; k < t.count && (2 + k) < operandCount; ++k) {
                                auto cIt = constants.find(w[2 + k]);
                                if (cIt != constants.end()) {
                                    v.i[k] = isBool
                                        ? (cIt->second.bval ? 1 : 0)
                                        : cIt->second.i[0];
                                    if (cIt->second.has64) {
                                        v.l[k] = cIt->second.l[0];
                                        v.has64 = true;
                                    }
                                }
                            }
                        }
                    } else if (t.kind == TypeInfo::Kind::Matrix) {
                        std::vector<Value> columns;
                        columns.reserve(operandCount > 2 ? operandCount - 2 : 0);
                        for (std::uint32_t k = 2; k < operandCount; ++k) {
                            auto cIt = constants.find(w[k]);
                            if (cIt != constants.end()) {
                                columns.push_back(cIt->second);
                            }
                        }
                        if (!columns.empty()) {
                            matrixConstants[w[1]] = std::move(columns);
                        }
                    }
                }
                constants[w[1]] = v;
                break;
            }
            case spv::OpSpecConstantComposite: {
                ConstantCompositeInfo compositeInfo;
                compositeInfo.typeId = w[0];
                const std::size_t operandCount = wc > 0 ? static_cast<std::size_t>(wc - 1) : 0;
                if (operandCount > 2) {
                    compositeInfo.constituents.assign(w + 2, w + operandCount);
                }
                constantComposites[w[1]] = std::move(compositeInfo);
                auto typeIt = types.find(w[0]);
                Value v;
                if (typeIt != types.end()) {
                    const TypeInfo& t = typeIt->second;
                    if (t.kind == TypeInfo::Kind::Vec2 || t.kind == TypeInfo::Kind::Vec3 ||
                        t.kind == TypeInfo::Kind::Vec4) {
                        const auto& compT = types[t.componentType];
                        const bool isFloat = (compT.kind == TypeInfo::Kind::Float);
                        if (isFloat) {
                            v.kind = (t.count == 2) ? Value::Kind::Float2 :
                                     (t.count == 3) ? Value::Kind::Float3 : Value::Kind::Float4;
                            for (std::uint32_t k = 0; k < t.count && (2 + k) < operandCount; ++k) {
                                auto cIt = constants.find(w[2 + k]);
                                if (cIt != constants.end()) v.f[k] = cIt->second.f[0];
                            }
                        } else {
                            v.kind = (t.count == 2) ? Value::Kind::Int2 :
                                     (t.count == 3) ? Value::Kind::Int3 : Value::Kind::Int4;
                            const bool isBool = (compT.kind == TypeInfo::Kind::Bool);
                            for (std::uint32_t k = 0; k < t.count && (2 + k) < operandCount; ++k) {
                                auto cIt = constants.find(w[2 + k]);
                                if (cIt != constants.end()) {
                                    v.i[k] = isBool
                                        ? (cIt->second.bval ? 1 : 0)
                                        : cIt->second.i[0];
                                    if (cIt->second.has64) {
                                        v.l[k] = cIt->second.l[0];
                                        v.has64 = true;
                                    }
                                }
                            }
                        }
                    }
                }
                constants[w[1]] = v;
                break;
            }
            case spv::OpSpecConstantOp: {
                const std::size_t operandCount = wc > 4 ? static_cast<std::size_t>(wc - 4) : 0;
                constants[w[1]] = evalSpecConstantOp(
                    *this, w[0], w[2], w + 3, operandCount);
                break;
            }
            case spv::OpVariable: {
                VariableInfo vi;
                vi.typeId = w[0];
                vi.storageClass = w[2];
                auto nameIt = names.find(w[1]);
                if (nameIt != names.end()) vi.name = nameIt->second;
                variables[w[1]] = vi;
                break;
            }
            case spv::OpFunction: {
                if (!inFunctionBody) {
                    inFunctionBody = true;
                    currentFuncStart = i + wc;
                    currentFunc = FunctionInfo{};
                    if (wc >= 5) {
                        currentFunc.returnTypeId = w[0];
                        currentFuncId = w[1];
                        currentFunc.functionTypeId = w[3];
                    } else {
                        currentFuncId = 0;
                    }
                }
                break;
            }
            case spv::OpFunctionParameter: {
                if (inFunctionBody && wc >= 3) {
                    currentFunc.parameterTypeIds.push_back(w[0]);
                    currentFunc.parameters.push_back(w[1]);
                }
                break;
            }
            case spv::OpFunctionEnd: {
                if (inFunctionBody) {
                    currentFunc.bodyStart = currentFuncStart;
                    currentFunc.bodyEnd = i;
                    if (currentFuncId != 0) {
                        functions[currentFuncId] = currentFunc;
                    }
                    if (!haveFuncBody) {
                        funcBodyStart = currentFuncStart;
                        funcBodyEnd = i;
                        haveFuncBody = true;
                    }
                }
                inFunctionBody = false;
                currentFuncId = 0;
                currentFunc = FunctionInfo{};
                break;
            }
            default:
                break;
        }
        i += wc;
    }
    if (!haveSelectedEntryPoint && haveFallbackEntryPoint) {
        entryPoint = fallbackEntryPoint;
        entryInterface = std::move(fallbackEntryInterface);
    }
    for (auto& pending : pendingExecutionModes) {
        if (pending.entryPointId == entryPoint) {
            executionModes[pending.mode] = std::move(pending.operands);
        }
    }
    auto entryIt = functions.find(entryPoint);
    if (entryIt != functions.end()) {
        funcBodyStart = entryIt->second.bodyStart;
        funcBodyEnd = entryIt->second.bodyEnd;
        haveFuncBody = true;
    }
    return true;
}

namespace {

const TypeInfo* interfaceTypeOf(const SpirvModule& mod, std::uint32_t id) {
    const auto it = mod.types.find(id);
    return it == mod.types.end() ? nullptr : &it->second;
}

// The length of an array type, or 1 when it is not a constant above zero
// (the translator counts such a dimension as one).
std::uint32_t interfaceArrayLength(const SpirvModule& mod, const TypeInfo& array) {
    if (array.kind != TypeInfo::Kind::Array) return 1u;
    const auto length = mod.constants.find(array.arrayLengthConstId);
    if (length == mod.constants.end() || length->second.i[0] <= 0) return 1u;
    return static_cast<std::uint32_t>(length->second.i[0]);
}

bool interfaceScalarIs64(const SpirvModule& mod, std::uint32_t scalarType) {
    const TypeInfo* scalar = interfaceTypeOf(mod, scalarType);
    return scalar != nullptr && scalar->elementScalarWidth == 8;
}

// The locations a value of the type occupies (GLSL 4.60 section 4.4.1): one
// a scalar, vector and matrix column, two for a 64-bit vector of three or
// four components; an array its length times its element's; a structure the
// sum of its members'.
std::uint32_t interfaceLocationSpan(const SpirvModule& mod, std::uint32_t typeId,
                                    int depth = 0) {
    const TypeInfo* type = interfaceTypeOf(mod, typeId);
    if (type == nullptr || depth > 32) return 1u;
    switch (type->kind) {
        case TypeInfo::Kind::Pointer:
            return interfaceLocationSpan(mod, type->pointeeType, depth + 1);
        case TypeInfo::Kind::Array:
        case TypeInfo::Kind::RuntimeArray:
            return interfaceArrayLength(mod, *type) *
                   interfaceLocationSpan(mod, type->componentType, depth + 1);
        case TypeInfo::Kind::Struct: {
            std::uint32_t total = 0;
            for (const std::uint32_t member : type->memberTypes) {
                total += interfaceLocationSpan(mod, member, depth + 1);
            }
            return total > 0u ? total : 1u;
        }
        case TypeInfo::Kind::Matrix: {
            const TypeInfo* column = interfaceTypeOf(mod, type->componentType);
            const bool wide = column != nullptr && column->count > 2u &&
                              interfaceScalarIs64(mod, column->componentType);
            return std::max<std::uint32_t>(type->count, 1u) * (wide ? 2u : 1u);
        }
        case TypeInfo::Kind::Vec3:
        case TypeInfo::Kind::Vec4:
            return interfaceScalarIs64(mod, type->componentType) ? 2u : 1u;
        default:
            return 1u;
    }
}

// The type spelled out, so that two modules' types compare.
std::string interfaceTypeKey(const SpirvModule& mod, std::uint32_t typeId,
                             int depth = 0) {
    const TypeInfo* type = interfaceTypeOf(mod, typeId);
    if (type == nullptr || depth > 32) return "?";
    const std::string bits = std::to_string(type->elementScalarWidth * 8u);
    switch (type->kind) {
        case TypeInfo::Kind::Bool: return "b";
        case TypeInfo::Kind::Int: return "i" + bits;
        case TypeInfo::Kind::UInt: return "u" + bits;
        case TypeInfo::Kind::Float: return "f" + bits;
        case TypeInfo::Kind::Vec2:
        case TypeInfo::Kind::Vec3:
        case TypeInfo::Kind::Vec4:
            return "v" + std::to_string(type->count) +
                   interfaceTypeKey(mod, type->componentType, depth + 1);
        case TypeInfo::Kind::Matrix:
            return "m" + std::to_string(type->count) +
                   interfaceTypeKey(mod, type->componentType, depth + 1);
        case TypeInfo::Kind::Array:
            return "a" + std::to_string(interfaceArrayLength(mod, *type)) + "(" +
                   interfaceTypeKey(mod, type->componentType, depth + 1) + ")";
        case TypeInfo::Kind::RuntimeArray:
            return "r(" + interfaceTypeKey(mod, type->componentType, depth + 1) + ")";
        case TypeInfo::Kind::Pointer:
            return interfaceTypeKey(mod, type->pointeeType, depth + 1);
        case TypeInfo::Kind::Struct: {
            std::string key = "s{";
            for (const std::uint32_t member : type->memberTypes) {
                key += interfaceTypeKey(mod, member, depth + 1) + ";";
            }
            return key + "}";
        }
        default:
            return "?";
    }
}

bool interfaceStructHasBuiltInMember(const SpirvModule& mod, std::uint32_t structId) {
    const auto members = mod.memberDecorations.find(structId);
    if (members == mod.memberDecorations.end()) return false;
    for (const auto& member : members->second.perMember) {
        if (member.second.hasBuiltIn) return true;
    }
    return false;
}

// The names a side of an interface matches with: its variables' and the
// members' of its blocks.
std::unordered_set<std::string> interfaceMatchNames(const SpirvModule& mod,
                                                    std::uint32_t storageClass) {
    std::unordered_set<std::string> names;
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != storageClass) continue;
        if (!info.name.empty()) names.insert(info.name);
        const TypeInfo* pointer = interfaceTypeOf(mod, info.typeId);
        std::uint32_t base = pointer != nullptr ? pointer->pointeeType : 0u;
        for (const TypeInfo* type = interfaceTypeOf(mod, base);
             type != nullptr && (type->kind == TypeInfo::Kind::Array ||
                                 type->kind == TypeInfo::Kind::RuntimeArray);
             type = interfaceTypeOf(mod, base)) {
            base = type->componentType;
        }
        const auto members = mod.memberNames.find(base);
        if (members == mod.memberNames.end()) continue;
        for (const auto& member : members->second) {
            if (!member.second.empty()) names.insert(member.second);
        }
    }
    return names;
}

}  // namespace

std::vector<InterfaceSlot> numberInterfaceInNameOrder(
    const SpirvModule& mod, std::uint32_t storageClass, bool perVertexArrayed) {
    const std::unordered_set<std::uint32_t> inEntryPoint(mod.entryInterface.begin(),
                                                         mod.entryInterface.end());
    struct Pending {
        std::size_t slot = 0;
        std::uint32_t span = 1;
        std::string sortKey;
    };
    std::vector<InterfaceSlot> slots;
    std::vector<Pending> pending;
    std::uint32_t firstFree = 0;
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != storageClass || inEntryPoint.count(varId) == 0) {
            continue;
        }
        const auto decoration = mod.decorations.find(varId);
        if (decoration != mod.decorations.end() && decoration->second.hasBuiltIn) {
            continue;
        }
        const TypeInfo* pointer = interfaceTypeOf(mod, info.typeId);
        if (pointer == nullptr || pointer->kind != TypeInfo::Kind::Pointer) continue;
        // The element of a per-vertex array, and the arrays' innermost type.
        std::uint32_t element = pointer->pointeeType;
        const TypeInfo* outer = interfaceTypeOf(mod, element);
        std::uint32_t outerElements = 1;
        if (perVertexArrayed && outer != nullptr &&
            (outer->kind == TypeInfo::Kind::Array ||
             outer->kind == TypeInfo::Kind::RuntimeArray)) {
            element = outer->componentType;
        }
        std::uint32_t base = element;
        for (const TypeInfo* type = interfaceTypeOf(mod, base);
             type != nullptr && (type->kind == TypeInfo::Kind::Array ||
                                 type->kind == TypeInfo::Kind::RuntimeArray);
             type = interfaceTypeOf(mod, base)) {
            outerElements *= interfaceArrayLength(mod, *type);
            base = type->componentType;
        }
        const TypeInfo* baseType = interfaceTypeOf(mod, base);
        const bool isStruct =
            baseType != nullptr && baseType->kind == TypeInfo::Kind::Struct;
        if (isStruct && interfaceStructHasBuiltInMember(mod, base)) continue;

        InterfaceSlot slot;
        slot.varId = varId;
        slot.name = info.name;
        slot.aggregate = isStruct;
        slot.typeKey = interfaceTypeKey(mod, element);
        const std::uint32_t span = interfaceLocationSpan(mod, element);
        if (decoration != mod.decorations.end() && decoration->second.hasLocation) {
            slot.placed = true;
            slot.number = decoration->second.location;
            slot.component = decoration->second.hasComponent
                ? decoration->second.component : 0u;
            firstFree = std::max(firstFree, slot.number + span);
        }
        // A block placed by its members' qualifiers: the members take their
        // locations and the elements of an array of the block follow.
        bool memberPlaced = false;
        std::uint32_t membersEnd = 0;
        if (isStruct) {
            const auto members = mod.memberDecorations.find(base);
            if (members != mod.memberDecorations.end()) {
                for (std::size_t m = 0; m < baseType->memberTypes.size(); ++m) {
                    const auto member =
                        members->second.perMember.find(static_cast<std::uint32_t>(m));
                    if (member == members->second.perMember.end() ||
                        !member->second.hasLocation) {
                        continue;
                    }
                    const std::uint32_t end = member->second.location +
                        interfaceLocationSpan(mod, baseType->memberTypes[m]);
                    membersEnd = memberPlaced ? std::max(membersEnd, end) : end;
                    memberPlaced = true;
                }
            }
        }
        if (memberPlaced) {
            slot.placed = true;
            firstFree = std::max(
                firstFree, membersEnd + (outerElements - 1u) *
                                            interfaceLocationSpan(mod, base));
        }
        if (slot.placed) {
            slots.push_back(std::move(slot));
            continue;
        }
        if (slot.name.empty()) {
            return {};
        }
        const auto typeName = isStruct ? mod.names.find(base) : mod.names.end();
        Pending entry;
        entry.slot = slots.size();
        entry.span = span;
        entry.sortKey = (typeName != mod.names.end() && !typeName->second.empty())
            ? typeName->second : slot.name;
        pending.push_back(std::move(entry));
        slots.push_back(std::move(slot));
    }
    std::sort(pending.begin(), pending.end(),
              [](const Pending& a, const Pending& b) { return a.sortKey < b.sortKey; });
    for (std::size_t k = 1; k < pending.size(); ++k) {
        if (pending[k].sortKey == pending[k - 1].sortKey) {
            return {};
        }
    }
    std::uint32_t next = firstFree;
    for (const Pending& entry : pending) {
        slots[entry.slot].number = next;
        next += entry.span;
    }
    return slots;
}

std::unordered_map<std::uint32_t, std::uint32_t> pairInputsByNameOrder(
    const SpirvModule& producer, const SpirvModule& consumer,
    bool consumerPerVertexArrayed) {
    constexpr std::uint32_t kStorageClassInput = 1;
    constexpr std::uint32_t kStorageClassOutput = 3;
    std::unordered_map<std::uint32_t, std::uint32_t> pairs;
    const std::vector<InterfaceSlot> outputs =
        numberInterfaceInNameOrder(producer, kStorageClassOutput, false);
    const std::vector<InterfaceSlot> inputs =
        numberInterfaceInNameOrder(consumer, kStorageClassInput,
                                   consumerPerVertexArrayed);
    if (outputs.empty() || inputs.empty()) return pairs;
    // The compatibility rewrite carries built-in values in varyings of its
    // own; an interface that holds them keeps matching by name.
    const auto rewritten = [](const InterfaceSlot& slot) {
        return slot.name.compare(0, 6, "appgl_") == 0;
    };
    if (std::any_of(outputs.begin(), outputs.end(), rewritten) ||
        std::any_of(inputs.begin(), inputs.end(), rewritten)) {
        return pairs;
    }
    const std::unordered_set<std::string> outputNames =
        interfaceMatchNames(producer, kStorageClassOutput);
    const std::unordered_set<std::string> inputNames =
        interfaceMatchNames(consumer, kStorageClassInput);
    // The outputs that may be read by number: whole variables at component
    // 0 that no input names. A number two outputs claim pairs with none.
    std::unordered_map<std::uint32_t, const InterfaceSlot*> byNumber;
    std::unordered_set<std::uint32_t> claimedTwice;
    for (const InterfaceSlot& output : outputs) {
        if (output.number == ~0u || output.component != 0u) continue;
        if (!byNumber.emplace(output.number, &output).second) {
            claimedTwice.insert(output.number);
        }
    }
    for (const InterfaceSlot& input : inputs) {
        if (input.placed || input.aggregate || input.number == ~0u ||
            outputNames.count(input.name) != 0 ||
            claimedTwice.count(input.number) != 0) {
            continue;
        }
        const auto found = byNumber.find(input.number);
        if (found == byNumber.end()) continue;
        const InterfaceSlot& output = *found->second;
        if (output.aggregate || output.name.empty() ||
            inputNames.count(output.name) != 0 ||
            output.typeKey != input.typeKey) {
            continue;
        }
        pairs.emplace(input.varId, output.varId);
    }
    return pairs;
}

}  // namespace appgl::interp
