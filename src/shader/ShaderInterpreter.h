#ifndef APPGL_SHADER_SHADER_INTERPRETER_H
#define APPGL_SHADER_SHADER_INTERPRETER_H

// Shared SPIR-V structures + parse helpers used by both the Geometry
// Shader CPU emulator and the Tessellation CPU emulator. Everything
// lives in `appgl::interp::` so call sites can pull in just the pieces
// they need without rolling their own SPIR-V parser.
//
// The full `Interpreter` class (which walks function bodies and
// executes instructions) remains in GeometryShaderEmulator.cpp's
// translation unit for now — only the module-reader half is shared.
// Tess-emul uses the SpirvModule + its lookup tables to answer
// "what's my execution mode, which variables are decorated
// BuiltInTessLevelOuter, etc." without needing to re-run the
// interpreter's dispatch loop.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

namespace appgl::interp {

// ─── Value model ────────────────────────────────────────────────────

struct Value {
    enum class Kind : std::uint8_t {
        Float, Float2, Float3, Float4,
        Int,   Int2,   Int3,   Int4,
        UInt,  UInt2,  UInt3,  UInt4,
        Bool,  Invalid
    };
    Kind kind = Kind::Invalid;
    std::array<float, 4> f{0, 0, 0, 0};
    std::array<double, 4> d{0, 0, 0, 0};
    std::array<std::int32_t, 4> i{0, 0, 0, 0};
    bool bval = false;
    bool hasDouble = false;
    // The 64-bit integer lane. i[k] always holds the low 32 bits, so a
    // 32-bit consumer keeps working on the low word; once has64 is set,
    // l[k] holds the whole value (an unsigned value as its bit pattern).
    std::array<std::int64_t, 4> l{0, 0, 0, 0};
    bool has64 = false;

    static Value makeFloat(float v) { Value r; r.kind = Kind::Float; r.f[0] = v; r.d[0] = static_cast<double>(v); return r; }
    static Value makeInt(std::int32_t v) { Value r; r.kind = Kind::Int; r.i[0] = v; return r; }
    static Value makeUInt(std::uint32_t v) { Value r; r.kind = Kind::UInt; r.i[0] = static_cast<std::int32_t>(v); return r; }
    static Value makeBool(bool v) { Value r; r.kind = Kind::Bool; r.bval = v; return r; }
    static Value makeInt64(std::int64_t v) { Value r; r.kind = Kind::Int; r.setWide(0, v); return r; }
    static Value makeUInt64(std::uint64_t v) { Value r; r.kind = Kind::UInt; r.setWide(0, static_cast<std::int64_t>(v)); return r; }

    // The value of lane k as 64 bits: the sidecar when it is set, else the
    // 32-bit lane widened by the kind's signedness.
    std::int64_t wide(int k) const {
        if (has64) return l[k];
        const bool isUnsigned = kind == Kind::UInt || kind == Kind::UInt2 || kind == Kind::UInt3 || kind == Kind::UInt4;
        return isUnsigned ? static_cast<std::int64_t>(static_cast<std::uint32_t>(i[k])) : static_cast<std::int64_t>(i[k]);
    }
    // Lane k as 64 bits for an operation that fixes the signedness itself (a
    // signed or unsigned comparison, extension or conversion): a 32-bit lane
    // widens by the operation, not by the kind recorded for the value.
    std::int64_t wideAs(int k, bool unsignedOperation) const {
        if (has64) return l[k];
        return unsignedOperation ? static_cast<std::int64_t>(static_cast<std::uint32_t>(i[k])) : static_cast<std::int64_t>(i[k]);
    }
    void setWide(int k, std::int64_t x) {
        l[k] = x;
        i[k] = static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(x) & 0xffffffffull));
        has64 = true;
    }

    int componentCount() const {
        switch (kind) {
            case Kind::Float2: case Kind::Int2: case Kind::UInt2: return 2;
            case Kind::Float3: case Kind::Int3: case Kind::UInt3: return 3;
            case Kind::Float4: case Kind::Int4: case Kind::UInt4: return 4;
            default: return 1;
        }
    }
    bool isFloatKind() const {
        return kind == Kind::Float || kind == Kind::Float2 ||
               kind == Kind::Float3 || kind == Kind::Float4;
    }
    bool isIntKind() const {
        return kind == Kind::Int || kind == Kind::Int2 ||
               kind == Kind::Int3 || kind == Kind::Int4 ||
               kind == Kind::UInt || kind == Kind::UInt2 ||
               kind == Kind::UInt3 || kind == Kind::UInt4;
    }
};

// ─── Type table ─────────────────────────────────────────────────────

struct TypeInfo {
    enum class Kind { Void, Bool, Int, UInt, Float,
                      Vec2, Vec3, Vec4,
                      Matrix, Array, RuntimeArray, Struct, Pointer, Function,
                      Unknown };
    Kind kind = Kind::Unknown;
    std::uint32_t componentType = 0;
    std::uint32_t count = 0;
    std::uint32_t arrayLengthConstId = 0;
    std::vector<std::uint32_t> memberTypes;
    std::uint32_t storageClass = 0;
    std::uint32_t pointeeType = 0;
    std::uint32_t returnType = 0;
    std::uint32_t elementScalarWidth = 1;
};

struct VariableInfo {
    std::uint32_t typeId = 0;
    std::uint32_t storageClass = 0;
    std::string name;
};

struct DecorationSet {
    bool hasLocation = false;
    std::uint32_t location = 0;
    // F58-c-2: `layout(component = C)` — the first component of the location
    // this variable or member occupies; SPIRV-Cross names such an interface
    // member `locnN_C`.
    bool hasComponent = false;
    std::uint32_t component = 0;
    bool hasBuiltIn = false;
    std::uint32_t builtIn = 0;
    bool isFlat = false;
    bool isNoPerspective = false;
    bool isCentroid = false;
    // Phase 3f-13: GL 4.6 §11.2.1 `patch in` / `patch out` qualifier.
    // Applies to TCS Output and TES Input interface variables. Marks
    // the value as per-patch (one value shared across all domain
    // vertices in the patch) rather than per-vertex. SPIR-V emits
    // DecorationPatch (=15) on the variable; interpreter reads this
    // to route data through a per-patch scratch map instead of the
    // gl_in[] / gl_out[] array path.
    bool isPatch = false;
    bool hasOffset = false;
    std::uint32_t offset = 0;
    // F58-b / F39-B: transform-feedback layout (GL xfb_buffer /
    // xfb_stride qualifiers; Offset above doubles as xfb_offset on
    // Output variables and block members).
    bool hasXfbBuffer = false;
    std::uint32_t xfbBuffer = 0;
    bool hasXfbStride = false;
    std::uint32_t xfbStride = 0;
    bool isBlock = false;
    // Phase 3f-3: BufferBlock (GLSL 4.2-style SSBO) is distinct from
    // Block (UBO / StorageBuffer storage class). `isBlock` catches
    // both so the interpreter can tell "this is a block-decorated
    // struct" at a glance; `isBufferBlock` narrows to the SSBO
    // variant for storage-class reasoning.
    bool isBufferBlock = false;
    bool hasBinding = false;
    std::uint32_t binding = 0;
    bool hasDescriptorSet = false;
    std::uint32_t descriptorSet = 0;
    // Phase 3f-3: std430 byte stride on OpTypeArray /
    // OpTypeRuntimeArray (via OpDecorate target ArrayStride), and on
    // individual struct-member arrays via OpMemberDecorate. Populated
    // from `DecorationArrayStride = 6` when glslang emits it (every
    // SSBO runtime-array it generates).
    bool hasArrayStride = false;
    std::uint32_t arrayStride = 0;
    bool hasMatrixStride = false;
    std::uint32_t matrixStride = 0;
    bool isRowMajor = false;
    bool isColMajor = false;
    // Sprint 8 #9-C (CKPT96) — GLSL `layout(stream=N) out` →
    // SPIR-V DecorationStream (=29). Carries the target vertex
    // stream index for transform-feedback per-stream BO routing.
    // `gl_MaxTransformFeedbackStreams` floor is 4 (GL 4.0).
    bool hasStream = false;
    std::uint32_t stream = 0;
    bool hasSpecId = false;
    std::uint32_t specId = 0;
};

struct MemberDecorations {
    std::unordered_map<std::uint32_t, DecorationSet> perMember;
};

struct ConstantCompositeInfo {
    std::uint32_t typeId = 0;
    std::vector<std::uint32_t> constituents;
};

// ─── SPIR-V module ──────────────────────────────────────────────────

struct SpirvModule {
    std::uint32_t bound = 0;
    std::vector<std::uint32_t> words;

    std::unordered_map<std::uint32_t, TypeInfo> types;
    std::unordered_map<std::uint32_t, Value> constants;
    std::unordered_map<std::uint32_t, std::vector<Value>> matrixConstants;
    std::unordered_map<std::uint32_t, ConstantCompositeInfo> constantComposites;
    std::unordered_map<std::uint32_t, VariableInfo> variables;
    std::unordered_map<std::uint32_t, DecorationSet> decorations;
    std::unordered_map<std::uint32_t, MemberDecorations> memberDecorations;
    std::unordered_map<std::uint32_t, std::string> names;
    std::unordered_map<std::uint32_t, std::string> memberNames0;
    std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::string>> memberNames;
    std::unordered_map<std::uint32_t, std::uint32_t> extInstImports;

    std::uint32_t entryPoint = 0;
    std::vector<std::uint32_t> entryInterface;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> executionModes;

    struct FunctionInfo {
        std::uint32_t returnTypeId = 0;
        std::uint32_t functionTypeId = 0;
        std::size_t bodyStart = 0;
        std::size_t bodyEnd = 0;
        std::vector<std::uint32_t> parameters;
        std::vector<std::uint32_t> parameterTypeIds;
    };
    std::unordered_map<std::uint32_t, FunctionInfo> functions;

    std::size_t funcBodyStart = 0;
    std::size_t funcBodyEnd = 0;
    bool haveFuncBody = false;

    std::string parseError;

    bool parse(
        const std::uint32_t* data,
        std::size_t count,
        const std::string* entryPointName = nullptr,
        const std::unordered_map<std::uint32_t, std::uint32_t>* specializationConstants = nullptr);
    std::uint32_t scalarWidth(std::uint32_t typeId) const;
};

// ─── Interfaces between programs linked separately ──────────────────
//
// GL 4.6 core section 7.4.1: an output and an input of the next stage match
// by name when neither carries a location qualifier, and by location when
// both do. Between two programs linked separately "If a mismatch between
// programs occurs, no GL error is generated, but some or all of the inputs
// on the interface will be undefined". A stage translated alone numbers its
// variables declared without a location qualifier in the order of their
// names, from the first location past the placed ones (the translator's
// assignMissingLocations), and a vertex program drawn with a fragment program
// of another program pairs an output with an input of no matching name when
// the two carry the same number. The helpers below number a module's
// interface the same way, so that the stages the interpreter runs pair
// alike.

// One user variable of a stage's interface (built-ins and blocks of
// built-ins are not listed).
struct InterfaceSlot {
    std::uint32_t varId = 0;
    std::string name;
    // The location of a variable placed by a location qualifier, or the
    // number it takes in the order of the names; ~0u for a block placed by
    // its members' qualifiers.
    std::uint32_t number = ~0u;
    std::uint32_t component = 0;
    bool placed = false;
    // A block or a structure, or an array of either: such a variable
    // matches by its type's name and its members, never by a number.
    bool aggregate = false;
    // The type, with the per-vertex dimension of an arrayed interface
    // removed (GL 4.6 core section 7.4.1: such variables are "treated as
    // though they were not declared as arrays").
    std::string typeKey;
};

// The variables of one storage class (1 Input, 3 Output) of a module's entry
// point, numbered as the translator numbers a stage translated alone.
// `perVertexArrayed`: the variables are arrays of one element a vertex (the
// inputs of the geometry, tessellation control and evaluation stages), each
// counted as one element. Empty when the numbering is not determined: a
// variable without a name (SPIR-V interfaces match by location alone, GL 4.6
// core section 7.4.2), or two variables ordered by the same name.
std::vector<InterfaceSlot> numberInterfaceInNameOrder(
    const SpirvModule& mod, std::uint32_t storageClass, bool perVertexArrayed);

// The inputs of `consumer` that carry no location qualifier and whose name
// no output of `producer` carries, each with the output of `producer` that
// carries its number: an output that is neither a block nor a structure,
// starts at component 0, has the input's type and carries a name no input
// of `consumer` carries. Keyed by the input's variable id, the value is the
// output's. Empty when either side's numbering is not determined or either
// side carries the compatibility rewrite's varyings.
std::unordered_map<std::uint32_t, std::uint32_t> pairInputsByNameOrder(
    const SpirvModule& producer, const SpirvModule& consumer,
    bool consumerPerVertexArrayed);

// ─── Access-chain result ────────────────────────────────────────────

struct AccessChainResult {
    std::uint32_t rootVarId = 0;
    std::uint32_t scalarOffset = 0;
    std::uint32_t scalarCount = 1;
    std::uint32_t leafTypeId = 0;
    bool ok = false;
    // Phase 3f-3: when the root variable is a StorageBuffer (or
    // Uniform with BufferBlock), `isStorageBuffer` flips on and
    // the interpreter uses `byteOffset` / `binding` to route
    // OpLoad / OpStore through a caller-supplied raw-pointer map
    // instead of the flat-scalar `varStorage_`.
    bool isStorageBuffer = false;
    std::uint32_t byteOffset = 0;
    std::uint32_t binding = 0;
    // Sprint 17 Day 4+ BONUS-2 [gpu_shader5 array-indexing]: when
    // the root variable is a UBO ARRAY (Uniform storage class +
    // pointee Array(Block-decorated Struct)), `isUniformBuffer`
    // flips on. The first index in the access-chain resolves to a
    // GL UBO binding (= baseBinding + idx); subsequent indices
    // accumulate `byteOffset` within that bound buffer. OpLoad
    // routes through caller-supplied `UniformBufferMap` instead of
    // varStorage_. Read-only — no storeToUBO counterpart (UBOs are
    // read-only per GL spec). Mutually exclusive with
    // isStorageBuffer (which is read+write).
    bool isUniformBuffer = false;
    bool hasMatrixStride = false;
    std::uint32_t matrixStride = 0;
    // Uniform-block roots only: the matrix (or array of matrices) the chain
    // ended in, or selected a column of, is laid out row_major. MatrixStride
    // is then the distance between rows, not between columns.
    bool rowMajor = false;
    // Non-zero when the leaf is a column of a row_major matrix: the column's
    // components sit one MatrixStride apart in the buffer instead of back
    // to back.
    std::uint32_t componentStride = 0;
    // A runtime index of the chain lay outside the array, vector or matrix
    // it selects in, and the walk took element 0 for that step. GLSL 4.60
    // section 5.11: an out-of-bounds read returns an undefined value and an
    // out-of-bounds write may be discarded; OpStore discards a write through
    // a marked chain.
    bool runtimeIndexOutOfRange = false;
};

// ─── UBO array dispatch (Sprint 17 Day 4+ BONUS-2) ──────────────────

// Per-binding UBO buffer region for runtime UBO/UBO-array dynamic
// indexing in the CPU SPIR-V interpreter. Used by the TF-capture
// path (`emulateVsOnlyDrawForTf` → `runVsForVertex`) to feed UBO
// data the Interpreter wouldn't otherwise see. Sister to the SSBO
// path's StorageBufferRegion (declared in GeometryShaderEmulator.cpp's
// translation unit alongside the Interpreter class).
struct UniformBufferRegion {
    const std::uint8_t* ptr = nullptr;
    std::size_t size = 0;
};

// Public typedef for UBO array map shared between callers and
// Interpreter. Mirrors the pattern of `SampledTextureMap` from
// GeometryShaderEmulator.h. The Interpreter class re-aliases the
// same type internally.
using UniformBufferMap = std::unordered_map<std::uint32_t, UniformBufferRegion>;

// Per-variable UBO array meta. baseBinding is the GL binding point
// of element [0]; arrayLen is the static array length parsed from
// the SPIR-V type. OpAccessChain uses this to resolve the first
// index → binding=baseBinding+idx. Sister to StorageBufferVarMeta.
struct UniformBufferArrayMeta {
    std::uint32_t baseBinding = 0;
    std::uint32_t arrayLen = 1;
};

// The key each uniform block of a module reads its buffer under in a
// UniformBufferMap: its Binding decoration (element i of a block array at
// Binding + i), unless that range overlaps the range of a block with a
// lower result id. A stage compiled on its own leaves Binding 0 on every
// block declared without layout(binding), so two such blocks, or two such
// block arrays, would read one buffer; a block whose range overlaps takes
// the next free range from kRelocatedUniformBlockKeyBase instead (above any
// binding a GL program can name). A module without overlapping blocks keeps
// its bindings as keys. The map builders and the interpreter take their
// keys from this function, so the two agree. The global uniform block
// (_DefaultUniforms) is read through the uniform values, not a buffer.
// APPGL_TRACE_BLOCK_KEYS=1 prints each block that takes a relocated range.
inline constexpr std::uint32_t kRelocatedUniformBlockKeyBase = 0x40000000u;

inline std::unordered_map<std::uint32_t, std::uint32_t>
uniformBlockKeyBases(const SpirvModule& mod) {
    constexpr std::uint32_t kStorageClassUniform = 2;
    struct Block {
        std::uint32_t varId = 0;
        std::uint32_t binding = 0;
        std::uint32_t count = 1;
    };
    std::vector<Block> blocks;
    for (const auto& [varId, info] : mod.variables) {
        if (info.storageClass != kStorageClassUniform) continue;
        const auto pointer = mod.types.find(info.typeId);
        if (pointer == mod.types.end()) continue;
        auto type = mod.types.find(pointer->second.pointeeType);
        std::uint32_t count = 1;
        while (type != mod.types.end() &&
               type->second.kind == TypeInfo::Kind::Array) {
            const auto length =
                mod.constants.find(type->second.arrayLengthConstId);
            count *= length != mod.constants.end()
                ? static_cast<std::uint32_t>(length->second.i[0]) : 0u;
            type = mod.types.find(type->second.componentType);
        }
        if (type == mod.types.end() ||
            type->second.kind != TypeInfo::Kind::Struct) {
            continue;
        }
        const auto block = mod.decorations.find(type->first);
        if (block == mod.decorations.end() || !block->second.isBlock ||
            block->second.isBufferBlock) {
            continue;
        }
        const auto name = mod.names.find(type->first);
        if (name != mod.names.end() && name->second == "_DefaultUniforms") {
            continue;
        }
        const auto decoration = mod.decorations.find(varId);
        const std::uint32_t binding =
            (decoration != mod.decorations.end() &&
             decoration->second.hasBinding)
                ? decoration->second.binding : 0u;
        blocks.push_back({varId, binding, std::max<std::uint32_t>(count, 1u)});
    }
    std::sort(blocks.begin(), blocks.end(),
              [](const Block& a, const Block& b) { return a.varId < b.varId; });
    std::unordered_map<std::uint32_t, std::uint32_t> bases;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> taken;
    std::uint32_t nextRelocated = kRelocatedUniformBlockKeyBase;
    for (const Block& block : blocks) {
        const bool overlaps = std::any_of(
            taken.begin(), taken.end(),
            [&](const std::pair<std::uint32_t, std::uint32_t>& range) {
                return block.binding < range.second &&
                       range.first < block.binding + block.count;
            });
        std::uint32_t base = block.binding;
        if (overlaps) {
            base = nextRelocated;
            nextRelocated += block.count;
            static const bool traceKeys =
                std::getenv("APPGL_TRACE_BLOCK_KEYS") != nullptr;
            if (traceKeys) {
                std::fprintf(stderr,
                    "[APPGL_BLOCK_KEYS] block %u binding %u elements %u key %u\n",
                    block.varId, block.binding, block.count, base);
                std::fflush(stderr);
            }
        }
        taken.push_back({base, base + block.count});
        bases[block.varId] = base;
    }
    return bases;
}

// Sub-groups on the interpreted stages. The interpreter runs one invocation
// at a time, so each invocation is a sub-group of its own: invocation 0, the
// only active one, of a sub-group of kInterpreterSubgroupSize invocations,
// the size the translated stages report (ARB_shader_ballot makes it one
// constant for the implementation).
inline constexpr std::uint32_t kInterpreterSubgroupSize = 32;
static_assert(kInterpreterSubgroupSize >= 1 && kInterpreterSubgroupSize <= 32,
              "the interpreted masks fill word 0 only");

// The sub-group built-in inputs the interpreter seeds: SubgroupSize (36),
// NumSubgroups (38), SubgroupId (40), SubgroupLocalInvocationId (41) and the
// Eq/Ge/Gt/Le/Lt masks (4416-4420).
inline bool isInterpreterSubgroupBuiltIn(std::uint32_t builtIn) {
    return builtIn == 36 || builtIn == 38 || builtIn == 40 || builtIn == 41 ||
           (builtIn >= 4416 && builtIn <= 4420);
}

// True when a SPIR-V module declares a sub-group capability: GroupNonUniform
// and its Vote, Arithmetic, Ballot, Shuffle, ShuffleRelative, Clustered and
// Quad forms (61-68, GL_KHR_shader_subgroup), SubgroupBallotKHR (4423,
// GL_ARB_shader_ballot), SubgroupVoteKHR (4431, GL_ARB_shader_group_vote) or
// GroupNonUniformPartitionedNV (5297, GL_NV_shader_subgroup_partitioned).
// A module declares its capabilities first, so the scan stops at the first
// other instruction.
inline bool spirvDeclaresSubgroupCapability(const std::uint32_t* words,
                                            std::size_t count) {
    if (words == nullptr || count < 5) return false;
    std::size_t i = 5;
    while (i < count) {
        const std::uint32_t wordCount = words[i] >> 16;
        if ((words[i] & 0xFFFFu) != 17u || wordCount < 2 || i + wordCount > count) {
            return false;  // not OpCapability: the capability section has ended
        }
        const std::uint32_t capability = words[i + 1];
        if ((capability >= 61 && capability <= 68) ||
            capability == 4423 || capability == 4431 || capability == 5297) {
            return true;
        }
        i += wordCount;
    }
    return false;
}

}  // namespace appgl::interp

#endif   // APPGL_SHADER_SHADER_INTERPRETER_H
