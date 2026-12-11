#include "ShaderTranslator.h"

#ifdef APPGL_HAS_SHADER_COMPILER

#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Include/intermediate.h>
#include <glslang/MachineIndependent/localintermediate.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_msl.hpp>

#include "../extensions/ExtensionAdvertising.h"
#include "../extensions/ExtensionRegistry.h"
#include "../generated/glslang_known_extensions.gen.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace appgl {
namespace {

bool findMatchingParen(const std::string& text,
                       std::size_t open,
                       std::size_t& close);
bool findMatchingBrace(const std::string& text,
                       std::size_t open,
                       std::size_t& close);

std::once_flag g_glslangInitFlag;
constexpr std::uint32_t kDefaultUniformSyntheticBinding = 1024u;
// User uniform blocks are re-keyed for SPIRV-Cross to this base + their index in
// the sorted order (see the MSL path); kept below the default block's key.
constexpr std::uint32_t kUserUniformBlockSyntheticBase = 512u;
constexpr std::uint32_t kFragCoordParamsBufferSlot = 15u;
constexpr std::uint32_t kFragmentShadingRateParamsBufferSlot = 30u;
constexpr std::uint32_t kMultisampleStorageImageSampleCountsBufferSlot = 30u;
constexpr std::uint32_t kClipControlYSignPreferredBufferSlot = 29u;
constexpr std::uint32_t kViewportBroadcastCopyPreferredBufferSlot = 28u;
constexpr std::uint32_t kMeshProvokingVertexPreferredBufferSlot = 15u;
constexpr std::uint32_t kTextureReductionModesPreferredBufferSlot = 14u;
constexpr std::uint32_t kTextureLodBiasesPreferredBufferSlot = 13u;
constexpr std::uint32_t kImplicitLodBiasCorrectionPreferredBufferSlot = 12u;
constexpr std::uint32_t kTextureBorderClampModesPreferredBufferSlot = 11u;
constexpr std::uint32_t kTextureBorderClampColorsPreferredBufferSlot = 10u;
constexpr std::uint32_t kTextureBufferSizesGraphicsBufferSlot = 22u;
constexpr std::uint32_t kTextureBufferSizesComputeBufferSlot = 29u;
constexpr std::uint32_t kMaxMetalBufferSlot = 30u;
constexpr std::uint32_t kMaxDirectMetalSamplerSlots = 16u;
constexpr std::uint32_t kMultisampleSampledSidecarTextureSlotOffset = 64u;
constexpr std::uint32_t kMultisampleStorageSparseResidencyTextureSlotOffset = 96u;
// The column count of a multisample storage image's companion is published
// this many entries after its sample count in appgl_ms_storage_image_samples
// (GLContext.mm's binders write both).
constexpr std::uint32_t kMultisampleStorageImageColumnsOffset = 64u;

GLenum storageImageTargetForType(const spirv_cross::SPIRType& imageType) {
    if (imageType.basetype != spirv_cross::SPIRType::Image ||
        imageType.image.sampled != 2) {
        return 0;
    }
    switch (imageType.image.dim) {
        // The image1D and image1DArray types access one-dimensional and
        // one-dimensional array textures (GLSL 4.60 section 4.1.7). The
        // image binding code reads this target to choose the view of a
        // bound texture, so a one-dimensional image reports its target
        // as the images of the other dimensionalities do.
        case spv::Dim1D:
            return imageType.image.ms
                ? 0
                : (imageType.image.arrayed ? GL_TEXTURE_1D_ARRAY
                                           : GL_TEXTURE_1D);
        case spv::Dim2D:
            if (imageType.image.ms) {
                return imageType.image.arrayed
                    ? GL_TEXTURE_2D_MULTISAMPLE_ARRAY
                    : GL_TEXTURE_2D_MULTISAMPLE;
            }
            return imageType.image.arrayed
                ? GL_TEXTURE_2D_ARRAY
                : GL_TEXTURE_2D;
        case spv::Dim3D:
            return imageType.image.ms ? 0 : GL_TEXTURE_3D;
        case spv::DimCube:
            if (imageType.image.ms) {
                return 0;
            }
            return imageType.image.arrayed
                ? GL_TEXTURE_CUBE_MAP_ARRAY
                : GL_TEXTURE_CUBE_MAP;
        case spv::DimRect:
            return imageType.image.ms ? 0 : GL_TEXTURE_RECTANGLE;
        case spv::DimBuffer:
            return imageType.image.ms ? 0 : GL_TEXTURE_BUFFER;
        default:
            return 0;
    }
}

GLenum sampledImageUniformTypeForType(spirv_cross::Compiler& compiler,
                                      const spirv_cross::SPIRType& sampledType) {
    if (sampledType.basetype != spirv_cross::SPIRType::SampledImage &&
        sampledType.basetype != spirv_cross::SPIRType::Image) {
        return GL_SAMPLER_2D;
    }
    const spirv_cross::SPIRType& imageType = sampledType;
    spirv_cross::SPIRType::BaseType scalarBase = spirv_cross::SPIRType::Float;
    try {
        scalarBase = compiler.get_type(imageType.image.type).basetype;
    } catch (...) {
    }
    const bool isShadowSampler =
        imageType.image.depth == 1 &&
        scalarBase == spirv_cross::SPIRType::Float;
    auto choose = [&](GLenum floatType, GLenum intType, GLenum uintType) {
        if (scalarBase == spirv_cross::SPIRType::Int) return intType;
        if (scalarBase == spirv_cross::SPIRType::UInt) return uintType;
        return floatType;
    };
    switch (imageType.image.dim) {
        case spv::Dim1D:
            if (isShadowSampler) {
                return imageType.image.arrayed
                    ? GL_SAMPLER_1D_ARRAY_SHADOW
                    : GL_SAMPLER_1D_SHADOW;
            }
            return imageType.image.arrayed
                ? choose(GL_SAMPLER_1D_ARRAY, GL_INT_SAMPLER_1D_ARRAY, GL_UNSIGNED_INT_SAMPLER_1D_ARRAY)
                : choose(GL_SAMPLER_1D, GL_INT_SAMPLER_1D, GL_UNSIGNED_INT_SAMPLER_1D);
        case spv::Dim2D:
            if (imageType.image.ms) {
                return imageType.image.arrayed
                    ? choose(GL_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY)
                    : choose(GL_SAMPLER_2D_MULTISAMPLE, GL_INT_SAMPLER_2D_MULTISAMPLE, GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE);
            }
            if (isShadowSampler) {
                return imageType.image.arrayed
                    ? GL_SAMPLER_2D_ARRAY_SHADOW
                    : GL_SAMPLER_2D_SHADOW;
            }
            return imageType.image.arrayed
                ? choose(GL_SAMPLER_2D_ARRAY, GL_INT_SAMPLER_2D_ARRAY, GL_UNSIGNED_INT_SAMPLER_2D_ARRAY)
                : choose(GL_SAMPLER_2D, GL_INT_SAMPLER_2D, GL_UNSIGNED_INT_SAMPLER_2D);
        case spv::Dim3D:
            return choose(GL_SAMPLER_3D, GL_INT_SAMPLER_3D, GL_UNSIGNED_INT_SAMPLER_3D);
        case spv::DimCube:
            if (isShadowSampler) {
                return imageType.image.arrayed
                    ? GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW
                    : GL_SAMPLER_CUBE_SHADOW;
            }
            return imageType.image.arrayed
                ? choose(GL_SAMPLER_CUBE_MAP_ARRAY, GL_INT_SAMPLER_CUBE_MAP_ARRAY, GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY)
                : choose(GL_SAMPLER_CUBE, GL_INT_SAMPLER_CUBE, GL_UNSIGNED_INT_SAMPLER_CUBE);
        case spv::DimRect:
            if (isShadowSampler) {
                return GL_SAMPLER_2D_RECT_SHADOW;
            }
            return choose(GL_SAMPLER_2D_RECT, GL_INT_SAMPLER_2D_RECT, GL_UNSIGNED_INT_SAMPLER_2D_RECT);
        case spv::DimBuffer:
            return choose(GL_SAMPLER_BUFFER, GL_INT_SAMPLER_BUFFER, GL_UNSIGNED_INT_SAMPLER_BUFFER);
        default:
            return GL_SAMPLER_2D;
    }
}

GLenum storageImageUniformTypeForType(spirv_cross::Compiler& compiler,
                                      const spirv_cross::SPIRType& imageType) {
    if (imageType.basetype != spirv_cross::SPIRType::Image) {
        return GL_IMAGE_2D;
    }
    spirv_cross::SPIRType::BaseType scalarBase = spirv_cross::SPIRType::Float;
    try {
        scalarBase = compiler.get_type(imageType.image.type).basetype;
    } catch (...) {
    }
    auto choose = [&](GLenum floatType, GLenum intType, GLenum uintType) {
        if (scalarBase == spirv_cross::SPIRType::Int) return intType;
        if (scalarBase == spirv_cross::SPIRType::UInt) return uintType;
        return floatType;
    };
    switch (imageType.image.dim) {
        case spv::Dim1D:
            return imageType.image.arrayed
                ? choose(GL_IMAGE_1D_ARRAY, GL_INT_IMAGE_1D_ARRAY, GL_UNSIGNED_INT_IMAGE_1D_ARRAY)
                : choose(GL_IMAGE_1D, GL_INT_IMAGE_1D, GL_UNSIGNED_INT_IMAGE_1D);
        case spv::Dim2D:
            if (imageType.image.ms) {
                return imageType.image.arrayed
                    ? choose(GL_IMAGE_2D_MULTISAMPLE_ARRAY, GL_INT_IMAGE_2D_MULTISAMPLE_ARRAY, GL_UNSIGNED_INT_IMAGE_2D_MULTISAMPLE_ARRAY)
                    : choose(GL_IMAGE_2D_MULTISAMPLE, GL_INT_IMAGE_2D_MULTISAMPLE, GL_UNSIGNED_INT_IMAGE_2D_MULTISAMPLE);
            }
            return imageType.image.arrayed
                ? choose(GL_IMAGE_2D_ARRAY, GL_INT_IMAGE_2D_ARRAY, GL_UNSIGNED_INT_IMAGE_2D_ARRAY)
                : choose(GL_IMAGE_2D, GL_INT_IMAGE_2D, GL_UNSIGNED_INT_IMAGE_2D);
        case spv::Dim3D:
            return choose(GL_IMAGE_3D, GL_INT_IMAGE_3D, GL_UNSIGNED_INT_IMAGE_3D);
        case spv::DimCube:
            return imageType.image.arrayed
                ? choose(GL_IMAGE_CUBE_MAP_ARRAY, GL_INT_IMAGE_CUBE_MAP_ARRAY, GL_UNSIGNED_INT_IMAGE_CUBE_MAP_ARRAY)
                : choose(GL_IMAGE_CUBE, GL_INT_IMAGE_CUBE, GL_UNSIGNED_INT_IMAGE_CUBE);
        case spv::DimRect:
            return choose(GL_IMAGE_2D_RECT, GL_INT_IMAGE_2D_RECT, GL_UNSIGNED_INT_IMAGE_2D_RECT);
        case spv::DimBuffer:
            return choose(GL_IMAGE_BUFFER, GL_INT_IMAGE_BUFFER, GL_UNSIGNED_INT_IMAGE_BUFFER);
        default:
            return GL_IMAGE_2D;
    }
}

template <typename CompilerT>
void applySpirvModuleOptions(CompilerT& compiler,
                             const TranslatorOptions& options) {
    if (!options.spirvEntryPointName.empty()) {
        const auto entries = compiler.get_entry_points_and_stages();
        for (const auto& entry : entries) {
            if (entry.name == options.spirvEntryPointName) {
                compiler.rename_entry_point(entry.name, "main0", entry.execution_model);
                compiler.set_entry_point("main0", entry.execution_model);
                break;
            }
        }
    }
    if (options.specializationConstants.empty()) {
        return;
    }
    for (const auto& sc : compiler.get_specialization_constants()) {
        const auto valueIt = options.specializationConstants.find(sc.constant_id);
        if (valueIt == options.specializationConstants.end()) {
            continue;
        }
        auto& constant = compiler.get_constant(sc.id);
        const auto& type = compiler.get_type(constant.constant_type);
        switch (type.basetype) {
            case spirv_cross::SPIRType::Boolean:
                constant.m.c[0].r[0].u32 = valueIt->second != 0 ? 1u : 0u;
                break;
            case spirv_cross::SPIRType::Int:
                constant.m.c[0].r[0].i32 =
                    static_cast<std::int32_t>(valueIt->second);
                break;
            case spirv_cross::SPIRType::UInt:
                constant.m.c[0].r[0].u32 = valueIt->second;
                break;
            case spirv_cross::SPIRType::Float:
                static_assert(sizeof(constant.m.c[0].r[0].f32) == sizeof(valueIt->second),
                              "SPIR-V float specialization constants are 32-bit");
                std::memcpy(&constant.m.c[0].r[0].f32,
                            &valueIt->second,
                            sizeof(valueIt->second));
                break;
            default:
                constant.m.c[0].r[0].u32 = valueIt->second;
                break;
        }
        constant.specialization = false;
    }
}

bool sparseStorageImageSidecarTarget(GLenum target) {
    switch (target) {
        case GL_TEXTURE_2D:
        case GL_TEXTURE_2D_ARRAY:
        case GL_TEXTURE_CUBE_MAP:
        case GL_TEXTURE_CUBE_MAP_ARRAY:
        case GL_TEXTURE_3D:
        case GL_TEXTURE_RECTANGLE:
            return true;
        default:
            return false;
    }
}

struct StorageImageAccessVariables {
    std::unordered_set<std::uint32_t> reads;
    std::unordered_set<std::uint32_t> writes;
    // Images an atomic operation addresses (through a texel pointer) and
    // images handed to a function call, a use this scan does not follow.
    std::unordered_set<std::uint32_t> atomics;
    std::unordered_set<std::uint32_t> passed;
};

struct StorageBufferAccessVariables {
    std::unordered_set<std::uint32_t> writes;
    // Buffers a floating-point atomic operation acts on, kept apart from
    // the writes above, which name the buffers a draw marks as written.
    std::unordered_set<std::uint32_t> floatAtomics;
};

template <typename ResourceList>
StorageImageAccessVariables storageImageAccessVariables(
    const std::uint32_t* spirv,
    std::size_t wordCount,
    const ResourceList& storageImages) {
    std::unordered_set<std::uint32_t> storageIds;
    std::unordered_map<std::uint32_t, std::uint32_t> baseForId;
    for (const auto& image : storageImages) {
        storageIds.insert(image.id);
        baseForId[image.id] = image.id;
    }

    StorageImageAccessVariables access;
    std::size_t cursor = 5;  // SPIR-V header.
    while (spirv != nullptr && cursor < wordCount) {
        const std::uint32_t first = spirv[cursor];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t length = static_cast<std::uint16_t>(first >> 16u);
        if (length == 0 || cursor + length > wordCount) {
            break;
        }
        const std::uint32_t* inst = spirv + cursor;
        auto baseFor = [&](std::uint32_t id) -> std::uint32_t {
            auto it = baseForId.find(id);
            return it == baseForId.end() ? 0u : it->second;
        };
        auto mapResultFrom = [&](std::uint32_t resultId,
                                 std::uint32_t sourceId) {
            const std::uint32_t base = baseFor(sourceId);
            if (base != 0) {
                baseForId[resultId] = base;
            }
        };

        switch (static_cast<spv::Op>(op)) {
            case spv::OpLoad:
                if (length >= 4) {
                    mapResultFrom(inst[2], inst[3]);
                }
                break;
            case spv::OpAccessChain:
            case spv::OpInBoundsAccessChain:
            case spv::OpPtrAccessChain:
                if (length >= 4) {
                    mapResultFrom(inst[2], inst[3]);
                }
                break;
            case spv::OpCopyObject:
            case spv::OpImage:
                if (length >= 4) {
                    mapResultFrom(inst[2], inst[3]);
                }
                break;
            case spv::OpPhi:
                if (length >= 5) {
                    for (std::uint16_t i = 3; i + 1 < length; i += 2) {
                        const std::uint32_t base = baseFor(inst[i]);
                        if (base != 0) {
                            baseForId[inst[2]] = base;
                            break;
                        }
                    }
                }
                break;
            case spv::OpSelect:
                if (length >= 6) {
                    const std::uint32_t trueBase = baseFor(inst[4]);
                    const std::uint32_t falseBase = baseFor(inst[5]);
                    if (trueBase != 0 && trueBase == falseBase) {
                        baseForId[inst[2]] = trueBase;
                    }
                }
                break;
            case spv::OpImageTexelPointer:
                if (length >= 4) {
                    const std::uint32_t base = baseFor(inst[3]);
                    if (storageIds.find(base) != storageIds.end()) {
                        access.atomics.insert(base);
                    }
                }
                break;
            case spv::OpFunctionCall:
                for (std::uint16_t arg = 4; arg < length; ++arg) {
                    const std::uint32_t base = baseFor(inst[arg]);
                    if (storageIds.find(base) != storageIds.end()) {
                        access.passed.insert(base);
                    }
                }
                break;
            case spv::OpImageWrite:
                if (length >= 4) {
                    const std::uint32_t base = baseFor(inst[1]);
                    if (storageIds.find(base) != storageIds.end()) {
                        access.writes.insert(base);
                    }
                }
                break;
            case spv::OpImageRead:
            case spv::OpImageSparseRead:
                if (length >= 5) {
                    const std::uint32_t base = baseFor(inst[3]);
                    if (storageIds.find(base) != storageIds.end()) {
                        access.reads.insert(base);
                    }
                }
                break;
            default:
                break;
        }

        cursor += length;
    }
    return access;
}

// ── F58-a-3c: ARB_gl_spirv atomic counters ──────────────────────────────
// A binary module declares `uniform atomic_uint` in the AtomicCounter storage
// class with Binding and Offset decorations. SPIRV-Cross's MSL backend has no
// resource path for that class: the counter comes out as an undeclared
// thread-local and the library never compiles. glslang never emits the class
// for GL-flavoured GLSL — it packs each binding's counters into a std430
// buffer block named AtomicCounterBlock_<binding>, which spirvToMSL and
// reflect() already route to the atomic-counter Metal slots. This pass
// rewrites a module into that shape: one BufferBlock struct per binding whose
// members are the counters at their offsets (arrays get fresh types with a
// 4-byte stride), and every use of a counter — OpAccessChain, OpLoad /
// OpStore, OpAtomic* — re-based on the block. Returns false, leaving the
// module untouched, when there is nothing to lower or a use it does not
// understand (a counter handed to a function call, a specialised array
// length).
static bool atomicCounterBlockBindingFromName(const std::string& name,
                                              std::uint32_t& binding) {
    static const char* const needle = "AtomicCounterBlock_";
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

static bool lowerAtomicCounterVariables(const std::uint32_t* spirv,
                                        std::size_t wordCount,
                                        std::vector<std::uint32_t>& out) {
    using Word = std::uint32_t;
    constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    static const bool trace = std::getenv("APPGL_TRACE_ATOMIC_LOWER") != nullptr;
    auto bail = [&](const char* why) -> bool {
        if (trace) std::fprintf(stderr, "[APPGL] atomic-counter lowering skipped: %s\n", why);
        return false;
    };
    if (spirv == nullptr || wordCount < 5 || spirv[0] != spv::MagicNumber) {
        return false;
    }
    struct Inst { std::size_t at; std::uint16_t op; std::uint16_t len; };
    std::vector<Inst> insts;
    for (std::size_t c = 5; c < wordCount;) {
        const Word first = spirv[c];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t len = static_cast<std::uint16_t>(first >> 16u);
        if (len == 0 || c + len > wordCount) return bail("malformed instruction stream");
        insts.push_back({c, op, len});
        c += len;
    }
    auto w = [&](const Inst& i, std::size_t k) -> Word { return spirv[i.at + k]; };
    auto literalString = [&](const Inst& i, std::size_t k) -> std::string {
        std::string s;
        for (std::size_t j = k; j < i.len; ++j) {
            const Word v = w(i, j);
            for (int b = 0; b < 4; ++b) {
                const char ch = static_cast<char>((v >> (8 * b)) & 0xffu);
                if (ch == '\0') return s;
                s.push_back(ch);
            }
        }
        return s;
    };
    struct ArrayType { Word elem = 0; Word lenConst = 0; };
    std::unordered_map<Word, std::pair<Word, bool>> intTypes;        // id -> (width, signed)
    std::unordered_map<Word, ArrayType> arrayTypes;
    std::unordered_map<Word, std::pair<Word, Word>> pointerTypes;   // id -> (storage, pointee)
    std::unordered_map<Word, std::pair<Word, Word>> constants;      // id -> (type, value)
    struct Counter {
        Word id = 0, ptrType = 0, pointee = 0, binding = 0, offset = 0;
        std::string name;
        std::size_t varInst = kNone, nameInst = kNone;
        std::vector<std::size_t> decoInsts;
        Word blockVar = 0, memberConst = 0;
    };
    std::unordered_map<Word, Counter> counters;
    std::vector<Word> counterOrder;
    std::size_t firstFunction = kNone, firstAnnotation = kNone, firstDecl = kNone,
                atomicStorageCap = kNone;
    for (std::size_t n = 0; n < insts.size(); ++n) {
        const Inst& i = insts[n];
        switch (i.op) {
            case spv::OpCapability:
                if (i.len >= 2 && w(i, 1) == spv::CapabilityAtomicStorage) atomicStorageCap = n;
                break;
            case spv::OpDecorate: case spv::OpMemberDecorate: case spv::OpDecorationGroup:
            case spv::OpGroupDecorate: case spv::OpGroupMemberDecorate:
                if (firstAnnotation == kNone) firstAnnotation = n;
                break;
            case spv::OpTypeInt:
                if (i.len >= 4) intTypes[w(i, 1)] = {w(i, 2), w(i, 3) != 0};
                break;
            case spv::OpTypeArray:
                if (i.len >= 4) arrayTypes[w(i, 1)] = {w(i, 2), w(i, 3)};
                break;
            case spv::OpTypePointer:
                if (i.len >= 4) pointerTypes[w(i, 1)] = {w(i, 2), w(i, 3)};
                break;
            case spv::OpConstant:
                if (i.len == 4) constants[w(i, 2)] = {w(i, 1), w(i, 3)};
                break;
            case spv::OpVariable:
                if (i.len >= 4 && w(i, 3) == spv::StorageClassAtomicCounter &&
                    firstFunction == kNone) {
                    Counter c;
                    c.id = w(i, 2);
                    c.ptrType = w(i, 1);
                    c.varInst = n;
                    counters[c.id] = c;
                    counterOrder.push_back(c.id);
                }
                break;
            case spv::OpFunction:
                if (firstFunction == kNone) firstFunction = n;
                break;
            default:
                break;
        }
        if (firstDecl == kNone && firstFunction == kNone &&
            ((i.op >= spv::OpTypeVoid && i.op <= spv::OpTypeForwardPointer) ||
             (i.op >= spv::OpConstantTrue && i.op <= spv::OpSpecConstantOp) ||
             i.op == spv::OpVariable || i.op == spv::OpUndef)) {
            firstDecl = n;
        }
    }
    if (counters.empty() || firstFunction == kNone || firstDecl == kNone) return bail("no AtomicCounter variables");
    for (std::size_t n = 0; n < firstFunction; ++n) {
        const Inst& i = insts[n];
        if (i.op == spv::OpDecorate && i.len >= 3) {
            auto it = counters.find(w(i, 1));
            if (it == counters.end()) continue;
            it->second.decoInsts.push_back(n);
            if (w(i, 2) == spv::DecorationBinding && i.len >= 4) it->second.binding = w(i, 3);
            if (w(i, 2) == spv::DecorationOffset && i.len >= 4) it->second.offset = w(i, 3);
        } else if (i.op == spv::OpName && i.len >= 3) {
            auto it = counters.find(w(i, 1));
            if (it == counters.end()) continue;
            it->second.nameInst = n;
            it->second.name = literalString(i, 2);
        }
    }
    std::function<bool(Word, Word&)> byteSize = [&](Word t, Word& size) -> bool {
        if (auto it = intTypes.find(t); it != intTypes.end()) {
            size = it->second.first / 8u;
            return size == 4u;
        }
        if (auto it = arrayTypes.find(t); it != arrayTypes.end()) {
            Word elemSize = 0;
            if (!byteSize(it->second.elem, elemSize)) return false;
            auto cIt = constants.find(it->second.lenConst);
            if (cIt == constants.end() || cIt->second.second == 0) return false;
            size = elemSize * cIt->second.second;
            return true;
        }
        return false;
    };
    for (Word id : counterOrder) {
        Counter& c = counters[id];
        auto pIt = pointerTypes.find(c.ptrType);
        if (pIt == pointerTypes.end()) return bail("counter pointer type unknown");
        c.pointee = pIt->second.second;
        Word size = 0;
        if (!byteSize(c.pointee, size)) return bail("counter type is not uint or a constant-sized uint array");
    }

    Word nextId = spirv[3];
    std::vector<Word> decl, annot, names;
    auto emit = [](std::vector<Word>& dst, std::uint16_t op, std::initializer_list<Word> ops) {
        dst.push_back(static_cast<Word>(op) | (static_cast<Word>(ops.size() + 1) << 16u));
        for (Word v : ops) dst.push_back(v);
    };
    auto emitString = [](std::vector<Word>& dst, std::uint16_t op,
                         std::initializer_list<Word> ops, const std::string& s) {
        const std::size_t strWords = s.size() / 4 + 1;
        dst.push_back(static_cast<Word>(op) |
                      (static_cast<Word>(ops.size() + 1 + strWords) << 16u));
        for (Word v : ops) dst.push_back(v);
        for (std::size_t k = 0; k < strWords; ++k) {
            Word v = 0;
            for (int b = 0; b < 4; ++b) {
                const std::size_t idx = k * 4 + static_cast<std::size_t>(b);
                if (idx < s.size()) v |= static_cast<Word>(static_cast<unsigned char>(s[idx])) << (8 * b);
            }
            dst.push_back(v);
        }
    };
    Word uintId = 0, intId = 0;
    for (const auto& [id, info] : intTypes) {
        if (info.first == 32 && !info.second && uintId == 0) uintId = id;
        if (info.first == 32 && info.second && intId == 0) intId = id;
    }
    if (uintId == 0) {
        uintId = nextId++;
        emit(decl, spv::OpTypeInt, {uintId, 32u, 0u});
    }
    const Word indexType = intId != 0 ? intId : uintId;
    std::unordered_map<Word, Word> indexConst;
    auto constantFor = [&](Word value) -> Word {
        auto it = indexConst.find(value);
        if (it != indexConst.end()) return it->second;
        for (const auto& [id, tv] : constants) {
            if (tv.first == indexType && tv.second == value) {
                indexConst[value] = id;
                return id;
            }
        }
        const Word id = nextId++;
        emit(decl, spv::OpConstant, {indexType, id, value});
        indexConst[value] = id;
        return id;
    };
    std::unordered_map<Word, Word> mappedType;
    std::function<Word(Word)> mapType = [&](Word t) -> Word {
        auto it = mappedType.find(t);
        if (it != mappedType.end()) return it->second;
        auto aIt = arrayTypes.find(t);
        if (aIt == arrayTypes.end()) {
            mappedType[t] = t;
            return t;
        }
        const Word elem = mapType(aIt->second.elem);
        Word elemSize = 0;
        (void)byteSize(aIt->second.elem, elemSize);
        const Word id = nextId++;
        emit(decl, spv::OpTypeArray, {id, elem, aIt->second.lenConst});
        emit(annot, spv::OpDecorate, {id, spv::DecorationArrayStride, elemSize});
        mappedType[t] = id;
        return id;
    };
    std::unordered_map<Word, Word> uniformPtr;
    auto uniformPointerTo = [&](Word pointee) -> Word {
        const Word mapped = mapType(pointee);
        auto it = uniformPtr.find(mapped);
        if (it != uniformPtr.end()) return it->second;
        const Word id = nextId++;
        emit(decl, spv::OpTypePointer, {id, spv::StorageClassUniform, mapped});
        uniformPtr[mapped] = id;
        return id;
    };
    // One block per binding, members in offset order.
    std::map<Word, std::vector<Word>> byBinding;
    for (Word id : counterOrder) byBinding[counters[id].binding].push_back(id);
    for (auto& [binding, ids] : byBinding) {
        std::stable_sort(ids.begin(), ids.end(), [&](Word a, Word b) {
            return counters[a].offset < counters[b].offset;
        });
        std::vector<Word> memberTypes;
        for (Word id : ids) memberTypes.push_back(mapType(counters[id].pointee));
        const Word structId = nextId++;
        decl.push_back(static_cast<Word>(spv::OpTypeStruct) |
                       (static_cast<Word>(memberTypes.size() + 2) << 16u));
        decl.push_back(structId);
        for (Word m : memberTypes) decl.push_back(m);
        emit(annot, spv::OpDecorate, {structId, spv::DecorationBufferBlock});
        emitString(names, spv::OpName, {structId},
                   "AtomicCounterBlock_" + std::to_string(binding));
        for (std::size_t m = 0; m < ids.size(); ++m) {
            Counter& c = counters[ids[m]];
            emit(annot, spv::OpMemberDecorate,
                 {structId, static_cast<Word>(m), spv::DecorationOffset, c.offset});
            if (!c.name.empty()) {
                emitString(names, spv::OpMemberName, {structId, static_cast<Word>(m)}, c.name);
            }
            c.memberConst = constantFor(static_cast<Word>(m));
        }
        const Word ptrId = nextId++;
        emit(decl, spv::OpTypePointer, {ptrId, spv::StorageClassUniform, structId});
        const Word varId = nextId++;
        emit(decl, spv::OpVariable, {ptrId, varId, spv::StorageClassUniform});
        emit(annot, spv::OpDecorate, {varId, spv::DecorationDescriptorSet, 0u});
        emit(annot, spv::OpDecorate, {varId, spv::DecorationBinding, binding});
        for (Word id : ids) counters[id].blockVar = varId;
    }

    // Function bodies: re-base every use of a counter on its block.
    std::vector<Word> body;
    std::unordered_map<Word, Word> loweredPointee;   // pointer result id -> pointee type (already uniform)
    auto isCounter = [&](Word id) { return counters.find(id) != counters.end(); };
    auto rebasePointer = [&](Word counterId) -> Word {
        const Counter& c = counters[counterId];
        const Word id = nextId++;
        emit(body, spv::OpAccessChain, {uniformPointerTo(c.pointee), id, c.blockVar, c.memberConst});
        return id;
    };
    auto pointerOperandIndex = [](std::uint16_t op) -> std::size_t {
        switch (op) {
            case spv::OpLoad: return 3;
            case spv::OpStore: return 1;
            case spv::OpAtomicStore: return 1;
            case spv::OpAtomicLoad: case spv::OpAtomicExchange: case spv::OpAtomicCompareExchange:
            case spv::OpAtomicCompareExchangeWeak: case spv::OpAtomicIIncrement:
            case spv::OpAtomicIDecrement: case spv::OpAtomicIAdd: case spv::OpAtomicISub:
            case spv::OpAtomicSMin: case spv::OpAtomicUMin: case spv::OpAtomicSMax:
            case spv::OpAtomicUMax: case spv::OpAtomicAnd: case spv::OpAtomicOr:
            case spv::OpAtomicXor:
                return 3;
            default: return 0;
        }
    };
    for (std::size_t n = firstFunction; n < insts.size(); ++n) {
        const Inst& i = insts[n];
        std::vector<Word> words(spirv + i.at, spirv + i.at + i.len);
        if (i.op == spv::OpAccessChain || i.op == spv::OpInBoundsAccessChain) {
            const Word base = words[3];
            auto pIt = pointerTypes.find(words[1]);
            if (pIt == pointerTypes.end()) { body.insert(body.end(), words.begin(), words.end()); continue; }
            if (isCounter(base)) {
                const Counter& c = counters[base];
                const Word pointee = pIt->second.second;
                std::vector<Word> nw = {0u, uniformPointerTo(pointee), words[2], c.blockVar, c.memberConst};
                nw.insert(nw.end(), words.begin() + 4, words.end());
                nw[0] = static_cast<Word>(spv::OpAccessChain) | (static_cast<Word>(nw.size()) << 16u);
                loweredPointee[words[2]] = pointee;
                body.insert(body.end(), nw.begin(), nw.end());
                continue;
            }
            if (loweredPointee.count(base) != 0) {
                words[1] = uniformPointerTo(pIt->second.second);
                loweredPointee[words[2]] = pIt->second.second;
                body.insert(body.end(), words.begin(), words.end());
                continue;
            }
        }
        const std::size_t pIdx = pointerOperandIndex(i.op);
        if (pIdx != 0 && pIdx < words.size() && isCounter(words[pIdx])) {
            words[pIdx] = rebasePointer(words[pIdx]);
            body.insert(body.end(), words.begin(), words.end());
            continue;
        }
        if (i.op == spv::OpCopyMemory && words.size() >= 3) {
            if (isCounter(words[1])) words[1] = rebasePointer(words[1]);
            if (isCounter(words[2])) words[2] = rebasePointer(words[2]);
            body.insert(body.end(), words.begin(), words.end());
            continue;
        }
        // A counter can only reach another instruction as a pointer value:
        // a function argument, a phi / select / copy, a pointer compare.
        // Those are shapes this pass does not lower. (Literal operands of
        // other opcodes may coincide with a counter id, so only these are
        // inspected.)
        const bool pointerConsumer = i.op == spv::OpFunctionCall ||
            i.op == spv::OpCopyObject || i.op == spv::OpPhi || i.op == spv::OpSelect ||
            i.op == spv::OpPtrEqual || i.op == spv::OpPtrNotEqual || i.op == spv::OpPtrDiff ||
            i.op == spv::OpArrayLength || i.op == spv::OpPtrAccessChain;
        if (pointerConsumer) {
            for (std::size_t k = 1; k < words.size(); ++k) {
                if (isCounter(words[k])) {
                    if (trace) std::fprintf(stderr, "[APPGL] atomic-counter lowering: opcode %u operand %zu\n", static_cast<unsigned>(i.op), k);
                    return bail("counter used by an instruction this pass does not lower");
                }
            }
        }
        body.insert(body.end(), words.begin(), words.end());
    }

    std::unordered_set<std::size_t> removed;
    for (const auto& [id, c] : counters) {
        removed.insert(c.varInst);
        if (c.nameInst != kNone) removed.insert(c.nameInst);
        for (std::size_t d : c.decoInsts) removed.insert(d);
    }
    if (atomicStorageCap != kNone) removed.insert(atomicStorageCap);
    const bool listsGlobals = spirv[1] >= 0x00010400u;   // SPIR-V 1.4: every global sits in the interface
    const std::size_t namesAt = firstAnnotation != kNone ? firstAnnotation : firstDecl;

    out.clear();
    out.reserve(wordCount + decl.size() + annot.size() + names.size() + 64);
    out.insert(out.end(), spirv, spirv + 5);
    for (std::size_t n = 0; n < firstFunction; ++n) {
        if (n == namesAt) out.insert(out.end(), names.begin(), names.end());
        if (n == firstDecl) out.insert(out.end(), annot.begin(), annot.end());
        if (removed.count(n) != 0) continue;
        const Inst& i = insts[n];
        if (i.op == spv::OpEntryPoint) {
            std::vector<Word> words(spirv + i.at, spirv + i.at + i.len);
            // Operands 1..2 are model + function; a literal name follows,
            // then the interface ids. Drop the counters, add the blocks.
            std::size_t k = 3;
            while (k < words.size()) {
                const Word v = words[k++];
                if (((v >> 24) & 0xffu) == 0 || ((v >> 16) & 0xffu) == 0 ||
                    ((v >> 8) & 0xffu) == 0 || (v & 0xffu) == 0) break;
            }
            std::vector<Word> iface;
            for (; k < words.size(); ++k) if (!isCounter(words[k])) iface.push_back(words[k]);
            if (listsGlobals) {
                for (const auto& [binding, ids] : byBinding) iface.push_back(counters[ids.front()].blockVar);
            }
            std::vector<Word> rebuilt;
            {
                std::size_t nameEnd = 3;
                while (nameEnd < words.size()) {
                    const Word v = words[nameEnd++];
                    if (((v >> 24) & 0xffu) == 0 || ((v >> 16) & 0xffu) == 0 ||
                        ((v >> 8) & 0xffu) == 0 || (v & 0xffu) == 0) break;
                }
                rebuilt.assign(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(nameEnd));
            }
            rebuilt.insert(rebuilt.end(), iface.begin(), iface.end());
            rebuilt[0] = static_cast<Word>(spv::OpEntryPoint) | (static_cast<Word>(rebuilt.size()) << 16u);
            out.insert(out.end(), rebuilt.begin(), rebuilt.end());
            continue;
        }
        out.insert(out.end(), spirv + i.at, spirv + i.at + i.len);
    }
    out.insert(out.end(), decl.begin(), decl.end());
    out.insert(out.end(), body.begin(), body.end());
    out[3] = nextId;
    if (trace) std::fprintf(stderr, "[APPGL] atomic-counter lowering: %zu counters in %zu blocks\n", counters.size(), byBinding.size());
    return true;
}

template <typename ResourceList>
StorageBufferAccessVariables storageBufferAccessVariables(
    const std::uint32_t* spirv,
    std::size_t wordCount,
    const ResourceList& storageBuffers) {
    std::unordered_set<std::uint32_t> storageIds;
    std::unordered_map<std::uint32_t, std::uint32_t> baseForId;
    for (const auto& buffer : storageBuffers) {
        storageIds.insert(buffer.id);
        baseForId[buffer.id] = buffer.id;
    }

    StorageBufferAccessVariables access;
    std::size_t cursor = 5;  // SPIR-V header.
    while (spirv != nullptr && cursor < wordCount) {
        const std::uint32_t first = spirv[cursor];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t length = static_cast<std::uint16_t>(first >> 16u);
        if (length == 0 || cursor + length > wordCount) {
            break;
        }
        const std::uint32_t* inst = spirv + cursor;
        auto baseFor = [&](std::uint32_t id) -> std::uint32_t {
            auto it = baseForId.find(id);
            return it == baseForId.end() ? 0u : it->second;
        };
        auto mapResultFrom = [&](std::uint32_t resultId,
                                 std::uint32_t sourceId) {
            const std::uint32_t base = baseFor(sourceId);
            if (base != 0) {
                baseForId[resultId] = base;
            }
        };
        auto markWrite = [&](std::uint32_t pointerId) {
            const std::uint32_t base = baseFor(pointerId);
            if (storageIds.find(base) != storageIds.end()) {
                access.writes.insert(base);
            }
        };

        switch (static_cast<spv::Op>(op)) {
            case spv::OpLoad:
                if (length >= 4) {
                    mapResultFrom(inst[2], inst[3]);
                }
                break;
            case spv::OpAccessChain:
            case spv::OpInBoundsAccessChain:
            case spv::OpPtrAccessChain:
                if (length >= 4) {
                    mapResultFrom(inst[2], inst[3]);
                }
                break;
            case spv::OpCopyObject:
                if (length >= 4) {
                    mapResultFrom(inst[2], inst[3]);
                }
                break;
            case spv::OpPhi:
                if (length >= 5) {
                    for (std::uint16_t i = 3; i + 1 < length; i += 2) {
                        const std::uint32_t base = baseFor(inst[i]);
                        if (base != 0) {
                            baseForId[inst[2]] = base;
                            break;
                        }
                    }
                }
                break;
            case spv::OpSelect:
                if (length >= 6) {
                    const std::uint32_t trueBase = baseFor(inst[4]);
                    const std::uint32_t falseBase = baseFor(inst[5]);
                    if (trueBase != 0 && trueBase == falseBase) {
                        baseForId[inst[2]] = trueBase;
                    }
                }
                break;
            case spv::OpStore:
            case spv::OpCopyMemory:
            case spv::OpCopyMemorySized:
                if (length >= 2) {
                    markWrite(inst[1]);
                }
                break;
            case spv::OpAtomicStore:
                if (length >= 2) {
                    markWrite(inst[1]);
                }
                break;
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
                if (length >= 4) {
                    markWrite(inst[3]);
                }
                break;
            case spv::OpAtomicFAddEXT:
            case spv::OpAtomicFMinEXT:
            case spv::OpAtomicFMaxEXT:
                if (length >= 4) {
                    const std::uint32_t base = baseFor(inst[3]);
                    if (storageIds.find(base) != storageIds.end()) {
                        access.floatAtomics.insert(base);
                    }
                }
                break;
            default:
                break;
        }

        cursor += length;
    }
    return access;
}

bool isIdentifierChar(char ch) {
    return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
}

bool findMain0ParameterEnd(const std::string& msl, std::size_t& paramEnd);
void threadTextureReductionModesThroughHelpers(std::string& msl,
                                               const std::string& paramName);

bool replaceWholeToken(std::string& text,
                       std::size_t begin,
                       const std::string& needle,
                       const std::string& replacement,
                       std::size_t end = std::string::npos) {
    bool changed = false;
    if (end == std::string::npos || end > text.size()) {
        end = text.size();
    }
    std::size_t pos = begin;
    while ((pos = text.find(needle, pos)) != std::string::npos && pos < end) {
        const std::size_t after = pos + needle.size();
        if (after < text.size() && isIdentifierChar(text[after])) {
            pos = after;
            continue;
        }
        text.replace(pos, needle.size(), replacement);
        const auto delta = static_cast<std::ptrdiff_t>(replacement.size()) -
            static_cast<std::ptrdiff_t>(needle.size());
        if (delta != 0 && end != std::string::npos) {
            end = static_cast<std::size_t>(
                static_cast<std::ptrdiff_t>(end) + delta);
        }
        pos += replacement.size();
        changed = true;
    }
    return changed;
}

bool lowerFp64VertexStageInputs(std::string& msl) {
    struct Fp64Input {
        std::string name;
        std::string suffix;
        std::uint32_t location = 0;
    };
    struct AttributeLine {
        std::size_t lineStart = 0;
        std::size_t lineEnd = 0;
        std::size_t attrNumberStart = 0;
        std::size_t attrNumberEnd = 0;
        std::string typeName;
        std::string name;
        std::uint32_t originalLocation = 0;
        std::uint32_t adjustedLocation = 0;
        std::uint32_t sourceOrder = 0;
    };
    std::vector<Fp64Input> inputs;
    std::vector<AttributeLine> attributes;

    const std::string structNeedle = "struct main0_in";
    const std::size_t structPos = msl.find(structNeedle);
    if (structPos == std::string::npos) {
        return false;
    }
    const std::size_t structOpen = msl.find('{', structPos);
    if (structOpen == std::string::npos) {
        return false;
    }
    std::size_t structClose = msl.find("};", structOpen);
    if (structClose == std::string::npos) {
        return false;
    }

    std::size_t lineStart = structOpen + 1;
    std::uint32_t sourceOrder = 0;
    while (lineStart < structClose) {
        std::size_t lineEnd = msl.find('\n', lineStart);
        if (lineEnd == std::string::npos || lineEnd > structClose) {
            lineEnd = structClose;
        }
        const std::string line = msl.substr(lineStart, lineEnd - lineStart);
        const std::size_t attrPos = line.find("[[attribute(");
        if (attrPos != std::string::npos) {
            std::size_t typePos = 0;
            while (typePos < line.size() &&
                   std::isspace(static_cast<unsigned char>(line[typePos]))) {
                ++typePos;
            }
            std::size_t typeEnd = typePos;
            while (typeEnd < line.size() && isIdentifierChar(line[typeEnd])) {
                ++typeEnd;
            }
            const std::string typeName =
                line.substr(typePos, typeEnd - typePos);
            std::size_t nameStart = typeEnd;
            while (nameStart < line.size() &&
                   std::isspace(static_cast<unsigned char>(line[nameStart]))) {
                ++nameStart;
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < line.size() && isIdentifierChar(line[nameEnd])) {
                ++nameEnd;
            }
            const std::string name = line.substr(nameStart, nameEnd - nameStart);
            const std::size_t locStart = attrPos + std::strlen("[[attribute(");
            std::size_t locEnd = locStart;
            std::uint32_t location = 0;
            while (locEnd < line.size() &&
                   std::isdigit(static_cast<unsigned char>(line[locEnd]))) {
                location = location * 10u +
                    static_cast<std::uint32_t>(line[locEnd] - '0');
                ++locEnd;
            }
            if (!name.empty() && locEnd > locStart) {
                AttributeLine attr;
                attr.lineStart = lineStart;
                attr.lineEnd = lineEnd;
                attr.attrNumberStart = lineStart + locStart;
                attr.attrNumberEnd = lineStart + locEnd;
                attr.typeName = typeName;
                attr.name = name;
                attr.originalLocation = location;
                attr.adjustedLocation = location;
                attr.sourceOrder = sourceOrder++;
                attributes.push_back(std::move(attr));
            }
        }
        lineStart = lineEnd + 1;
    }

    auto fp64SlotCount = [](const std::string& typeName) -> std::uint32_t {
        return (typeName == "appgl_df64x3" || typeName == "appgl_df64x4")
            ? 2u : 1u;
    };
    std::vector<std::size_t> sorted;
    sorted.reserve(attributes.size());
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        sorted.push_back(i);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [&](std::size_t a, std::size_t b) {
                         if (attributes[a].originalLocation !=
                             attributes[b].originalLocation) {
                             return attributes[a].originalLocation <
                                    attributes[b].originalLocation;
                         }
                         return attributes[a].sourceOrder <
                                attributes[b].sourceOrder;
                     });
    std::uint32_t nextMslLocation = 0;
    for (std::size_t idx : sorted) {
        AttributeLine& attr = attributes[idx];
        if (attr.originalLocation > nextMslLocation) {
            nextMslLocation = attr.originalLocation;
        }
        attr.adjustedLocation = nextMslLocation;
        nextMslLocation += fp64SlotCount(attr.typeName);
    }

    std::string newBody;
    newBody.reserve(structClose - structOpen + attributes.size() * 24u);
    std::size_t cursor = structOpen + 1;
    bool changed = false;
    bool loweredAny = false;
    for (const auto& attr : attributes) {
        newBody.append(msl, cursor, attr.lineStart - cursor);
        const std::string line = msl.substr(attr.lineStart,
                                           attr.lineEnd - attr.lineStart);
        std::string replacement;
        if (attr.typeName == "appgl_df64") {
            replacement = "    uint2 " + attr.name + " [[attribute(" +
                std::to_string(attr.adjustedLocation) + ")]];";
        } else if (attr.typeName == "appgl_df64x2") {
            replacement = "    uint4 " + attr.name + " [[attribute(" +
                std::to_string(attr.adjustedLocation) + ")]];";
        } else if (attr.typeName == "appgl_df64x3") {
            replacement = "    uint4 " + attr.name + "_0 [[attribute(" +
                std::to_string(attr.adjustedLocation) + ")]];\n    uint2 " +
                attr.name + "_1 [[attribute(" +
                std::to_string(attr.adjustedLocation + 1u) + ")]];";
        } else if (attr.typeName == "appgl_df64x4") {
            replacement = "    uint4 " + attr.name + "_0 [[attribute(" +
                std::to_string(attr.adjustedLocation) + ")]];\n    uint4 " +
                attr.name + "_1 [[attribute(" +
                std::to_string(attr.adjustedLocation + 1u) + ")]];";
        } else if (attr.adjustedLocation != attr.originalLocation) {
            replacement = line;
            replacement.replace(attr.attrNumberStart - attr.lineStart,
                                attr.attrNumberEnd - attr.attrNumberStart,
                                std::to_string(attr.adjustedLocation));
        } else {
            replacement = line;
        }

        if (attr.typeName.rfind("appgl_df64", 0) == 0) {
            Fp64Input input;
            input.name = attr.name;
            input.suffix = attr.typeName.substr(std::strlen("appgl_df64"));
            input.location = attr.adjustedLocation;
            inputs.push_back(std::move(input));
            loweredAny = true;
        }
        changed = changed || replacement != line;
        newBody.append(replacement);
        cursor = attr.lineEnd;
    }
    newBody.append(msl, cursor, structClose - cursor);
    if (changed) {
        const std::size_t bodyStart = structOpen + 1;
        const std::size_t oldBodySize = structClose - bodyStart;
        msl.replace(bodyStart, oldBodySize, newBody);
        structClose = bodyStart + newBody.size();
    }

    if (inputs.empty()) {
        return loweredAny;
    }

    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) {
        return true;
    }
    std::size_t paramEnd = mainPos;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return true;
    }
    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) {
        return true;
    }

    for (const auto& input : inputs) {
        replaceWholeToken(msl, bodyOpen + 1, "in." + input.name, input.name);
    }

    std::string injection;
    for (const auto& input : inputs) {
        if (input.suffix.empty()) {
            injection += "\n    appgl_df64 " + input.name +
                " = appgl_df64_from_words2(in." + input.name + ");";
        } else if (input.suffix == "x2") {
            injection += "\n    appgl_df64x2 " + input.name +
                " = appgl_df64x2(appgl_df64_from_words2(in." +
                input.name + ".xy), appgl_df64_from_words2(in." +
                input.name + ".zw));";
        } else if (input.suffix == "x3") {
            injection += "\n    appgl_df64x3 " + input.name +
                " = appgl_df64x3(appgl_df64_from_words2(in." +
                input.name + "_0.xy), appgl_df64_from_words2(in." +
                input.name + "_0.zw), appgl_df64_from_words2(in." +
                input.name + "_1));";
        } else if (input.suffix == "x4") {
            injection += "\n    appgl_df64x4 " + input.name +
                " = appgl_df64x4(appgl_df64_from_words2(in." +
                input.name + "_0.xy), appgl_df64_from_words2(in." +
                input.name + "_0.zw), appgl_df64_from_words2(in." +
                input.name + "_1.xy), appgl_df64_from_words2(in." +
                input.name + "_1.zw));";
        }
    }
    if (!injection.empty()) {
        msl.insert(bodyOpen + 1, injection);
    }
    return true;
}

bool rewriteVertexMatrixArrayInputs(
    std::string& msl,
    spirv_cross::CompilerMSL& compiler,
    const spirv_cross::ShaderResources& resources,
    bool includeFp64LoweredInputs,
    std::string* reason) {
    struct MatrixArrayInput {
        std::string name;
        std::string sourcePrefix;
        std::string reasonScope;
        std::uint32_t arrayCount = 1;
        std::uint32_t columnCount = 1;
    };

    std::vector<MatrixArrayInput> inputs;
    for (const auto& input : resources.stage_inputs) {
        const auto& type = compiler.get_type(input.type_id);
        if (type.columns <= 1 || type.array.empty()) {
            continue;
        }

        std::string sourcePrefix;
        std::string reasonScope;
        if (type.basetype == spirv_cross::SPIRType::Float) {
            sourcePrefix = "in.";
            reasonScope = "native";
        } else if (includeFp64LoweredInputs &&
                   type.basetype == spirv_cross::SPIRType::Double) {
            reasonScope = "fp64 lowered";
        } else {
            continue;
        }

        std::uint32_t arrayCount = 1;
        for (const auto dim : type.array) {
            if (dim == 0) {
                arrayCount = 0;
                break;
            }
            arrayCount *= static_cast<std::uint32_t>(dim);
        }
        if (arrayCount == 0) {
            continue;
        }

        MatrixArrayInput entry;
        entry.name = input.name;
        entry.sourcePrefix = std::move(sourcePrefix);
        entry.reasonScope = std::move(reasonScope);
        entry.arrayCount = arrayCount;
        entry.columnCount = type.columns;
        inputs.push_back(std::move(entry));
    }
    if (inputs.empty()) {
        return true;
    }

    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) {
        if (reason != nullptr) {
            *reason = "vertex matrix-array input rewrite: missing main0";
        }
        return false;
    }
    std::size_t paramEnd = mainPos;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        if (reason != nullptr) {
            *reason =
                "vertex matrix-array input rewrite: malformed main0 params";
        }
        return false;
    }
    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) {
        if (reason != nullptr) {
            *reason = "vertex matrix-array input rewrite: missing main0 body";
        }
        return false;
    }

    for (const auto& input : inputs) {
        const std::uint32_t flatCount =
            input.arrayCount * input.columnCount;
        for (std::uint32_t flat = 0; flat < flatCount; ++flat) {
            const std::string source =
                input.sourcePrefix + input.name + "_" + std::to_string(flat);
            const std::uint32_t arrayIndex = flat / input.columnCount;
            const std::uint32_t columnIndex = flat % input.columnCount;
            const std::string nested =
                "    " + input.name + "[" + std::to_string(arrayIndex) +
                "][" + std::to_string(columnIndex) + "] = " + source + ";";
            // SPIRV-Cross emits the nested `name[array][column]` form directly
            // as of the fork's 20025ff6 "MSL: emit N-dimensional array
            // varyings". When it is already present this pass has nothing to
            // do -- but confirm the assignment IS there rather than assuming
            // it, so a genuinely missing stage-in wire-up is still reported
            // instead of silently passing.
            if (msl.find(nested, bodyOpen + 1) != std::string::npos) {
                continue;
            }
            // Legacy emission: older SPIRV-Cross flattened an array-of-matrices
            // into a 1-D spvUnsafeArray and emitted `name[flat] = <source>;`.
            // Rewrite that to the nested form the local
            // `spvUnsafeArray<matNxM, A>` declaration requires.
            const std::string legacy =
                "    " + input.name + "[" + std::to_string(flat) +
                "] = " + source + ";";
            const std::size_t pos = msl.find(legacy, bodyOpen + 1);
            if (pos == std::string::npos) {
                if (reason != nullptr) {
                    *reason =
                        "vertex matrix-array input rewrite: missing " +
                        input.reasonScope + " assignment for `" + source +
                        "` (neither `" + nested + "` nor `" + legacy + "`)";
                }
                return false;
            }
            msl.replace(pos, legacy.size(), nested);
        }
    }
    return true;
}

// Widths that fit one varying location carry both 32-bit limbs verbatim.
// Collapsing a df64 to `float` discards the low limb, so every bit below
// float32 precision is lost across the stage boundary -- fatal for the
// bit-exact unpackDouble2x32 comparisons the inout tests make.
// dvec3/dvec4 need a second location; under widen the struct rewrite
// splits them into a uint4+uint2 / uint4+uint4 field pair and renumbers
// the locations that follow (gap-aware -- explicit fp64 layouts already
// reserve the second slot per GL's two-location rule).
std::string fp64StageTransportType(const std::string& typeName, bool widen) {
    if (typeName == "appgl_df64") return widen ? "uint2" : "float";
    if (typeName == "appgl_df64x2") return widen ? "uint4" : "float2";
    if (typeName == "appgl_df64x3") return widen ? "uint4+uint2" : "float3";
    if (typeName == "appgl_df64x4") return widen ? "uint4+uint4" : "float4";
    return {};
}

// An integer varying cannot be interpolated; Metal requires it be flat.
bool fp64StageTransportIsWords(const std::string& t) {
    return t == "uint2" || t == "uint4";
}

// SPIRV-Cross writes the qualifier inside the attribute list on the fragment
// side -- `[[user(locn0), flat]]` -- and omits it on the vertex output. Looking
// for the literal "[[flat]]" misses the first form and appends a second one,
// which Metal rejects outright ("attribute 'flat' cannot appear more than once
// on a declaration"). The whole fragment library then fails to compile and
// every draw using it silently no-ops.
bool lineDeclaresFlat(const std::string& line) {
    std::size_t pos = 0;
    while ((pos = line.find("flat", pos)) != std::string::npos) {
        const bool leftOk = (pos == 0) || !isIdentifierChar(line[pos - 1]);
        const std::size_t right = pos + 4;
        const bool rightOk =
            (right >= line.size()) || !isIdentifierChar(line[right]);
        if (leftOk && rightOk) {
            return true;
        }
        pos = right;
    }
    return false;
}

struct Fp64StageField {
    std::string name;
    std::string typeName;
    std::string transportType;
    // Two-location transport (dvec3/dvec4 under widen): the field is split
    // into <name>_apw0 (uint4, first location) and <name>_apw1
    // (uint2 for dvec3 / uint4 for dvec4, the following location).
    bool twoField = false;
};

std::vector<Fp64StageField> rewriteFp64StageStructFields(
    std::string& msl,
    const std::string& structName,
    bool widen)
{
    std::vector<Fp64StageField> fields;
    const std::size_t structPos = msl.find("struct " + structName);
    if (structPos == std::string::npos ||
        msl.find("appgl_df64", structPos) == std::string::npos) {
        return fields;
    }
    const std::size_t braceOpen = msl.find('{', structPos);
    if (braceOpen == std::string::npos) {
        return fields;
    }
    const std::size_t braceClose = msl.find("};", braceOpen);
    if (braceClose == std::string::npos) {
        return fields;
    }
    const std::string body = msl.substr(braceOpen + 1,
                                        braceClose - (braceOpen + 1));

    // Component-sharing layouts ([[user(locnN), component(M)]]) break the
    // one-field-per-location model the split relies on; fall back to the
    // float transport for the wide types in that case.
    const bool hasComponentSharing =
        body.find("component(") != std::string::npos;

    struct Line {
        std::string text;
        bool isStageField = false;
        long locn = -1;          // original location
        std::size_t locnPos = 0; // offset of the number inside text
        std::size_t locnLen = 0;
        std::string typeName;    // df64 family type, empty otherwise
        std::string name;
    };
    std::vector<Line> lines;
    std::size_t lineStart = 0;
    while (lineStart < body.size()) {
        std::size_t lineEnd = body.find('\n', lineStart);
        if (lineEnd == std::string::npos) lineEnd = body.size();
        Line ln;
        ln.text = body.substr(lineStart, lineEnd - lineStart);
        const std::size_t locnTag = ln.text.find("[[user(locn");
        if (locnTag != std::string::npos) {
            std::size_t np = locnTag + std::strlen("[[user(locn");
            std::size_t ne = np;
            while (ne < ln.text.size() &&
                   std::isdigit(static_cast<unsigned char>(ln.text[ne]))) {
                ++ne;
            }
            if (ne > np) {
                ln.isStageField = true;
                ln.locn = std::strtol(ln.text.c_str() + np, nullptr, 10);
                ln.locnPos = np;
                ln.locnLen = ne - np;
                const std::size_t typePos = ln.text.find("appgl_df64");
                if (typePos != std::string::npos) {
                    std::size_t typeEnd = typePos;
                    while (typeEnd < ln.text.size() &&
                           isIdentifierChar(ln.text[typeEnd])) {
                        ++typeEnd;
                    }
                    ln.typeName = ln.text.substr(typePos, typeEnd - typePos);
                    std::size_t nameStart = typeEnd;
                    while (nameStart < ln.text.size() &&
                           std::isspace(
                               static_cast<unsigned char>(ln.text[nameStart]))) {
                        ++nameStart;
                    }
                    std::size_t nameEnd = nameStart;
                    while (nameEnd < ln.text.size() &&
                           isIdentifierChar(ln.text[nameEnd])) {
                        ++nameEnd;
                    }
                    if (nameEnd > nameStart) {
                        ln.name = ln.text.substr(nameStart, nameEnd - nameStart);
                    } else {
                        ln.typeName.clear();
                    }
                }
            }
        }
        lines.push_back(std::move(ln));
        lineStart = lineEnd + 1;
    }

    // Gap-aware renumbering: walk stage fields in original-location order,
    // keeping every original gap (an explicitly-located dvec3/dvec4 already
    // owns its second slot) and shifting only fields that would collide with
    // a widened predecessor. Both stages see the identical original layout
    // (the caller gates on a monolithic vs+fs link), so the walk is
    // deterministic and stage-symmetric.
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].isStageField) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return lines[a].locn < lines[b].locn;
    });
    std::vector<long> newLocn(lines.size(), -1);
    long cursor = 0;
    bool anyWide = false;
    for (std::size_t idx : order) {
        const Line& ln = lines[idx];
        long width = 1;
        if (widen && !hasComponentSharing &&
            (ln.typeName == "appgl_df64x3" || ln.typeName == "appgl_df64x4")) {
            width = 2;
        }
        long loc = ln.locn > cursor ? ln.locn : cursor;
        newLocn[idx] = loc;
        cursor = loc + width;
        if (width == 2) anyWide = true;
        // Conservative cap on the renumbered layout, not a Metal limit. Every
        // stage field advances the cursor; past the cap no wide field is
        // split and they all take the float transport at their original
        // locations. Narrow fields keep their own transport and can sit at
        // higher locations than this.
        if (cursor > 31) {
            anyWide = false;
            break;
        }
    }
    const bool splitWide =
        widen && !hasComponentSharing && anyWide && cursor <= 31;

    std::string rewrittenBody;
    rewrittenBody.reserve(body.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        Line& ln = lines[i];
        std::string line = ln.text;
        if (ln.isStageField && !ln.typeName.empty()) {
            const bool wide =
                splitWide &&
                (ln.typeName == "appgl_df64x3" || ln.typeName == "appgl_df64x4");
            if (wide) {
                const long loc = newLocn[i];
                std::string indent;
                for (char c : line) {
                    if (c == ' ' || c == '\t') indent.push_back(c);
                    else break;
                }
                const char* secondType =
                    ln.typeName == "appgl_df64x3" ? "uint2" : "uint4";
                line = indent + "uint4 " + ln.name + "_apw0 [[user(locn" +
                       std::to_string(loc) + "), flat]];\n" +
                       indent + secondType + " " + ln.name +
                       "_apw1 [[user(locn" + std::to_string(loc + 1) +
                       "), flat]];";
                fields.push_back({ln.name, ln.typeName,
                                  std::string("uint4+") + secondType, true});
            } else {
                // A wide type reaching this branch (fallback or narrow
                // path) takes the float transport; df64/df64x2 honour widen.
                const bool widenThis = widen &&
                    (ln.typeName == "appgl_df64" ||
                     ln.typeName == "appgl_df64x2");
                const std::string transportType =
                    fp64StageTransportType(ln.typeName, widenThis);
                if (!transportType.empty()) {
                    const std::size_t typePos = line.find(ln.typeName);
                    line.replace(typePos, ln.typeName.size(), transportType);
                    if (splitWide && newLocn[i] != ln.locn) {
                        const std::size_t np = line.find("[[user(locn");
                        if (np != std::string::npos) {
                            std::size_t digitStart =
                                np + std::strlen("[[user(locn");
                            std::size_t digitEnd = digitStart;
                            while (digitEnd < line.size() &&
                                   std::isdigit(static_cast<unsigned char>(
                                       line[digitEnd]))) {
                                ++digitEnd;
                            }
                            line.replace(digitStart, digitEnd - digitStart,
                                         std::to_string(newLocn[i]));
                        }
                    }
                    if (fp64StageTransportIsWords(transportType) &&
                        !lineDeclaresFlat(line)) {
                        const std::size_t semi = line.rfind(';');
                        if (semi != std::string::npos) {
                            line.insert(semi, " [[flat]]");
                        }
                    }
                    fields.push_back({ln.name, ln.typeName, transportType,
                                      false});
                }
            }
        } else if (ln.isStageField && splitWide && newLocn[i] != ln.locn) {
            // Non-df64 neighbour shifted past a widened field.
            const std::size_t np = line.find("[[user(locn");
            if (np != std::string::npos) {
                std::size_t digitStart = np + std::strlen("[[user(locn");
                std::size_t digitEnd = digitStart;
                while (digitEnd < line.size() &&
                       std::isdigit(static_cast<unsigned char>(
                           line[digitEnd]))) {
                    ++digitEnd;
                }
                line.replace(digitStart, digitEnd - digitStart,
                             std::to_string(newLocn[i]));
            }
        }
        rewrittenBody += line;
        rewrittenBody += '\n';
    }
    if (!rewrittenBody.empty() && body.size() > 0 &&
        body.back() != '\n' && rewrittenBody.back() == '\n') {
        rewrittenBody.pop_back();
    }

    if (!fields.empty()) {
        msl.replace(braceOpen + 1, braceClose - (braceOpen + 1),
                    rewrittenBody);
    }
    return fields;
}
bool rewriteVertexFp64StageOutputTransport(std::string& msl, bool widen) {
    auto fields = rewriteFp64StageStructFields(msl, "main0_out", widen);
    if (fields.empty()) {
        return false;
    }

    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) {
        return true;
    }
    std::size_t paramEnd = mainPos;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return true;
    }
    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) {
        return true;
    }

    // SPIRV-Cross keeps a store the shader makes into one component of a
    // double vector varying as it was written -- `out.dv1.x = <appgl_df64>;`
    // -- not as one whole-field assignment. The whole-field rewrite below
    // never matches those. Under the word transport the df64 lands in a uint
    // slot of the widened uint4 and the vertex library fails to compile
    // ("assigning to 'unsigned int' from incompatible type 'appgl_df64'"),
    // which drops every draw. Component i of a df64x2 occupies words 2i,2i+1.
    for (const auto& field : fields) {
        if (field.transportType != "uint4" && !field.twoField) {
            continue;
        }
        static const char* kComp[4] = {"x", "y", "z", "w"};
        const int compCount = field.twoField
            ? (field.typeName == "appgl_df64x3" ? 3 : 4)
            : 2;
        for (int i = 0; i < compCount; ++i) {
            const std::string needle =
                "out." + field.name + "." + kComp[i] + " = ";
            std::size_t pos = bodyOpen + 1;
            while ((pos = msl.find(needle, pos)) != std::string::npos) {
                const std::size_t rhsStart = pos + needle.size();
                const std::size_t semi = msl.find(';', rhsStart);
                if (semi == std::string::npos) {
                    break;
                }
                const std::string rhs = msl.substr(rhsStart, semi - rhsStart);
                std::string lhs;
                if (!field.twoField) {
                    lhs = "out." + field.name + "." +
                          (i == 0 ? "xy" : "zw") + " = ";
                } else if (i < 2) {
                    lhs = "out." + field.name + "_apw0." +
                          (i == 0 ? "xy" : "zw") + " = ";
                } else if (field.typeName == "appgl_df64x3") {
                    lhs = "out." + field.name + "_apw1 = ";
                } else {
                    lhs = "out." + field.name + "_apw1." +
                          (i == 2 ? "xy" : "zw") + " = ";
                }
                const std::string rep =
                    lhs + "appgl_df64_words(" + rhs + ")";
                msl.replace(pos, semi - pos, rep);
                pos = pos + rep.size();
            }
        }
    }

    // The float transport has the same hole. A double vector field that
    // became float2/float3/float4 (widening off, or a wide field that was not
    // split) still receives `out.dv1.x = <appgl_df64>;`, which assigns an
    // appgl_df64 to a float ("assigning to 'float' from incompatible type
    // 'appgl_df64'") and fails the vertex library the same way. Component i
    // stays component i; only the stored value is narrowed.
    //
    // `out` has to be the whole identifier wherever it is looked for: a local
    // whose name ends in "out", or a member called out, is another object and
    // keeps its df64 type.
    auto stageOutAt = [](const std::string& text, std::size_t at) {
        return at == 0 ||
               (!isIdentifierChar(text[at - 1]) && text[at - 1] != '.');
    };
    for (const auto& field : fields) {
        if (field.twoField ||
            (field.transportType != "float2" &&
             field.transportType != "float3" &&
             field.transportType != "float4")) {
            continue;
        }
        static const char* kComp[4] = {"x", "y", "z", "w"};
        const int compCount = field.typeName == "appgl_df64x2"
            ? 2
            : (field.typeName == "appgl_df64x3" ? 3 : 4);
        for (int i = 0; i < compCount; ++i) {
            const std::string needle =
                "out." + field.name + "." + kComp[i] + " = ";
            std::size_t pos = bodyOpen + 1;
            while ((pos = msl.find(needle, pos)) != std::string::npos) {
                const std::size_t rhsStart = pos + needle.size();
                if (!stageOutAt(msl, pos)) {
                    pos = rhsStart;
                    continue;
                }
                const std::size_t semi = msl.find(';', rhsStart);
                if (semi == std::string::npos) {
                    break;
                }
                const std::string rhs = msl.substr(rhsStart, semi - rhsStart);
                // A value read back from the stage-out struct already has the
                // transport's type: `out.b.x = out.a.x;` copies a float and
                // compiles as it stands, and wrapping it would not. The read
                // can sit anywhere in the value -- a select such as
                // `appgl_df64_lt(p, q) ? out.a.y : out.a.x` is a float as
                // well -- so a store whose value mentions the struct is left
                // alone. That includes df64 arithmetic on a read-back
                // (`v.y += d`), which stays the compile error it is today.
                bool readsStageOut = false;
                for (std::size_t at = rhs.find("out.");
                     at != std::string::npos; at = rhs.find("out.", at + 4)) {
                    if (stageOutAt(rhs, at)) {
                        readsStageOut = true;
                        break;
                    }
                }
                if (readsStageOut) {
                    pos = semi;
                    continue;
                }
                const std::string replacement =
                    "appgl_df64_to_float(" + rhs + ")";
                msl.replace(rhsStart, semi - rhsStart, replacement);
                pos = rhsStart + replacement.size();
            }
        }
    }

    for (const auto& field : fields) {
        const std::string assignNeedle = "out." + field.name + " = ";
        std::size_t pos = bodyOpen + 1;
        while ((pos = msl.find(assignNeedle, pos)) != std::string::npos) {
            const std::size_t rhsStart = pos + assignNeedle.size();
            const std::size_t semi = msl.find(';', rhsStart);
            if (semi == std::string::npos) {
                break;
            }
            const std::string rhs = msl.substr(rhsStart, semi - rhsStart);
            if (field.twoField) {
                // Whole-field store becomes a braced pair of word stores.
                const bool isX3 = field.typeName == "appgl_df64x3";
                std::string rep = "{ " + field.typeName + " _apv = " + rhs +
                    "; out." + field.name +
                    "_apw0 = uint4(appgl_df64_words(_apv.x), "
                    "appgl_df64_words(_apv.y)); out." + field.name +
                    "_apw1 = ";
                rep += isX3
                    ? "appgl_df64_words(_apv.z); }"
                    : "uint4(appgl_df64_words(_apv.z), "
                      "appgl_df64_words(_apv.w)); }";
                msl.replace(pos, semi + 1 - pos, rep);
                pos = pos + rep.size();
                continue;
            }
            std::string replacement;
            if (field.transportType == "uint2") {
                replacement = "appgl_df64_words(" + rhs + ")";
            } else if (field.transportType == "uint4") {
                replacement = "uint4(appgl_df64_words((" + rhs +
                    ").x), appgl_df64_words((" + rhs + ").y))";
            } else {
                replacement = "appgl_df64_to_float(" + rhs + ")";
            }
            msl.replace(rhsStart, semi - rhsStart, replacement);
            pos = rhsStart + replacement.size();
        }
    }
    return true;
}

bool rewriteFragmentFp64StageInputTransport(std::string& msl, bool widen) {
    auto fields = rewriteFp64StageStructFields(msl, "main0_in", widen);
    if (fields.empty()) {
        return false;
    }

    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) {
        return true;
    }
    std::size_t paramEnd = mainPos;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return true;
    }
    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) {
        return true;
    }

    for (const auto& field : fields) {
        const std::string needle = "in." + field.name;
        std::string replacement;
        if (field.twoField) {
            const std::string w0 = needle + "_apw0";
            const std::string w1 = needle + "_apw1";
            if (field.typeName == "appgl_df64x3") {
                replacement = "appgl_df64x3(appgl_df64_from_words2(" + w0 +
                    ".xy), appgl_df64_from_words2(" + w0 +
                    ".zw), appgl_df64_from_words2(" + w1 + "))";
            } else {
                replacement = "appgl_df64x4(appgl_df64_from_words2(" + w0 +
                    ".xy), appgl_df64_from_words2(" + w0 +
                    ".zw), appgl_df64_from_words2(" + w1 +
                    ".xy), appgl_df64_from_words2(" + w1 + ".zw))";
            }
        } else if (field.transportType == "uint2") {
            replacement = "appgl_df64_from_words2(" + needle + ")";
        } else if (field.transportType == "uint4") {
            replacement = "appgl_df64x2(appgl_df64_from_words2(" + needle +
                ".xy), appgl_df64_from_words2(" + needle + ".zw))";
        } else {
            replacement = "appgl_df64_from_float(" + needle + ")";
        }
        std::size_t pos = bodyOpen + 1;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            const bool leftOk =
                (pos == 0) || !isIdentifierChar(msl[pos - 1]);
            const std::size_t right = pos + needle.size();
            const bool rightOk =
                (right >= msl.size()) || !isIdentifierChar(msl[right]);
            if (leftOk && rightOk) {
                msl.replace(pos, needle.size(), replacement);
                pos += replacement.size();
            } else {
                pos += needle.size();
            }
        }
    }
    return true;
}

bool rewritePackedFp64DefaultUniforms(std::string& msl) {
    const std::size_t uniformsPos = msl.find("struct _DefaultUniforms");
    if (uniformsPos == std::string::npos ||
        msl.find("packed_appgl_df64", uniformsPos) == std::string::npos) {
        return false;
    }

    const std::size_t braceOpen = msl.find('{', uniformsPos);
    if (braceOpen == std::string::npos) {
        return false;
    }
    const std::size_t braceClose = msl.find("};", braceOpen);
    if (braceClose == std::string::npos) {
        return false;
    }

    struct PackedField {
        std::string packedType;
        std::string unpackedType;
        std::string name;
    };
    std::vector<PackedField> fields;
    std::size_t lineStart = braceOpen + 1;
    while (lineStart < braceClose) {
        std::size_t lineEnd = msl.find('\n', lineStart);
        if (lineEnd == std::string::npos || lineEnd > braceClose) {
            lineEnd = braceClose;
        }
        const std::string line = msl.substr(lineStart, lineEnd - lineStart);
        const std::size_t typePos = line.find("packed_appgl_df64");
        if (typePos != std::string::npos) {
            std::size_t typeEnd = typePos;
            while (typeEnd < line.size() && isIdentifierChar(line[typeEnd])) {
                ++typeEnd;
            }
            const std::string packedType =
                line.substr(typePos, typeEnd - typePos);
            std::size_t nameStart = typeEnd;
            while (nameStart < line.size() &&
                   std::isspace(static_cast<unsigned char>(line[nameStart]))) {
                ++nameStart;
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < line.size() && isIdentifierChar(line[nameEnd])) {
                ++nameEnd;
            }
            if (nameEnd > nameStart) {
                fields.push_back({
                    packedType,
                    packedType.substr(std::strlen("packed_")),
                    line.substr(nameStart, nameEnd - nameStart)
                });
            }
        }
        lineStart = lineEnd + 1;
    }

    if (fields.empty()) {
        return false;
    }

    if (msl.find("struct packed_appgl_df64") == std::string::npos) {
        const std::size_t insertPos = msl.find("struct appgl_df64mat2x2");
        if (insertPos != std::string::npos) {
            const char* packedDefs = R"MSL(
struct packed_appgl_df64 {
    uint2 words;
};

struct packed_appgl_df64x2 {
    uint2 x;
    uint2 y;
    // Component access for an expression that indexes a packed default-block vector (OpOuterProduct
    // extracts `b[col]` from a packed operand); a local copy is thread-space, a uniform constant-space.
    appgl_df64 operator[](uint i) const constant { return appgl_df64((i == 0u ? x : y)); }
    appgl_df64 operator[](uint i) const thread { return appgl_df64((i == 0u ? x : y)); }
};

struct packed_appgl_df64x3 {
    uint2 x;
    uint2 y;
    uint2 z;
    // Component access for an expression that indexes a packed default-block vector (OpOuterProduct
    // extracts `b[col]` from a packed operand); a local copy is thread-space, a uniform constant-space.
    appgl_df64 operator[](uint i) const constant { return appgl_df64((i == 0u ? x : (i == 1u ? y : z))); }
    appgl_df64 operator[](uint i) const thread { return appgl_df64((i == 0u ? x : (i == 1u ? y : z))); }
};

struct packed_appgl_df64x4 {
    uint2 x;
    uint2 y;
    uint2 z;
    uint2 w;
    // Component access for an expression that indexes a packed default-block vector (OpOuterProduct
    // extracts `b[col]` from a packed operand); a local copy is thread-space, a uniform constant-space.
    appgl_df64 operator[](uint i) const constant { return appgl_df64((i == 0u ? x : (i == 1u ? y : (i == 2u ? z : w)))); }
    appgl_df64 operator[](uint i) const thread { return appgl_df64((i == 0u ? x : (i == 1u ? y : (i == 2u ? z : w)))); }
};

inline appgl_df64 appgl_df64_from_packed(packed_appgl_df64 v)
{
    return appgl_df64(v.words);
}

inline appgl_df64x2 appgl_df64_from_packed(packed_appgl_df64x2 v)
{
    return appgl_df64x2(appgl_df64(v.x), appgl_df64(v.y));
}

inline appgl_df64x3 appgl_df64_from_packed(packed_appgl_df64x3 v)
{
    return appgl_df64x3(appgl_df64(v.x), appgl_df64(v.y), appgl_df64(v.z));
}

inline appgl_df64x4 appgl_df64_from_packed(packed_appgl_df64x4 v)
{
    return appgl_df64x4(appgl_df64(v.x), appgl_df64(v.y), appgl_df64(v.z), appgl_df64(v.w));
}

)MSL";
            msl.insert(insertPos, packedDefs);
        }
    }

    for (const auto& field : fields) {
        const std::string ctor = field.unpackedType + "(";
        std::size_t pos = 0;
        while ((pos = msl.find(ctor, pos)) != std::string::npos) {
            const std::size_t argStart = pos + ctor.size();
            const std::size_t close = msl.find(')', argStart);
            if (close == std::string::npos) {
                break;
            }
            const std::string arg = msl.substr(argStart, close - argStart);
            const std::string suffix = "." + field.name;
            if (arg.size() >= suffix.size() &&
                arg.compare(arg.size() - suffix.size(), suffix.size(),
                            suffix) == 0) {
                const std::string replacement =
                    "appgl_df64_from_packed(" + arg + ")";
                msl.replace(pos, close + 1 - pos, replacement);
                pos += replacement.size();
            } else {
                pos = close + 1;
            }
        }
    }

    return true;
}

bool injectFp64FractOverloads(std::string& msl) {
    if (msl.find("struct appgl_df64") == std::string::npos ||
        msl.find("appgl_df64_fract") != std::string::npos) {
        return false;
    }

    static constexpr const char* kTruncHelper =
        "inline appgl_df64 appgl_df64_trunc(appgl_df64 value) { "
        "return appgl_df64_from_float(trunc(appgl_df64_to_float(value))); }";
    const std::size_t helperPos = msl.find(kTruncHelper);
    if (helperPos == std::string::npos) {
        return false;
    }

    const std::size_t insertPos = msl.find('\n', helperPos);
    if (insertPos == std::string::npos) {
        return false;
    }

    static constexpr const char* kFractOverloads = R"MSL(
inline appgl_df64 appgl_df64_fract(appgl_df64 value) { return appgl_df64_sub(value, appgl_df64_floor(value)); }
inline appgl_df64x2 appgl_df64_fract(appgl_df64x2 value) { return appgl_df64x2(appgl_df64_fract(value.x), appgl_df64_fract(value.y)); }
inline appgl_df64x3 appgl_df64_fract(appgl_df64x3 value) { return appgl_df64x3(appgl_df64_fract(value.x), appgl_df64_fract(value.y), appgl_df64_fract(value.z)); }
inline appgl_df64x4 appgl_df64_fract(appgl_df64x4 value) { return appgl_df64x4(appgl_df64_fract(value.x), appgl_df64_fract(value.y), appgl_df64_fract(value.z), appgl_df64_fract(value.w)); }
inline appgl_df64 fract(appgl_df64 value) { return appgl_df64_fract(value); }
inline appgl_df64x2 fract(appgl_df64x2 value) { return appgl_df64_fract(value); }
inline appgl_df64x3 fract(appgl_df64x3 value) { return appgl_df64_fract(value); }
inline appgl_df64x4 fract(appgl_df64x4 value) { return appgl_df64_fract(value); }
)MSL";
    msl.insert(insertPos + 1, kFractOverloads);
    return true;
}

void fixStorageImageSignedCoordinateCasts(std::string& msl) {
    struct CoordVar {
        std::string name;
        const char* castType;
    };
    std::vector<CoordVar> coords;

    std::size_t lineStart = 0;
    while (lineStart < msl.size()) {
        const std::size_t lineEnd = msl.find('\n', lineStart);
        const std::size_t end =
            (lineEnd == std::string::npos) ? msl.size() : lineEnd;
        std::size_t p = lineStart;
        while (p < end && std::isspace(static_cast<unsigned char>(msl[p]))) {
            ++p;
        }

        const char* castType = nullptr;
        std::size_t typeLen = 0;
        if (p + 4 <= end && msl.compare(p, 4, "int ") == 0) {
            castType = "uint";
            typeLen = 3;
        } else if (p + 5 <= end && msl.compare(p, 5, "int2 ") == 0) {
            castType = "uint2";
            typeLen = 4;
        } else if (p + 5 <= end && msl.compare(p, 5, "int3 ") == 0) {
            castType = "uint3";
            typeLen = 4;
        }
        if (castType != nullptr) {
            p += typeLen;
            while (p < end && std::isspace(static_cast<unsigned char>(msl[p]))) {
                ++p;
            }
            const std::size_t nameStart = p;
            while (p < end && isIdentifierChar(msl[p])) {
                ++p;
            }
            if (p > nameStart) {
                coords.push_back({msl.substr(nameStart, p - nameStart), castType});
            }
        }

        if (lineEnd == std::string::npos) break;
        lineStart = lineEnd + 1;
    }

    auto replaceReadCoord = [&](const CoordVar& coord) {
        const std::string needle = ".read(" + coord.name;
        const std::string replacement =
            ".read(" + std::string(coord.castType) + "(" + coord.name + ")";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            const std::size_t after = pos + needle.size();
            if (after < msl.size() && isIdentifierChar(msl[after])) {
                pos = after;
                continue;
            }
            msl.replace(pos, needle.size(), replacement);
            pos += replacement.size();
        }
    };

    auto replaceWriteCoord = [&](const CoordVar& coord) {
        const std::string needle = ", " + coord.name;
        const std::string replacement =
            ", " + std::string(coord.castType) + "(" + coord.name + ")";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            const std::size_t line = msl.rfind('\n', pos);
            const std::size_t begin = (line == std::string::npos) ? 0 : line + 1;
            const std::size_t writePos = msl.rfind(".write(", pos);
            const std::size_t after = pos + needle.size();
            if (writePos == std::string::npos || writePos < begin ||
                (after < msl.size() && isIdentifierChar(msl[after]))) {
                pos = after;
                continue;
            }
            msl.replace(pos, needle.size(), replacement);
            pos += replacement.size();
        }
    };

    for (const auto& coord : coords) {
        replaceReadCoord(coord);
        replaceWriteCoord(coord);
    }
}

bool injectFragmentCoordYFixup(std::string& msl,
                               bool pixelCenterInteger) {
    static constexpr const char* kFragCoordParam =
        "float4 gl_FragCoord [[position]]";
    static constexpr const char* kParamsName = "_appgl_FragCoordParams";
    if (msl.find(kFragCoordParam) == std::string::npos ||
        msl.find(kParamsName) != std::string::npos) {
        return false;
    }

    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) return false;
    const std::size_t paramStart = mainPos + 6;
    std::size_t depth = 1;
    std::size_t paramEnd = paramStart;
    while (paramEnd < msl.size() && depth > 0) {
        const char c = msl[paramEnd];
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
            if (depth == 0) break;
        }
        ++paramEnd;
    }
    if (depth != 0 || paramEnd >= msl.size()) return false;

    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) return false;

    const std::string param =
        ", constant float4& " + std::string(kParamsName) +
        " [[buffer(" + std::to_string(kFragCoordParamsBufferSlot) + ")]]";
    msl.insert(paramEnd, param);
    const std::size_t adjustedBodyOpen = bodyOpen + param.size();

    const char* bias = pixelCenterInteger ? "-0.5f" : "0.0f";
    const std::string injection =
        "\n    // Sprint 18 Bank D-3: shader-side FragCoord-Y synthesis.\n"
        "    // Metal [[position]].y is top-left; when GL clip origin is LOWER_LEFT,\n"
        "    // buffer(15) flips it to GL bottom-left without touching the\n"
        "    // 5930a4d/c196254 FBO readback orientation markers.\n"
        "    gl_FragCoord.y = _appgl_FragCoordParams.x +\n"
        "        (_appgl_FragCoordParams.y * gl_FragCoord.y) +\n"
        "        (_appgl_FragCoordParams.z * " + std::string(bias) + ");";
    msl.insert(adjustedBodyOpen + 1, injection);
    return true;
}

// `layout(pixel_center_integer)` asks for gl_FragCoord.xy to name the INTEGER
// pixel index. Metal's `[[position]]` is always centre-sampled (index + 0.5) in
// BOTH components, and that is true whichever way the rows run — the pixel
// centre offset is not a property of the origin convention.
// injectFragmentCoordYFixup() folds the Y half of this bias into the buffer(15)
// payload, but nothing ever removed the half-texel from X. Under
// `pixel_center_integer` a shader therefore read gl_FragCoord.x = x + 0.5.
// Fix it shader-side with a constant, so it is independent of the Y flip and
// applies under origin_upper_left too.
bool injectFragmentPixelCenterIntegerXFixup(std::string& msl) {
    static constexpr const char* kFragCoordParam =
        "float4 gl_FragCoord [[position]]";
    static constexpr const char* kMarker =
        "gl_FragCoord.x = gl_FragCoord.x - 0.5f;";
    if (msl.find(kFragCoordParam) == std::string::npos ||
        msl.find(kMarker) != std::string::npos) {
        return false;
    }

    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) return false;
    std::size_t depth = 1;
    std::size_t paramEnd = mainPos + 6;
    while (paramEnd < msl.size() && depth > 0) {
        const char c = msl[paramEnd];
        if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
            if (depth == 0) break;
        }
        ++paramEnd;
    }
    if (depth != 0 || paramEnd >= msl.size()) return false;

    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) return false;

    const std::string injection =
        std::string("\n    // pixel_center_integer: Metal [[position]].x is the\n"
                    "    // pixel CENTRE; GL asks for the integer pixel index.\n"
                    "    ") + kMarker;
    msl.insert(bodyOpen + 1, injection);
    return true;
}

bool rewriteFragmentSamplePositionYForGL(std::string& msl) {
    static constexpr const char* kSamplePositionDecl =
        "float2 gl_SamplePosition = get_sample_position(gl_SampleID);";
    static constexpr const char* kSamplePositionYFlip =
        "float2 gl_SamplePosition = get_sample_position(gl_SampleID);\n"
        "    gl_SamplePosition.y = 1.0f - gl_SamplePosition.y;";
    if (msl.find("gl_SamplePosition.y = 1.0f - gl_SamplePosition.y") !=
        std::string::npos) {
        return false;
    }
    bool rewritten = false;
    std::size_t pos = 0;
    while ((pos = msl.find(kSamplePositionDecl, pos)) != std::string::npos) {
        msl.replace(pos, std::strlen(kSamplePositionDecl), kSamplePositionYFlip);
        pos += std::strlen(kSamplePositionYFlip);
        rewritten = true;
    }
    return rewritten;
}

bool rewriteFragmentInterpolateAtOffsetYForGL(std::string& msl) {
    static constexpr const char* kCallNeedle = ".interpolate_at_offset(";
    static constexpr const char* kHelperName =
        "appgl_gl_to_metal_interpolate_offset";
    static constexpr const char* kUsingAnchor = "using namespace metal;\n";
    static constexpr const char* kHelper =
        "\nstatic inline float2 appgl_gl_to_metal_interpolate_offset(float2 p)\n"
        "{\n"
        "    return float2(p.x, 1.0f - p.y);\n"
        "}\n";

    bool rewritten = false;
    std::size_t pos = 0;
    while ((pos = msl.find(kCallNeedle, pos)) != std::string::npos) {
        const std::size_t open = pos + std::strlen(kCallNeedle) - 1u;
        std::size_t close = std::string::npos;
        if (!findMatchingParen(msl, open, close)) {
            pos += std::strlen(kCallNeedle);
            continue;
        }
        const std::string arg = msl.substr(open + 1u, close - open - 1u);
        if (arg.find(kHelperName) != std::string::npos) {
            pos = close + 1u;
            continue;
        }
        const std::string replacement =
            std::string(kHelperName) + "(" + arg + ")";
        msl.replace(open + 1u, close - open - 1u, replacement);
        pos = open + 1u + replacement.size();
        rewritten = true;
    }

    if (rewritten &&
        msl.find("static inline float2 appgl_gl_to_metal_interpolate_offset") ==
            std::string::npos) {
        const std::size_t usingPos = msl.find(kUsingAnchor);
        if (usingPos != std::string::npos) {
            msl.insert(usingPos + std::strlen(kUsingAnchor), kHelper);
        } else {
            msl.insert(0, kHelper);
        }
    }
    return rewritten;
}

// Metal's `dfdy` differentiates with respect to the render target's ROW
// index, which grows downward. GL's `dFdy` differentiates with respect to
// the window y coordinate, which grows upward whenever the clip origin is
// LOWER_LEFT and the vertex stage did not already mirror gl_Position.y
// (MetalFrameGraph's `clipControlShaderYFixup`). In that regime the two
// differ by exactly a sign.
//
// This is the derivative rider on the Y-flip that
// `injectFragmentCoordYFixup`, `rewriteFragmentSamplePositionYForGL` and
// `rewriteFragmentInterpolateAtOffsetYForGL` already compensate: the
// coordinate was flipped, the thing that travels alongside it -- its own
// derivative -- was not. `fwidth` is unaffected because it takes |dFdy|,
// which is why glsl-fwidth passed while glsl-derivs returned green=0
// (0.5*dFdy came back negative and clamped on the UNORM write).
//
// The per-draw sign already exists: `_appgl_FragCoordParams.w`, which the
// four MetalFrameGraph payload sites now carry (it was a hard 0.0f pad).
// Reusing that buffer means no new slot, no new plan/cache plumbing --
// `fragmentNeedsFragCoordParams` is derived by searching the emitted MSL
// for `_appgl_FragCoordParams`, so injecting the parameter here is enough
// to make the runtime bind slot 15.
//
// Only occurrences inside main0's body are rewritten: the params buffer is
// a main0 parameter, so a `dfdy` inside a SPIRV-Cross-emitted helper
// function could not see it. Those keep the pre-existing behaviour rather
// than failing to compile.
bool rewriteFragmentDerivativeYForGL(std::string& msl) {
    static constexpr const char* kSignExpr = "_appgl_FragCoordParams.w";
    static constexpr const char* kParamsName = "_appgl_FragCoordParams";
    static constexpr const char* kCall = "dfdy(";
    if (msl.find(kSignExpr) != std::string::npos) {
        return false;
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::size_t bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) {
        return false;
    }
    std::size_t depth = 1;
    std::size_t bodyClose = bodyOpen + 1;
    while (bodyClose < msl.size() && depth > 0) {
        const char c = msl[bodyClose];
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0) break;
        }
        ++bodyClose;
    }
    if (depth != 0 || bodyClose >= msl.size()) {
        return false;
    }

    struct Wrap {
        std::size_t begin;
        std::size_t end;   // one past the closing paren
        std::string text;
    };
    std::vector<Wrap> wraps;
    std::size_t pos = bodyOpen;
    while ((pos = msl.find(kCall, pos)) != std::string::npos &&
           pos < bodyClose) {
        if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
            pos += std::strlen(kCall);
            continue;
        }
        const std::size_t open = pos + std::strlen(kCall) - 1u;
        std::size_t close = std::string::npos;
        if (!findMatchingParen(msl, open, close) || close >= bodyClose) {
            pos += std::strlen(kCall);
            continue;
        }
        wraps.push_back({
            pos,
            close + 1u,
            "(" + std::string(kSignExpr) + " * " +
                msl.substr(pos, close + 1u - pos) + ")"
        });
        pos = close + 1u;
    }
    if (wraps.empty()) {
        return false;
    }

    for (auto it = wraps.rbegin(); it != wraps.rend(); ++it) {
        msl.replace(it->begin, it->end - it->begin, it->text);
    }

    if (msl.find(kParamsName) == std::string::npos ||
        msl.rfind(kParamsName, paramEnd) == std::string::npos ||
        msl.find(std::string(kParamsName) + " [[buffer(") == std::string::npos) {
        const std::size_t paramStart = msl.rfind('(', paramEnd);
        bool hasExistingParams = false;
        if (paramStart != std::string::npos) {
            for (std::size_t i = paramStart + 1; i < paramEnd; ++i) {
                if (!std::isspace(static_cast<unsigned char>(msl[i]))) {
                    hasExistingParams = true;
                    break;
                }
            }
        }
        const std::string param =
            std::string(hasExistingParams ? ", " : "") +
            "constant float4& " + std::string(kParamsName) +
            " [[buffer(" + std::to_string(kFragCoordParamsBufferSlot) + ")]]";
        msl.insert(paramEnd, param);
    }
    return true;
}

bool eraseNoOpFragDepthWrite(std::string& msl) {
    static constexpr const char* kDepthField =
        "float gl_FragDepth [[depth(any)]];";
    static constexpr const char* kDepthAssign =
        "out.gl_FragDepth = gl_FragCoord.z;";
    if (msl.find("float4 gl_FragCoord [[position]]") == std::string::npos ||
        msl.find(kDepthField) == std::string::npos ||
        msl.find(kDepthAssign) == std::string::npos) {
        return false;
    }

    std::size_t depthMentions = 0;
    std::size_t search = 0;
    while ((search = msl.find("gl_FragDepth", search)) != std::string::npos) {
        ++depthMentions;
        search += std::strlen("gl_FragDepth");
    }
    if (depthMentions != 2) {
        return false;
    }

    auto eraseLineContaining = [&](const char* needle) -> bool {
        const std::size_t pos = msl.find(needle);
        if (pos == std::string::npos) {
            return false;
        }
        const std::size_t lineStart = msl.rfind('\n', pos);
        const std::size_t eraseStart =
            (lineStart == std::string::npos) ? 0 : lineStart + 1;
        const std::size_t lineEnd = msl.find('\n', pos);
        const std::size_t eraseEnd =
            (lineEnd == std::string::npos) ? msl.size() : lineEnd + 1;
        msl.erase(eraseStart, eraseEnd - eraseStart);
        return true;
    };
    auto eraseOnce = [](std::string& text,
                        const std::string& needle) -> bool {
        const std::size_t pos = text.find(needle);
        if (pos == std::string::npos) {
            return false;
        }
        text.erase(pos, needle.size());
        return true;
    };
    auto eraseFragCoordFixupBlock = [](std::string& text) -> bool {
        static constexpr const char* kMarker =
            "    // Sprint 18 Bank D-3: shader-side FragCoord-Y synthesis.";
        const std::size_t begin = text.find(kMarker);
        if (begin == std::string::npos) {
            return false;
        }
        const std::size_t zLine = text.find("_appgl_FragCoordParams.z", begin);
        if (zLine == std::string::npos) {
            return false;
        }
        const std::size_t semi = text.find(';', zLine);
        if (semi == std::string::npos) {
            return false;
        }
        const std::size_t lineEnd = text.find('\n', semi);
        const std::size_t end =
            (lineEnd == std::string::npos) ? text.size() : lineEnd + 1;
        text.erase(begin, end - begin);
        return true;
    };

    // GLSL `gl_FragDepth = gl_FragCoord.z` is a semantic no-op. Keeping it as
    // an explicit Metal depth output can introduce a strict-compare precision
    // edge versus fixed-function raster depth, so let Metal use its native
    // raster depth when SPIRV-Cross emitted exactly this pattern.
    const bool erasedAssign = eraseLineContaining(kDepthAssign);
    const bool erasedField = eraseLineContaining(kDepthField);
    if (erasedAssign && erasedField) {
        std::string trial = msl;
        (void)eraseFragCoordFixupBlock(trial);
        (void)eraseOnce(trial, ", float4 gl_FragCoord [[position]]");
        (void)eraseOnce(trial, "float4 gl_FragCoord [[position]], ");
        const std::string fragCoordParams =
            ", constant float4& _appgl_FragCoordParams [[buffer(" +
            std::to_string(kFragCoordParamsBufferSlot) + ")]]";
        const std::string leadingFragCoordParams =
            "constant float4& _appgl_FragCoordParams [[buffer(" +
            std::to_string(kFragCoordParamsBufferSlot) + ")]], ";
        (void)eraseOnce(trial, fragCoordParams);
        (void)eraseOnce(trial, leadingFragCoordParams);
        if (trial.find("gl_FragCoord") == std::string::npos &&
            trial.find("_appgl_FragCoordParams") == std::string::npos) {
            msl = std::move(trial);
        }
    }
    return erasedAssign && erasedField;
}

bool findMain0ParameterEnd(const std::string& msl, std::size_t& paramEnd) {
    std::size_t searchPos = 0;
    while (true) {
        const std::size_t mainPos = msl.find("main0(", searchPos);
        if (mainPos == std::string::npos) return false;
        if (mainPos > 0 && isIdentifierChar(msl[mainPos - 1])) {
            searchPos = mainPos + 1;
            continue;
        }
        const std::size_t paramStart = mainPos + 6;
        std::size_t depth = 1;
        paramEnd = paramStart;
        while (paramEnd < msl.size() && depth > 0) {
            const char c = msl[paramEnd];
            if (c == '(') {
                ++depth;
            } else if (c == ')') {
                --depth;
                if (depth == 0) break;
            }
            ++paramEnd;
        }
        if (depth != 0 || paramEnd >= msl.size()) {
            return false;
        }
        std::size_t afterParams = paramEnd + 1;
        while (afterParams < msl.size() &&
               std::isspace(static_cast<unsigned char>(msl[afterParams]))) {
            ++afterParams;
        }
        if (afterParams < msl.size() && msl[afterParams] == '{') {
            return true;
        }
        searchPos = paramStart;
    }
}

bool adjustVertexInstanceIDForMetalBaseInstance(std::string& msl) {
    static constexpr const char* kInstanceAttr = "[[instance_id]]";
    static constexpr const char* kBaseInstanceAttr = "[[base_instance]]";
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::size_t mainPos = msl.rfind("main0(", paramEnd);
    if (mainPos == std::string::npos) {
        return false;
    }
    const std::size_t paramStart = mainPos + std::strlen("main0(");
    const std::size_t instanceAttr = msl.find(kInstanceAttr, paramStart);
    if (instanceAttr == std::string::npos || instanceAttr > paramEnd) {
        return false;
    }
    const std::size_t existingBaseAttr =
        msl.find(kBaseInstanceAttr, paramStart);
    if (existingBaseAttr != std::string::npos && existingBaseAttr < paramEnd) {
        return false;
    }

    std::size_t nameEnd = instanceAttr;
    while (nameEnd > paramStart &&
           std::isspace(static_cast<unsigned char>(msl[nameEnd - 1]))) {
        --nameEnd;
    }
    std::size_t nameStart = nameEnd;
    while (nameStart > paramStart && isIdentifierChar(msl[nameStart - 1])) {
        --nameStart;
    }
    if (nameStart == nameEnd) {
        return false;
    }
    const std::string instanceName = msl.substr(nameStart, nameEnd - nameStart);

    std::size_t bodyOpen = paramEnd + 1;
    while (bodyOpen < msl.size() &&
           std::isspace(static_cast<unsigned char>(msl[bodyOpen]))) {
        ++bodyOpen;
    }
    if (bodyOpen >= msl.size() || msl[bodyOpen] != '{') {
        return false;
    }

    const std::string baseParam = ", uint appgl_BaseInstance [[base_instance]]";
    const std::string adjustment =
        "\n    " + instanceName + " -= appgl_BaseInstance;";
    std::string patched = msl;
    const std::size_t instanceAttrEnd = instanceAttr + std::strlen(kInstanceAttr);
    patched.insert(instanceAttrEnd, baseParam);
    if (instanceAttrEnd <= bodyOpen) {
        bodyOpen += baseParam.size();
    }
    patched.insert(bodyOpen + 1, adjustment);
    msl = std::move(patched);
    return true;
}

std::unordered_set<std::string> collectTextureBufferResourceNames(
    spirv_cross::Compiler& compiler,
    const spirv_cross::ShaderResources& resources) {
    std::unordered_set<std::string> names;
    auto isBufferImageType = [&](std::uint32_t typeId) {
        if (typeId == 0) {
            return false;
        }
        try {
            const auto& type = compiler.get_type(typeId);
            return type.image.dim == spv::DimBuffer;
        } catch (...) {
            return false;
        }
    };
    auto visit = [&](const auto& list) {
        for (const auto& res : list) {
            if (!isBufferImageType(res.type_id) &&
                !isBufferImageType(res.base_type_id)) {
                continue;
            }
            if (!res.name.empty()) {
                names.insert(res.name);
            }
            const std::string compilerName = compiler.get_name(res.id);
            if (!compilerName.empty()) {
                names.insert(compilerName);
            }
        }
    };
    visit(resources.sampled_images);
    visit(resources.separate_images);
    visit(resources.storage_images);
    return names;
}

// The names of the rectangle depth textures a stage samples (a
// sampler2DRectShadow): the SPIR-V image dimension Rect with the depth flag.
// The translated texture takes the name the stage gives the variable.
std::unordered_set<std::string> collectRectangleDepthResourceNames(
    spirv_cross::Compiler& compiler,
    const spirv_cross::ShaderResources& resources) {
    std::unordered_set<std::string> names;
    auto isRectangleDepth = [&](std::uint32_t typeId) {
        if (typeId == 0) {
            return false;
        }
        try {
            const auto& type = compiler.get_type(typeId);
            return type.image.dim == spv::DimRect && type.image.depth;
        } catch (...) {
            return false;
        }
    };
    auto visit = [&](const auto& list) {
        for (const auto& res : list) {
            if (!isRectangleDepth(res.type_id) &&
                !isRectangleDepth(res.base_type_id)) {
                continue;
            }
            if (!res.name.empty()) {
                names.insert(res.name);
            }
            const std::string compilerName = compiler.get_name(res.id);
            if (!compilerName.empty()) {
                names.insert(compilerName);
            }
        }
    };
    visit(resources.sampled_images);
    visit(resources.separate_images);
    return names;
}

// The names of the depth textures a stage samples (a shadow sampler of any
// dimension: the SPIR-V image with the depth flag). SPIRV-Cross declares
// each as its plain texture type and casts it to the depth type with
// spvDepthCast() at every comparison; the translated texture takes the name
// the stage gives the variable.
std::unordered_set<std::string> collectDepthResourceNames(
    spirv_cross::Compiler& compiler,
    const spirv_cross::ShaderResources& resources) {
    std::unordered_set<std::string> names;
    auto isDepth = [&](std::uint32_t typeId) {
        if (typeId == 0) {
            return false;
        }
        try {
            return compiler.get_type(typeId).image.depth;
        } catch (...) {
            return false;
        }
    };
    auto visit = [&](const auto& list) {
        for (const auto& res : list) {
            if (!isDepth(res.type_id) && !isDepth(res.base_type_id)) {
                continue;
            }
            if (!res.name.empty()) {
                names.insert(res.name);
            }
            const std::string compilerName = compiler.get_name(res.id);
            if (!compilerName.empty()) {
                names.insert(compilerName);
            }
        }
    };
    visit(resources.sampled_images);
    visit(resources.separate_images);
    return names;
}

bool injectTextureBufferSizeSidecar(
    std::string& msl,
    const std::unordered_set<std::string>& textureBufferNames,
    std::uint32_t bufferSlot) {
    static constexpr const char* kSidecarName = "_appgl_TextureBufferSizes";
    const std::string bufferAttribute =
        "[[buffer(" + std::to_string(bufferSlot) + ")]]";
    if (textureBufferNames.empty() ||
        msl.find(kSidecarName) != std::string::npos ||
        msl.find(bufferAttribute) != std::string::npos) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }

    std::vector<std::pair<std::string, std::string>> replacements;
    for (const std::string& name : textureBufferNames) {
        if (name.empty()) {
            continue;
        }
        const std::string textureMarker = name + " [[texture(";
        std::size_t markerPos = msl.find(textureMarker);
        if (markerPos == std::string::npos) {
            continue;
        }
        std::size_t slotPos = markerPos + textureMarker.size();
        std::uint32_t slot = 0;
        bool haveDigit = false;
        while (slotPos < msl.size() &&
               std::isdigit(static_cast<unsigned char>(msl[slotPos]))) {
            haveDigit = true;
            slot = slot * 10u + static_cast<std::uint32_t>(msl[slotPos] - '0');
            ++slotPos;
        }
        if (!haveDigit) {
            continue;
        }

        const std::string textureSizeExpr =
            name + ".get_width() * " + name + ".get_height()";
        const std::string sidecarExpr =
            std::string(kSidecarName) + "[" + std::to_string(slot) + "]";
        if (msl.find(textureSizeExpr) != std::string::npos) {
            replacements.emplace_back(textureSizeExpr, sidecarExpr);
        }
    }

    if (replacements.empty()) {
        return false;
    }
    const std::string param =
        ", constant uint* " + std::string(kSidecarName) + " [[buffer(" +
        std::to_string(bufferSlot) + ")]]";
    msl.insert(paramEnd, param);
    for (const auto& replacement : replacements) {
        std::size_t pos = 0;
        while ((pos = msl.find(replacement.first, pos)) != std::string::npos) {
            msl.replace(pos, replacement.first.size(), replacement.second);
            pos += replacement.second.size();
        }
    }
    threadTextureReductionModesThroughHelpers(msl, kSidecarName);
    return true;
}

// Shadow-compare coordinate control. Bit 0 flips FBO-produced 2D depth
// coordinates for LOWER_LEFT rendering. Bit 1 clamps cube/cube-array
// directions to the selected face interior when seamless cube sampling is
// disabled. The cube inset is derived from the actual lookup LOD, including
// implicit, bias, and explicit-gradient forms. Returns false with the input
// untouched when a required rewrite anchor is unavailable. Bit 4 clamps the
// reference of a comparison against a fixed-point depth format; the textures
// named in rectangleDepthNames are rectangle textures. A receiver is either
// declared with a depth type (depth2d<T>, depthcube<T>, ...), its comparisons
// called on it, or, as SPIRV-Cross declares a depth texture, with its plain
// texture type and its comparisons called on spvDepthCast(<name>): an
// entry-point texture named in depthResourceNames or cast by main0, or a
// helper function's parameter that receives one.
// A function of another stage than the fragment stage (fragmentStage false)
// takes the same control but for what needs the fragment stage: Metal has
// derivatives and the bias option in fragment functions only, and GL takes
// the level of detail of a lookup there from the lookup's own level or
// gradients, or as zero (GL 4.6 core section 11.1.3.5). So a comparison
// without a level-of-detail option keeps its form (no bias option is added
// and a cube map's is not replaced by the face-clamp lookup), and a
// one-dimensional comparison takes the two-dimensional control instead of
// the one-dimensional helpers and their level texture.
bool injectDepthCompareControl(
    std::string& msl,
    const std::unordered_set<std::string>& rectangleDepthNames,
    const std::unordered_set<std::string>& depthResourceNames,
    bool fragmentStage) {
    static constexpr const char* kControlName = "_appgl_CmpControls";
    static constexpr const char* kOneDMipName = "_appgl_Cmp1DMips";
    static constexpr const char* kHelperOneDMipName =
        "_appgl_Cmp1DMipsForHelper";
    const std::string oneDMipGlobalArgs = kOneDMipName;
    const std::string oneDMipHelperArgs = kHelperOneDMipName;
    const std::string oneDMipHelperParams =
        ", texture2d<float> " +
        std::string(kHelperOneDMipName);
    if (msl.find("sample_compare") == std::string::npos &&
        msl.find("gather_compare") == std::string::npos) {
        return false;
    }
    if (msl.find(kControlName) != std::string::npos) {
        return false;
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::size_t mainPos = msl.find("main0(");
    const std::size_t paramStart = mainPos + 6;
    const std::string params = msl.substr(paramStart, paramEnd - paramStart);
    // Collect all depth receiver names and Metal texture slots from the
    // entry-point signature. Cube-array calls place the array index between
    // the coordinate and compare value, which matters when locating an
    // optional LOD-control argument.
    struct CompareReceiver {
        std::string name;
        unsigned slot = 0;
        bool cube = false;
        bool cubeArray = false;
        std::string helperControlExpr;
        // The function whose bodies hold the receiver's compares: main0
        // for an entry-point texture, the helper for its depth parameter.
        std::string scope;
        // An array receiver (depth2d_array, depthcube_array) takes the
        // layer between the coordinate and the reference value.
        bool array = false;
        // A rectangle receiver is addressed in texels: its compares reflect
        // the coordinate by the level's height.
        bool rectangle = false;
        // The expression its comparisons are called on and that the
        // helpers below take as their depth texture: the name of a receiver
        // declared with a depth type, spvDepthCast(<name>) for one declared
        // with its plain texture type.
        std::string call;
    };
    std::vector<CompareReceiver> receivers;
    static constexpr const char* kDepthCast = "spvDepthCast(";
    const auto castOf = [](const std::string& name) {
        return std::string(kDepthCast) + name + ")";
    };
    const auto trimmedText = [](const std::string& value) {
        const std::size_t begin = value.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) return std::string();
        const std::size_t end = value.find_last_not_of(" \t\r\n");
        return value.substr(begin, end - begin + 1);
    };
    // An entry-point texture of a plain type is a receiver when it is a depth
    // texture of the module or when main0's body casts it at a comparison.
    std::size_t main0BodyOpen = paramEnd + 1;
    while (main0BodyOpen < msl.size() &&
           std::isspace(static_cast<unsigned char>(msl[main0BodyOpen]))) {
        ++main0BodyOpen;
    }
    std::size_t main0BodyClose = 0;
    const bool main0BodyFound =
        findMatchingBrace(msl, main0BodyOpen, main0BodyClose);
    const auto castInMain0 = [&](const std::string& name) {
        if (!main0BodyFound) return false;
        const std::size_t at = msl.find(castOf(name), main0BodyOpen);
        return at != std::string::npos && at < main0BodyClose;
    };
    struct CompareReceiverType {
        const char* needle;
        bool cube;
        bool cubeArray;
        // A plain texture type: a receiver only for a depth texture.
        bool plain = false;
    };
    for (const CompareReceiverType receiverType : {
             CompareReceiverType{"depth2d_array<", false, false},
             CompareReceiverType{"depth2d<", false, false},
             CompareReceiverType{"depthcube_array<", true, true},
             CompareReceiverType{"depthcube<", true, false},
             CompareReceiverType{"texture2d_array<", false, false, true},
             CompareReceiverType{"texture2d<", false, false, true},
             CompareReceiverType{"texturecube_array<", true, true, true},
             CompareReceiverType{"texturecube<", true, false, true},
         }) {
        const char* typeNeedle = receiverType.needle;
        std::size_t search = 0;
        while ((search = params.find(typeNeedle, search)) != std::string::npos) {
            const std::size_t close = params.find('>', search);
            if (close == std::string::npos) break;
            std::size_t nameStart = close + 1;
            while (nameStart < params.size() &&
                   std::isspace(static_cast<unsigned char>(params[nameStart]))) {
                ++nameStart;
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < params.size() &&
                   (std::isalnum(static_cast<unsigned char>(params[nameEnd])) ||
                    params[nameEnd] == '_')) {
                ++nameEnd;
            }
            const std::size_t texAttr = params.find("[[texture(", nameEnd);
            const std::string receiverName =
                params.substr(nameStart, nameEnd - nameStart);
            if (nameEnd > nameStart && texAttr != std::string::npos &&
                (!receiverType.plain ||
                 depthResourceNames.count(receiverName) != 0 ||
                 castInMain0(receiverName))) {
                const std::size_t slotStart = texAttr + 10;
                const unsigned slot = static_cast<unsigned>(
                    std::strtoul(params.c_str() + slotStart, nullptr, 10));
                receivers.push_back({
                    receiverName,
                    slot,
                    receiverType.cube,
                    receiverType.cubeArray,
                    {},
                    "main0",
                });
                receivers.back().array =
                    std::strcmp(typeNeedle, "depth2d_array<") == 0 ||
                    std::strcmp(typeNeedle, "texture2d_array<") == 0 ||
                    receiverType.cubeArray;
                receivers.back().rectangle =
                    rectangleDepthNames.count(receivers.back().name) != 0;
                receivers.back().call = receiverType.plain
                    ? castOf(receiverName)
                    : receiverName;
            }
            search = nameEnd;
        }
    }
    if (receivers.empty()) {
        return false;
    }

    // Abandonment is observable: a compare shader we could not safely
    // rewrite stays UNFLIPPED (pre-fix behavior, fast) — loud stderr so
    // a silently-unflipped shader cannot masquerade as fixed.
    static std::atomic<std::uint64_t> abandonCount{0};
    const auto abandonRewrite = [&](const char* why) -> bool {
        const std::uint64_t n =
            abandonCount.fetch_add(1, std::memory_order_relaxed) + 1;
        std::fprintf(stderr,
            "[APPGL] compare-flip rewrite ABANDONED (%s) total=%llu — "
            "shader keeps unflipped compare sampling\n",
            why, static_cast<unsigned long long>(n));
        std::fflush(stderr);
        return false;
    };

    // All mutations land on a working copy so any anchor failure can
    // fall back to the untouched original.
    std::string working = msl;

    static constexpr const char* kHelperControlName =
        "_appgl_CmpControlForHelper";
    std::vector<std::string> helperNames;
    std::vector<std::string> helperReceiverNames;
    std::size_t helperScan = 0;
    while (true) {
        const std::size_t depth2dPos = working.find("depth2d", helperScan);
        const std::size_t depthCubePos = working.find("depthcube", helperScan);
        if (depth2dPos == std::string::npos &&
            depthCubePos == std::string::npos) {
            break;
        }
        const bool cube = depth2dPos == std::string::npos ||
            (depthCubePos != std::string::npos && depthCubePos < depth2dPos);
        helperScan = cube ? depthCubePos : depth2dPos;
        const bool cubeArray = cube &&
            working.compare(helperScan, 16, "depthcube_array<") == 0;
        const bool twoDArray = !cube &&
            working.compare(helperScan, 14, "depth2d_array<") == 0;
        const std::size_t typeLength = cube ? 9u : 7u;
        const std::size_t open = working.rfind('(', helperScan);
        const std::size_t prevClose = working.rfind(')', helperScan);
        if (open == std::string::npos ||
            (prevClose != std::string::npos && prevClose > open)) {
            helperScan += typeLength;
            continue;
        }
        std::size_t nameEnd = open;
        while (nameEnd > 0 &&
               std::isspace(static_cast<unsigned char>(working[nameEnd - 1]))) {
            --nameEnd;
        }
        std::size_t nameStart = nameEnd;
        while (nameStart > 0 &&
               (std::isalnum(static_cast<unsigned char>(working[nameStart - 1])) ||
                working[nameStart - 1] == '_')) {
            --nameStart;
        }
        const std::string helperName =
            working.substr(nameStart, nameEnd - nameStart);
        const std::size_t typeClose = working.find('>', helperScan);
        if (helperName.empty() || helperName == "main0" ||
            typeClose == std::string::npos) {
            helperScan += typeLength;
            continue;
        }
        std::size_t receiverStart = typeClose + 1;
        while (receiverStart < working.size() &&
               std::isspace(static_cast<unsigned char>(working[receiverStart]))) {
            ++receiverStart;
        }
        std::size_t receiverEnd = receiverStart;
        while (receiverEnd < working.size() &&
               (std::isalnum(static_cast<unsigned char>(working[receiverEnd])) ||
                working[receiverEnd] == '_')) {
            ++receiverEnd;
        }
        std::size_t signatureDepth = 1;
        std::size_t signatureCursor = open + 1;
        while (signatureCursor < working.size() && signatureDepth > 0) {
            if (working[signatureCursor] == '(') ++signatureDepth;
            else if (working[signatureCursor] == ')') --signatureDepth;
            ++signatureCursor;
        }
        std::size_t afterSignature = signatureCursor;
        while (afterSignature < working.size() &&
               std::isspace(static_cast<unsigned char>(working[afterSignature]))) {
            ++afterSignature;
        }
        if (signatureDepth != 0 || afterSignature >= working.size() ||
            working[afterSignature] != '{' || receiverEnd <= receiverStart) {
            helperScan += typeLength;
            continue;
        }
        const std::string receiverName =
            working.substr(receiverStart, receiverEnd - receiverStart);
        const auto helperIt =
            std::find(helperNames.begin(), helperNames.end(), helperName);
        if (helperIt != helperNames.end()) {
            const std::size_t index = static_cast<std::size_t>(
                std::distance(helperNames.begin(), helperIt));
            if (helperReceiverNames[index] != receiverName) {
                return abandonRewrite("multi-depth-receiver-helper");
            }
        } else {
            helperNames.push_back(helperName);
            helperReceiverNames.push_back(receiverName);
            receivers.push_back({
                receiverName,
                0u,
                cube,
                cubeArray,
                kHelperControlName,
                helperName,
            });
            receivers.back().array = cubeArray || twoDArray;
            receivers.back().call = receiverName;
        }
        helperScan = receiverEnd;
    }

    // SPIRV-Cross declares a depth texture with its plain texture type, as
    // it declares every other texture, and passes it to the helper functions
    // that read it as a parameter of that type. A helper's parameter of a
    // plain texture type is a receiver when it holds a depth texture: when
    // the helper's body casts it at a comparison, spvDepthCast(<parameter>),
    // when a call of the helper passes it a receiver of the calling function
    // (an entry-point texture, or a parameter of a helper calling a helper),
    // or when the helper passes it on at the place of another helper's
    // receiver; a GLSL sampler parameter has one type, so every texture that
    // reaches such a parameter is a depth texture. The search runs to a
    // fixpoint and also marks an entry-point texture that main0 passes on at
    // a receiver's place. These are the helper parameters a depth type would
    // name: their compares take the control, and each helper that holds one
    // takes the control record. A depth texture's element type is float;
    // the cross-compiler's own functions take theirs as a template argument
    // (spvDepthCast(texture2d<T>)) and are not searched.
    {
        struct PlainTextureType {
            const char* needle;
            bool cube;
            bool cubeArray;
            bool twoDArray;
        };
        static const PlainTextureType kPlainTypes[] = {
            {"texture2d_array<", false, false, true},
            {"texture2d<", false, false, false},
            {"texturecube_array<", true, true, false},
            {"texturecube<", true, false, false},
        };
        // The parameters of a signature `(...)`, split at the commas outside
        // parentheses, brackets and template arguments.
        const auto signatureParams = [&](std::size_t open, std::size_t close) {
            std::vector<std::string> out;
            int nesting = 0;
            std::size_t begin = open + 1;
            for (std::size_t i = open + 1; i < close; ++i) {
                const char c = working[i];
                if (c == '(' || c == '[' || c == '<') {
                    ++nesting;
                } else if ((c == ')' || c == ']' || c == '>') && nesting > 0) {
                    --nesting;
                } else if (c == ',' && nesting == 0) {
                    out.push_back(trimmedText(working.substr(begin, i - begin)));
                    begin = i + 1;
                }
            }
            out.push_back(trimmedText(working.substr(begin, close - begin)));
            return out;
        };
        // The arguments of a call, split at the commas outside parentheses
        // and brackets (an argument may hold a comparison).
        const auto callArguments = [&](std::size_t open, std::size_t close) {
            std::vector<std::string> out;
            int nesting = 0;
            std::size_t begin = open + 1;
            for (std::size_t i = open + 1; i < close; ++i) {
                const char c = working[i];
                if (c == '(' || c == '[') {
                    ++nesting;
                } else if ((c == ')' || c == ']') && nesting > 0) {
                    --nesting;
                } else if (c == ',' && nesting == 0) {
                    out.push_back(trimmedText(working.substr(begin, i - begin)));
                    begin = i + 1;
                }
            }
            out.push_back(trimmedText(working.substr(begin, close - begin)));
            return out;
        };
        struct PlainParam {
            std::string name;
            std::size_t index = 0;
            const PlainTextureType* type = nullptr;
            bool receiver = false;
        };
        struct PlainFunction {
            std::string name;
            std::size_t definition = 0;
            std::size_t bodyOpen = 0;
            std::size_t bodyClose = 0;
            std::vector<PlainParam> params;
        };
        std::vector<PlainFunction> functions;
        // Every helper definition whose signature holds a parameter of a
        // plain texture type, with each such parameter and its position.
        for (const PlainTextureType& plainType : kPlainTypes) {
            const std::string typeNeedle = plainType.needle;
            std::size_t scan = 0;
            while ((scan = working.find(typeNeedle, scan)) != std::string::npos) {
                const std::size_t typeAt = scan;
                scan += typeNeedle.size();
                if (typeAt > 0 && isIdentifierChar(working[typeAt - 1])) {
                    continue;
                }
                const std::size_t open = working.rfind('(', typeAt);
                const std::size_t prevClose = working.rfind(')', typeAt);
                if (open == std::string::npos ||
                    (prevClose != std::string::npos && prevClose > open)) {
                    continue;
                }
                std::size_t nameEnd = open;
                while (nameEnd > 0 &&
                       std::isspace(static_cast<unsigned char>(working[nameEnd - 1]))) {
                    --nameEnd;
                }
                std::size_t nameStart = nameEnd;
                while (nameStart > 0 && isIdentifierChar(working[nameStart - 1])) {
                    --nameStart;
                }
                const std::string helperName =
                    working.substr(nameStart, nameEnd - nameStart);
                if (helperName.empty() || helperName == "main0") {
                    continue;
                }
                std::size_t signatureClose = 0;
                if (!findMatchingParen(working, open, signatureClose)) {
                    continue;
                }
                std::size_t bodyOpen = signatureClose + 1;
                while (bodyOpen < working.size() &&
                       std::isspace(static_cast<unsigned char>(working[bodyOpen]))) {
                    ++bodyOpen;
                }
                std::size_t bodyClose = 0;
                if (bodyOpen >= working.size() || working[bodyOpen] != '{' ||
                    !findMatchingBrace(working, bodyOpen, bodyClose)) {
                    continue;
                }
                auto fn = std::find_if(functions.begin(), functions.end(),
                                       [&](const PlainFunction& f) {
                                           return f.definition == nameStart;
                                       });
                if (fn == functions.end()) {
                    functions.push_back({helperName, nameStart, bodyOpen,
                                         bodyClose, {}});
                    fn = functions.end() - 1;
                }
                const std::vector<std::string> signature =
                    signatureParams(open, signatureClose);
                for (std::size_t index = 0; index < signature.size(); ++index) {
                    const std::string& param = signature[index];
                    if (param.rfind(typeNeedle + "float>", 0) != 0) {
                        continue;
                    }
                    const std::size_t typeClose = param.find('>');
                    std::size_t paramNameStart = typeClose + 1;
                    while (paramNameStart < param.size() &&
                           std::isspace(static_cast<unsigned char>(param[paramNameStart]))) {
                        ++paramNameStart;
                    }
                    std::size_t paramNameEnd = paramNameStart;
                    while (paramNameEnd < param.size() &&
                           isIdentifierChar(param[paramNameEnd])) {
                        ++paramNameEnd;
                    }
                    if (paramNameEnd <= paramNameStart ||
                        paramNameEnd != param.size()) {
                        continue;
                    }
                    const std::string paramName =
                        param.substr(paramNameStart, paramNameEnd - paramNameStart);
                    if (std::none_of(fn->params.begin(), fn->params.end(),
                                     [&](const PlainParam& p) {
                                         return p.index == index;
                                     })) {
                        fn->params.push_back({paramName, index, &plainType, false});
                    }
                }
            }
        }
        std::sort(functions.begin(), functions.end(),
                  [](const PlainFunction& a, const PlainFunction& b) {
                      return a.definition < b.definition;
                  });
        // Rule one: the helper's body casts the parameter.
        for (PlainFunction& fn : functions) {
            for (PlainParam& p : fn.params) {
                const std::size_t castAt = working.find(castOf(p.name), fn.bodyOpen);
                p.receiver = castAt != std::string::npos && castAt < fn.bodyClose;
            }
        }
        // The calls of each helper: the calling function (main0, or a helper
        // of the list) and the call's arguments.
        struct HelperCall {
            std::size_t callee = 0;
            std::string caller;
            std::vector<std::string> args;
        };
        std::vector<HelperCall> calls;
        for (std::size_t f = 0; f < functions.size(); ++f) {
            const std::string needle = functions[f].name + "(";
            std::size_t at = 0;
            while ((at = working.find(needle, at)) != std::string::npos) {
                const std::size_t callAt = at;
                at += needle.size();
                if (callAt > 0 && isIdentifierChar(working[callAt - 1])) {
                    continue;
                }
                const std::size_t open = callAt + functions[f].name.size();
                std::size_t close = 0;
                if (!findMatchingParen(working, open, close)) {
                    continue;
                }
                std::size_t next = close + 1;
                while (next < working.size() &&
                       std::isspace(static_cast<unsigned char>(working[next]))) {
                    ++next;
                }
                if (next < working.size() && working[next] == '{') {
                    continue;  // a definition
                }
                std::string caller;
                if (main0BodyFound && callAt > main0BodyOpen &&
                    callAt < main0BodyClose) {
                    caller = "main0";
                } else {
                    for (const PlainFunction& fn : functions) {
                        if (callAt > fn.bodyOpen && callAt < fn.bodyClose) {
                            caller = fn.name;
                            break;
                        }
                    }
                }
                if (!caller.empty()) {
                    calls.push_back({f, caller, callArguments(open, close)});
                }
            }
        }
        // main0's body positions above are the input text's: the working
        // copy is the same text until the rewrites below.
        const auto entryReceiver = [&](const std::string& name) {
            for (const auto& receiver : receivers) {
                if (receiver.scope == "main0" && receiver.name == name) {
                    return true;
                }
            }
            return false;
        };
        std::vector<std::string> entryForwarded;
        bool grew = true;
        while (grew) {
            grew = false;
            for (const HelperCall& call : calls) {
                PlainFunction& callee = functions[call.callee];
                for (PlainParam& q : callee.params) {
                    if (q.index >= call.args.size()) {
                        continue;
                    }
                    const std::string& arg = call.args[q.index];
                    if (call.caller == "main0") {
                        const bool known = entryReceiver(arg) ||
                            std::find(entryForwarded.begin(), entryForwarded.end(),
                                      arg) != entryForwarded.end();
                        if (known && !q.receiver) {
                            q.receiver = true;
                            grew = true;
                        } else if (!known && q.receiver && !arg.empty() &&
                                   std::all_of(arg.begin(), arg.end(),
                                               [](char c) { return isIdentifierChar(c); })) {
                            entryForwarded.push_back(arg);
                            grew = true;
                        }
                        continue;
                    }
                    for (PlainFunction& caller : functions) {
                        if (caller.name != call.caller) {
                            continue;
                        }
                        for (PlainParam& p : caller.params) {
                            if (p.name != arg) {
                                continue;
                            }
                            if (p.receiver && !q.receiver) {
                                q.receiver = true;
                                grew = true;
                            } else if (q.receiver && !p.receiver) {
                                p.receiver = true;
                                grew = true;
                            }
                        }
                    }
                }
            }
        }
        // An entry-point texture passed on at a receiver's place: a receiver
        // of main0, with its texture slot.
        for (const std::string& name : entryForwarded) {
            for (const PlainTextureType& plainType : kPlainTypes) {
                const std::string decl = std::string(plainType.needle);
                std::size_t search = 0;
                bool added = false;
                while (!added &&
                       (search = params.find(decl, search)) != std::string::npos) {
                    const std::size_t close = params.find('>', search);
                    search += decl.size();
                    if (close == std::string::npos) break;
                    std::size_t nameStart = close + 1;
                    while (nameStart < params.size() &&
                           std::isspace(static_cast<unsigned char>(params[nameStart]))) {
                        ++nameStart;
                    }
                    if (params.compare(nameStart, name.size(), name) != 0 ||
                        (nameStart + name.size() < params.size() &&
                         isIdentifierChar(params[nameStart + name.size()]))) {
                        continue;
                    }
                    const std::size_t texAttr =
                        params.find("[[texture(", nameStart + name.size());
                    const std::size_t nextParam = params.find(',', nameStart);
                    if (texAttr == std::string::npos ||
                        (nextParam != std::string::npos && nextParam < texAttr)) {
                        continue;
                    }
                    receivers.push_back({
                        name,
                        static_cast<unsigned>(std::strtoul(
                            params.c_str() + texAttr + 10, nullptr, 10)),
                        plainType.cube,
                        plainType.cubeArray,
                        {},
                        "main0",
                    });
                    receivers.back().array = plainType.cubeArray || plainType.twoDArray;
                    receivers.back().rectangle = rectangleDepthNames.count(name) != 0;
                    receivers.back().call = castOf(name);
                    added = true;
                }
                if (added) break;
            }
        }
        // The helpers' receivers, in the order of the helpers' definitions;
        // a helper holding two is not rewritten, as one with two depth
        // parameters is not.
        for (const PlainFunction& fn : functions) {
            const PlainParam* found = nullptr;
            for (const PlainParam& p : fn.params) {
                if (!p.receiver) {
                    continue;
                }
                if (found != nullptr) {
                    return abandonRewrite("multi-depth-receiver-helper");
                }
                found = &p;
            }
            if (found == nullptr) {
                continue;
            }
            const auto helperIt =
                std::find(helperNames.begin(), helperNames.end(), fn.name);
            if (helperIt != helperNames.end()) {
                const std::size_t index = static_cast<std::size_t>(
                    std::distance(helperNames.begin(), helperIt));
                if (helperReceiverNames[index] != found->name) {
                    return abandonRewrite("multi-depth-receiver-helper");
                }
                continue;
            }
            helperNames.push_back(fn.name);
            helperReceiverNames.push_back(found->name);
            receivers.push_back({
                found->name,
                0u,
                found->type->cube,
                found->type->cubeArray,
                kHelperControlName,
                fn.name,
            });
            receivers.back().array = found->type->cubeArray || found->type->twoDArray;
            receivers.back().call = castOf(found->name);
        }
    }

    // A helper's depth parameter is a rectangle receiver when a call of the
    // helper passes a rectangle texture: an entry-point one, or the parameter
    // of a helper already marked (a helper calling a helper). A marked
    // parameter's compares reflect their coordinate in texels. GLSL gives a
    // sampler parameter one type, so a helper's parameter receives textures
    // of one kind; a helper whose signature holds depth parameters of both
    // kinds would have all of them marked.
    if (!rectangleDepthNames.empty()) {
        std::unordered_set<std::string> rectangleNames = rectangleDepthNames;
        bool grew = true;
        while (grew) {
            grew = false;
            for (auto& receiver : receivers) {
                if (receiver.helperControlExpr.empty() || receiver.rectangle) {
                    continue;
                }
                const std::string needle = receiver.scope + "(";
                std::size_t at = 0;
                while (!receiver.rectangle &&
                       (at = working.find(needle, at)) != std::string::npos) {
                    if (at > 0 && isIdentifierChar(working[at - 1])) {
                        at += needle.size();
                        continue;
                    }
                    const std::size_t open = at + receiver.scope.size();
                    std::size_t close = 0;
                    if (!findMatchingParen(working, open, close)) {
                        break;
                    }
                    std::size_t next = close + 1;
                    while (next < working.size() &&
                           std::isspace(static_cast<unsigned char>(working[next]))) {
                        ++next;
                    }
                    if (next < working.size() && working[next] != '{') {
                        int nesting = 0;
                        std::size_t begin = open + 1;
                        for (std::size_t i = open + 1; i <= close; ++i) {
                            const char c = working[i];
                            if (c == '(' || c == '[') {
                                ++nesting;
                            } else if ((c == ')' || c == ']') && nesting > 0) {
                                --nesting;
                            } else if ((c == ',' && nesting == 0) || i == close) {
                                const std::string argument =
                                    trimmedText(working.substr(begin, i - begin));
                                if (rectangleNames.count(argument) != 0) {
                                    receiver.rectangle = true;
                                    break;
                                }
                                begin = i + 1;
                            }
                        }
                    }
                    at = close + 1;
                }
                if (receiver.rectangle) {
                    rectangleNames.insert(receiver.name);
                    grew = true;
                }
            }
        }
    }

    // A compare call belongs to the function whose body holds it. A helper's
    // depth parameter can carry the name of an entry-point texture
    // (SPIRV-Cross passes a global sampler to the functions that read it
    // under the global's own name; every GLSL 1.20 shadow wrapper names its
    // sampler parameter s), and two helpers can share a parameter name. So a
    // receiver is matched only inside the bodies of its own function, the
    // entry point's textures in main0 and a helper's parameter in every
    // definition of that helper, with the control record that function can
    // see; matching by name alone rewrote such a call once per receiver of
    // that name.
    const auto functionBodies = [&](const std::string& name) {
        std::vector<std::pair<std::size_t, std::size_t>> bodies;
        const std::string needle = name + "(";
        std::size_t at = 0;
        while ((at = working.find(needle, at)) != std::string::npos) {
            if (at > 0 && isIdentifierChar(working[at - 1])) {
                at += needle.size();
                continue;
            }
            std::size_t close = 0;
            if (!findMatchingParen(working, at + name.size(), close)) {
                break;
            }
            std::size_t open = close + 1;
            while (open < working.size() &&
                   std::isspace(static_cast<unsigned char>(working[open]))) {
                ++open;
            }
            if (open >= working.size() || working[open] != '{') {
                at = close + 1;
                continue;
            }
            std::size_t depth = 0;
            std::size_t end = open;
            for (; end < working.size(); ++end) {
                if (working[end] == '{') {
                    ++depth;
                } else if (working[end] == '}' && --depth == 0) {
                    break;
                }
            }
            if (end >= working.size()) {
                break;
            }
            bodies.emplace_back(open, end);
            at = end;
        }
        return bodies;
    };
    const auto insideFunction = [&](const std::string& name,
                                     std::size_t at) {
        for (const auto& body : functionBodies(name)) {
            if (at > body.first && at < body.second) {
                return true;
            }
        }
        return false;
    };

    struct ArgumentSpan {
        std::size_t start = 0;
        std::size_t end = 0;
    };
    const auto trimmed = [](std::string value) {
        const std::size_t begin = value.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) return std::string();
        const std::size_t end = value.find_last_not_of(" \t\r\n");
        return value.substr(begin, end - begin + 1);
    };
    // The texture's LOD bias added to an explicit option of a 2D compare.
    // GL 4.6 core section 8.14.1 (equation 8.8) adds the bias of the texture
    // or sampler object to the level of detail of every lookup; the lod
    // argument of the explicit-level functions is the base level of detail,
    // and the gradients of the gradient functions give its scale factor
    // (GLSL 4.60 section 8.9.2). So a level gets the bias added (kept at or
    // above zero, as the colour path keeps its levels), a fragment bias gets
    // the sum, and both gradients are scaled by two to the power of the
    // bias, which adds the bias to the logarithm of the scale factor. An
    // option of another shape comes back unchanged.
    const auto withTextureLodBias = [&](const std::string& option,
                                        const std::string& lodBias) {
        const std::size_t open = option.find('(');
        std::size_t close = 0;
        if (open == std::string::npos ||
            !findMatchingParen(option, open, close) ||
            close + 1 != option.size()) {
            return option;
        }
        const std::string name = trimmed(option.substr(0, open));
        const std::string body =
            trimmed(option.substr(open + 1, close - open - 1));
        if (body.empty()) {
            return option;
        }
        if (name == "level") {
            return "level(max(0.0, (" + body + ") + " + lodBias + "))";
        }
        if (name == "bias") {
            return "bias((" + body + ") + " + lodBias + ")";
        }
        if (name != "gradient2d") {
            return option;
        }
        std::size_t depth = 0;
        std::size_t comma = std::string::npos;
        for (std::size_t i = 0; i < body.size(); ++i) {
            const char c = body[i];
            if (c == '(' || c == '[') {
                ++depth;
            } else if ((c == ')' || c == ']') && depth > 0) {
                --depth;
            } else if (c == ',' && depth == 0) {
                if (comma != std::string::npos) {
                    return option;
                }
                comma = i;
            }
        }
        if (comma == std::string::npos) {
            return option;
        }
        const std::string dPdx = trimmed(body.substr(0, comma));
        const std::string dPdy = trimmed(body.substr(comma + 1));
        if (dPdx.empty() || dPdy.empty()) {
            return option;
        }
        const std::string scale = "exp2(" + lodBias + ")";
        return "gradient2d((" + dPdx + ") * " + scale + ", (" + dPdy +
            ") * " + scale + ")";
    };

    // Wrap the coordinate argument (first arg after the sampler) of every
    // compare call. Cube receivers select an overload that computes the
    // face inset from the call's own LOD-control form.
    bool wrapped = false;
    bool needs1DMips = false;
    // A gather took the control: the gather helpers join the helper source.
    bool needsGatherHelpers = false;
    // A LUMINANCE-shaped legacy shadow shim, `float4(float3(<call>), 1.0)`,
    // equals _appgl_cmpExpandMode(<call>, flags) under the default
    // GL_DEPTH_TEXTURE_MODE, so absorbing it changes no value until a mode is
    // set. A bare `float4(<call>)` is also what a core
    // `vec4(texture(shadowSampler, ...))` compiles to, whose value is
    // (r,r,r,r); the array and promoted-1D sites therefore absorb only the
    // LUMINANCE shape.
    const auto absorbLuminanceWrapper = [&](std::size_t callStart,
                                            std::size_t callEnd,
                                            std::size_t& spanStart,
                                            std::size_t& spanEnd) {
        const auto skipSpaceFwd = [&](std::size_t i) {
            while (i < working.size() &&
                   std::isspace(static_cast<unsigned char>(working[i]))) {
                ++i;
            }
            return i;
        };
        std::size_t before = callStart;
        while (before > 0u &&
               std::isspace(static_cast<unsigned char>(working[before - 1u]))) {
            --before;
        }
        static constexpr const char kLum[] = "float4(float3(";
        const std::size_t lumSize = sizeof(kLum) - 1u;
        if (before < lumSize ||
            working.compare(before - lumSize, lumSize, kLum) != 0) {
            return false;
        }
        const std::size_t wrapStart = before - lumSize;
        if (wrapStart > 0u &&
            (std::isalnum(static_cast<unsigned char>(working[wrapStart - 1u])) ||
             working[wrapStart - 1u] == '_')) {
            return false;
        }
        std::size_t tail = skipSpaceFwd(callEnd);
        if (tail >= working.size() || working[tail] != ')') return false;
        tail = skipSpaceFwd(tail + 1u);
        if (tail >= working.size() || working[tail] != ',') return false;
        tail = skipSpaceFwd(tail + 1u);
        const std::size_t numStart = tail;
        while (tail < working.size() &&
               (std::isdigit(static_cast<unsigned char>(working[tail])) ||
                working[tail] == '.' || working[tail] == 'f')) {
            ++tail;
        }
        const std::string num = working.substr(numStart, tail - numStart);
        const std::size_t closeAt = skipSpaceFwd(tail);
        if ((num != "1.0" && num != "1.0f" && num != "1") ||
            closeAt >= working.size() || working[closeAt] != ')') {
            return false;
        }
        spanStart = wrapStart;
        spanEnd = closeAt + 1u;
        return true;
    };
    for (const auto& receiver : receivers) {
        if (receiver.helperControlExpr.empty() && receiver.slot >= 32u) continue;
        for (const char* call : {".sample_compare(", ".gather_compare("}) {
            const bool sampleCompare =
                std::strcmp(call, ".sample_compare(") == 0;
            const std::string needle = receiver.call + call;
            std::size_t pos = 0;
            while ((pos = working.find(needle, pos)) != std::string::npos) {
                if ((pos > 0 && isIdentifierChar(working[pos - 1])) ||
                    !insideFunction(receiver.scope, pos)) {
                    pos += needle.size();
                    continue;
                }
                const std::size_t argsStart = pos + needle.size();
                std::size_t cursor = argsStart;
                std::size_t depth = 1;
                std::size_t argStart = argsStart;
                std::vector<ArgumentSpan> args;
                while (cursor < working.size() && depth > 0) {
                    const char c = working[cursor];
                    if (c == '(') {
                        ++depth;
                    } else if (c == ')') {
                        --depth;
                        if (depth == 0) {
                            args.push_back({argStart, cursor});
                        }
                    } else if (c == ',' && depth == 1) {
                        args.push_back({argStart, cursor});
                        argStart = cursor + 1;
                    }
                    ++cursor;
                }
                if (depth != 0 || args.size() < 2 ||
                    args[1].end <= args[1].start) {
                    pos = argsStart;
                    continue;
                }
                // GL 4.6 section 8.23.1: a comparison against a fixed-point
                // depth format clamps the reference to [0, 1] (bit 4 of the
                // binding's flags), the reference of a texel-offset lookup
                // and of a rectangle lookup as every other. The reference is
                // wrapped where it stands, after the coordinate, or after the
                // layer of an array receiver, before the call's shape is
                // rewritten, so every shape below keeps it; the call is then
                // parsed again. A one-dimensional array call (a promoted
                // coordinate with a layer) keeps the reference as written;
                // the clamp is not measured on that family.
                {
                    const std::size_t refIndex = receiver.array ? 3u : 2u;
                    bool keepReference = false;
                    if (receiver.array && !receiver.cube) {
                        const std::string coord = trimmed(working.substr(
                            args[1].start, args[1].end - args[1].start));
                        keepReference = coord.rfind("float2(", 0) == 0 &&
                            (coord.find(", 0.5)") != std::string::npos ||
                             coord.find(", 0.5f)") != std::string::npos);
                    }
                    if (!keepReference && args.size() > refIndex &&
                        args[refIndex].end > args[refIndex].start) {
                        const std::string refExpr = trimmed(working.substr(
                            args[refIndex].start,
                            args[refIndex].end - args[refIndex].start));
                        if (!refExpr.empty() &&
                            refExpr.rfind("_appgl_cmpRef(", 0) != 0) {
                            const std::string refControl =
                                receiver.helperControlExpr.empty()
                                    ? (std::string(kControlName) + "[" +
                                       std::to_string(receiver.slot) + "]")
                                    : receiver.helperControlExpr;
                            const std::string wrappedRef =
                                " _appgl_cmpRef(" + refExpr + ", " +
                                refControl + ".flags)";
                            working.replace(
                                args[refIndex].start,
                                args[refIndex].end - args[refIndex].start,
                                wrappedRef);
                            continue;
                        }
                    }
                }
                const std::size_t coordStart = args[1].start;
                const std::size_t coordEnd = args[1].end;
                const std::string coordExpr =
                    working.substr(coordStart, coordEnd - coordStart);
                const std::string controlExpr =
                    receiver.helperControlExpr.empty()
                        ? (std::string(kControlName) + "[" +
                           std::to_string(receiver.slot) + "]")
                        : receiver.helperControlExpr;
                const std::string normalizedCoord = trimmed(coordExpr);
                const bool promotedOneDCoord =
                    normalizedCoord.rfind("float2(", 0) == 0 &&
                    (normalizedCoord.find(", 0.5)") != std::string::npos ||
                     normalizedCoord.find(", 0.5f)") != std::string::npos);
                std::string replacement;
                if (fragmentStage && !receiver.cube && promotedOneDCoord &&
                    args.size() >= 3u) {
                    const std::string& mipArgsExpr =
                        receiver.helperControlExpr.empty()
                            ? oneDMipGlobalArgs : oneDMipHelperArgs;
                    const std::string samplerExpr = trimmed(working.substr(
                        args[0].start, args[0].end - args[0].start));
                    const std::string compareExpr = trimmed(working.substr(
                        args[2].start, args[2].end - args[2].start));
                    // SPIRV-Cross lowers a projected 1D shadow call by
                    // dividing the promoted coordinate and the compare
                    // reference by q before the call. The helpers take those
                    // values as they come: they read the coordinate's first
                    // component and compute the level of detail from it, or
                    // from the gradients, which a projective gradient lookup
                    // supplies already projected (GLSL 4.60 section 8.9.2).
                    // So the projective forms take the same helpers as the
                    // others.
                    std::string helper;
                    bool recognized = false;
                    if (sampleCompare) {
                        if (args.size() == 3u) {
                            helper = "_appgl_cmpSample1DImplicit";
                            recognized = true;
                        } else if (args.size() >= 4u) {
                            const std::string option = trimmed(working.substr(
                                args[3].start,
                                args[3].end - args[3].start));
                            if (option.rfind("level(", 0) == 0) {
                                helper = "_appgl_cmpSample1DLevel";
                                recognized = args.size() <= 5u;
                            } else if (option.rfind("gradient2d(", 0) == 0) {
                                helper = "_appgl_cmpSample1DGradient";
                                recognized = args.size() <= 5u;
                            } else if (option.rfind("bias(", 0) == 0) {
                                helper = "_appgl_cmpSample1DBias";
                                recognized = args.size() <= 5u;
                            } else if (option.rfind("int2(", 0) == 0) {
                                helper = "_appgl_cmpSample1DImplicitOffset";
                                recognized = args.size() == 4u;
                            }
                        }
                    }
                    if (recognized) {
                        replacement = helper + "(" + receiver.call + ", " +
                            mipArgsExpr + ", " + samplerExpr + ", " +
                            coordExpr + ", " + compareExpr + ", " +
                            controlExpr;
                        for (std::size_t argIndex = 3u;
                             argIndex < args.size(); ++argIndex) {
                            replacement += ", " + trimmed(working.substr(
                                args[argIndex].start,
                                args[argIndex].end - args[argIndex].start));
                        }
                        replacement += ")";
                        std::size_t spanStart = pos;
                        std::size_t spanEnd = cursor;
                        if (absorbLuminanceWrapper(pos, cursor, spanStart, spanEnd)) {
                            replacement = "_appgl_cmpExpandMode(" + replacement + ", " +
                                controlExpr + ".flags)";
                        }
                        working.replace(spanStart, spanEnd - spanStart, replacement);
                        wrapped = true;
                        needs1DMips = true;
                        pos = spanStart + replacement.size();
                        continue;
                    }
                }
                if (!receiver.cube) {
                    // The texture's LOD bias joins every shape: the implicit
                    // one takes it as its bias option, and an explicit one --
                    // `level(...)` from textureLod and the *Lod shims,
                    // `gradient2d(...)` from textureGrad and the *GradARB
                    // shims, `bias(...)` from the biased forms -- gets it
                    // added to its option (withTextureLodBias above). Both
                    // take the coordinate flip and the GL_DEPTH_TEXTURE_MODE
                    // widening below; while only the implicit shape did, a
                    // shim's float4 wrapper around an explicit one baked a
                    // single mode for every texture.
                    std::string explicitOption;
                    if (sampleCompare && args.size() == 4u) {
                        const std::string option = trimmed(working.substr(
                            args[3].start,
                            args[3].end - args[3].start));
                        if (option.rfind("level(", 0) == 0 ||
                            option.rfind("gradient2d(", 0) == 0 ||
                            option.rfind("bias(", 0) == 0) {
                            explicitOption = option;
                        }
                    }
                    if (sampleCompare &&
                        (args.size() == 3u || !explicitOption.empty())) {
                        const std::string samplerExpr = trimmed(working.substr(
                            args[0].start,
                            args[0].end - args[0].start));
                        const std::string compareExpr = trimmed(working.substr(
                            args[2].start,
                            args[2].end - args[2].start));
                        // A rectangle texture is addressed in texels, so its
                        // coordinate is reflected by the level's height.
                        const std::string flippedCoord = receiver.rectangle
                            ? "_appgl_cmpFlipRectCoord(" + coordExpr + ", " +
                                  controlExpr + ".flags, float(" +
                                  receiver.name + ".get_height()))"
                            : "_appgl_cmpFlip2DCoord(" + coordExpr + ", " +
                                  controlExpr + ".flags)";
                        // Outside the fragment stage an implicit compare
                        // keeps no option: the bias option is a fragment
                        // stage's.
                        const std::string lodOption = !explicitOption.empty()
                            ? ", " + withTextureLodBias(
                                         explicitOption,
                                         controlExpr + ".lodBias")
                            : (fragmentStage
                                   ? ", bias(" + controlExpr + ".lodBias)"
                                   : std::string());
                        replacement = receiver.call + ".sample_compare(" +
                            samplerExpr + ", " + flippedCoord + ", " +
                            compareExpr + lodOption + ")";
                        // If this compare is immediately wrapped in float4(...)
                        // -- which is exactly what every legacy shadow shim emits
                        // -- absorb the wrapper so the widening honours
                        // GL_DEPTH_TEXTURE_MODE instead of the shim's hardcoded
                        // shape. Only an EXACT `float4(<call>)` is absorbed; any
                        // other surrounding expression is left alone.
                        std::size_t spanStart = pos;
                        std::size_t spanEnd = cursor;
                        {
                            // The legacy shims wrap the compare in one of TWO
                            // shapes, and both must be absorbed or the mode is
                            // only honoured for half the families:
                            //   float4(<call>)                 -> INTENSITY-baked
                            //     (shadow2DRect, shadow2DRectProj)
                            //   float4(float3(<call>), 1.0)    -> LUMINANCE-baked
                            //     (shadow1D, shadow2D)
                            // Only these EXACT forms are absorbed; any other
                            // surrounding expression is left untouched, so a
                            // shader consuming the value in arithmetic is safe.
                            auto skipSpaceBack = [&](std::size_t i) {
                                while (i > 0u &&
                                       std::isspace(static_cast<unsigned char>(
                                           working[i - 1u]))) { --i; }
                                return i;
                            };
                            auto skipSpaceFwd = [&](std::size_t i) {
                                while (i < working.size() &&
                                       std::isspace(static_cast<unsigned char>(
                                           working[i]))) { ++i; }
                                return i;
                            };
                            auto startsWithBack = [&](std::size_t i,
                                                      const std::string& lit) {
                                return i >= lit.size() &&
                                       working.compare(i - lit.size(),
                                                       lit.size(), lit) == 0;
                            };
                            const std::size_t before = skipSpaceBack(pos);
                            const std::size_t after = skipSpaceFwd(cursor);
                            bool absorbed = false;

                            // LUMINANCE shape, checked first: its prefix ends in
                            // "float3(" so a bare "float4(" test would not match
                            // it, but checking the wider form first keeps the two
                            // cases independent of each other.
                            const std::string kLum = "float4(float3(";
                            if (startsWithBack(before, kLum) &&
                                after < working.size() && working[after] == ')') {
                                std::size_t tail = skipSpaceFwd(after + 1u);
                                if (tail < working.size() && working[tail] == ',') {
                                    tail = skipSpaceFwd(tail + 1u);
                                    const std::size_t numStart = tail;
                                    while (tail < working.size() &&
                                           (std::isdigit(static_cast<unsigned char>(
                                                working[tail])) ||
                                            working[tail] == '.' ||
                                            working[tail] == 'f')) { ++tail; }
                                    const std::string num =
                                        working.substr(numStart, tail - numStart);
                                    const std::size_t closeAt = skipSpaceFwd(tail);
                                    if ((num == "1.0" || num == "1.0f" ||
                                         num == "1") &&
                                        closeAt < working.size() &&
                                        working[closeAt] == ')') {
                                        spanStart = before - kLum.size();
                                        spanEnd = closeAt + 1u;
                                        absorbed = true;
                                    }
                                }
                            }
                            // A bare float4(<call>) is also a core
                            // vec4(texture(...)) of a shadow sampler, whose
                            // value is (r, r, r, r): outside the fragment
                            // stage only the LUMINANCE shape is absorbed.
                            if (!absorbed && fragmentStage) {
                                const std::string kWrap = "float4(";
                                if (startsWithBack(before, kWrap) &&
                                    after < working.size() &&
                                    working[after] == ')') {
                                    spanStart = before - kWrap.size();
                                    spanEnd = after + 1u;
                                    absorbed = true;
                                }
                            }
                            if (absorbed) {
                                replacement = "_appgl_cmpExpandMode(" +
                                    replacement + ", " + controlExpr +
                                    ".flags)";
                            }
                        }
                        pos = spanStart;
                        working.replace(spanStart, spanEnd - spanStart,
                                        replacement);
                        wrapped = true;
                        pos += replacement.size();
                        continue;
                    }
                    // Array compares put the layer between the coordinate and the
                    // reference: SPIRV-Cross emits it as `uint(...)` at args[2], the
                    // reference follows at args[3] and an explicit LOD option at args[4].
                    // The call shape decides, not the receiver record: receivers are
                    // matched by bare name, and a same-named parameter of another
                    // function may have a different texture type. The call keeps its
                    // shape and coordinate flip; only the shim's LUMINANCE wrapper is
                    // absorbed so the mode is honoured.
                    if (sampleCompare && (args.size() == 4u || args.size() == 5u) &&
                        trimmed(working.substr(args[2].start,
                                               args[2].end - args[2].start))
                                .rfind("uint(", 0) == 0) {
                        bool optionOk = args.size() == 4u;
                        if (!optionOk) {
                            const std::string option = trimmed(working.substr(
                                args[4].start, args[4].end - args[4].start));
                            optionOk = option.rfind("level(", 0) == 0 ||
                                option.rfind("gradient2d(", 0) == 0 ||
                                option.rfind("bias(", 0) == 0;
                        }
                        std::size_t spanStart = pos;
                        std::size_t spanEnd = cursor;
                        if (optionOk &&
                            absorbLuminanceWrapper(pos, cursor, spanStart, spanEnd)) {
                            std::string call = receiver.call + ".sample_compare(";
                            for (std::size_t argIndex = 0u; argIndex < args.size();
                                 ++argIndex) {
                                if (argIndex != 0u) call += ", ";
                                if (argIndex == 1u) {
                                    call += "_appgl_cmpFlip2DCoord(" +
                                        trimmed(coordExpr) + ", " + controlExpr +
                                        ".flags)";
                                } else {
                                    call += trimmed(working.substr(
                                        args[argIndex].start,
                                        args[argIndex].end - args[argIndex].start));
                                }
                            }
                            call += ")";
                            replacement = "_appgl_cmpExpandMode(" + call + ", " +
                                controlExpr + ".flags)";
                            working.replace(spanStart, spanEnd - spanStart, replacement);
                            wrapped = true;
                            pos = spanStart + replacement.size();
                            continue;
                        }
                    }
                    // GL 4.6 core section 8.14.2 and GLSL 4.60 section 8.9.4:
                    // a gather returns the comparisons of its footprint's
                    // texels (i0, j1), (i1, j1), (i1, j0) and (i0, j0), with
                    // j0 = floor(v - 1/2) after a texel offset is added to v.
                    // Under bit 0 the level's rows are stored in the reverse
                    // order, so the gather reads the reflected rows: its
                    // coordinate is placed between the reflected rows j1 and
                    // j0, which selects the same two rows wherever v lies in
                    // its texel, the y of its texel offset is reflected, and
                    // its four results return in the letter's order. An
                    // array gather keeps its layer before the reference, and
                    // the call keeps its texture expression as it stands.
                    if (!sampleCompare) {
                        const bool layered = args.size() >= 4u &&
                            trimmed(working.substr(
                                args[2].start, args[2].end - args[2].start))
                                .rfind("uint(", 0) == 0;
                        const std::size_t refAt = receiver.array ? 3u : 2u;
                        if (layered == receiver.array &&
                            (args.size() == refAt + 1u ||
                             args.size() == refAt + 2u)) {
                            const auto argText = [&](std::size_t argIndex) {
                                return trimmed(working.substr(
                                    args[argIndex].start,
                                    args[argIndex].end - args[argIndex].start));
                            };
                            std::string gatherCall =
                                working.substr(pos, argsStart - pos) +
                                argText(0) + ", _appgl_cmpFlipGatherCoord(" +
                                trimmed(coordExpr) + ", " + controlExpr +
                                ".flags, float(" + receiver.name +
                                ".get_height()))";
                            for (std::size_t argIndex = 2u; argIndex <= refAt;
                                 ++argIndex) {
                                gatherCall += ", " + argText(argIndex);
                            }
                            if (args.size() == refAt + 2u) {
                                gatherCall += ", _appgl_cmpFlip2DOffset(" +
                                    argText(refAt + 1u) + ", " + controlExpr +
                                    ".flags)";
                            }
                            gatherCall += ")";
                            const std::string gather =
                                "_appgl_cmpGatherOrder(" + gatherCall + ", " +
                                controlExpr + ".flags)";
                            working.replace(pos, cursor - pos, gather);
                            wrapped = true;
                            needsGatherHelpers = true;
                            pos += gather.size();
                            continue;
                        }
                    }
                    // A rectangle compare is reflected in texels, by the
                    // level's height; a gather keeps the normalized form.
                    replacement = sampleCompare && receiver.rectangle
                        ? " _appgl_cmpFlipRectCoord(" + coordExpr + ", " +
                              controlExpr + ".flags, float(" + receiver.name +
                              ".get_height()))"
                        : " _appgl_cmpFlip2DCoord(" + coordExpr + ", " +
                              controlExpr + ".flags)";
                } else {
                    std::string helper =
                        "_appgl_cmpClampCubeImplicitCoord";
                    std::string option;
                    const std::size_t optionIndex = receiver.cubeArray ? 4u : 3u;
                    if (sampleCompare && args.size() > optionIndex) {
                        option = trimmed(working.substr(
                            args[optionIndex].start,
                            args[optionIndex].end - args[optionIndex].start));
                        if (option.rfind("bias(", 0) == 0) {
                            helper = "_appgl_cmpClampCubeBiasCoord";
                        } else if (option.rfind("gradientcube(", 0) == 0) {
                            helper = "_appgl_cmpClampCubeGradientCoord";
                        } else if (option.rfind("level(", 0) == 0) {
                            helper = "_appgl_cmpClampCubeLevelCoord";
                        } else {
                            option.clear();
                        }
                    }
                    // Outside the fragment stage only a compare with a level
                    // or gradients takes the face clamp: the helpers of the
                    // other forms estimate the level from derivatives.
                    if (!fragmentStage &&
                        (!sampleCompare ||
                         (option.rfind("level(", 0) != 0 &&
                          option.rfind("gradientcube(", 0) != 0))) {
                        pos = cursor;
                        continue;
                    }
                    // An implicit or biased compare is replaced whole: its
                    // level of detail comes from the unclamped direction
                    // while the face clamp moves the coordinate
                    // (_appgl_cmpSampleCube). The call keeps its texture,
                    // sampler, coordinate, layer and reference; the bias
                    // option and the texture's LOD bias become one sum. A
                    // gradient or level option, a gather and any other shape
                    // take the coordinate helper below.
                    std::string optionBias;
                    if (sampleCompare && option.rfind("bias(", 0) == 0 &&
                        args.size() == optionIndex + 1u) {
                        const std::size_t biasOpen = option.find('(');
                        std::size_t biasClose = 0;
                        if (findMatchingParen(option, biasOpen, biasClose) &&
                            biasClose + 1u == option.size()) {
                            optionBias = trimmed(option.substr(
                                biasOpen + 1u, biasClose - biasOpen - 1u));
                        }
                    }
                    if (sampleCompare &&
                        (args.size() == optionIndex || !optionBias.empty())) {
                        std::string wholeCall =
                            "_appgl_cmpSampleCube(" + receiver.call;
                        for (std::size_t argIndex = 0;
                             argIndex < optionIndex; ++argIndex) {
                            wholeCall += ", " + trimmed(working.substr(
                                args[argIndex].start,
                                args[argIndex].end - args[argIndex].start));
                        }
                        wholeCall += ", " +
                            (optionBias.empty()
                                 ? controlExpr + ".lodBias"
                                 : "(" + optionBias + ") + " + controlExpr +
                                       ".lodBias") +
                            ", " + controlExpr + ")";
                        working.replace(pos, cursor - pos, wholeCall);
                        wrapped = true;
                        pos += wholeCall.size();
                        continue;
                    }
                    replacement = " " + helper + "(" + receiver.call +
                        ", " + coordExpr;
                    if (!option.empty()) {
                        replacement += ", " + option;
                    }
                    replacement += ", " + controlExpr + ")";
                    // The texture's LOD bias (the bound sampler object's when
                    // there is one) is added to the level of detail of every
                    // lookup (GL 4.6 section 8.14.1). The face-clamp helper
                    // adds it to the level it estimates from the original
                    // option; the compare takes it here, in the text after the
                    // coordinate, before the coordinate is replaced: an
                    // implicit compare gains a bias option, a bias option adds
                    // it, and both explicit derivatives are scaled by two to
                    // its power, which raises the level computed from them by
                    // the bias. An explicit level option is left as it is.
                    if (sampleCompare) {
                        const std::string lodBias = controlExpr + ".lodBias";
                        const std::size_t optionOpen = option.find('(');
                        std::size_t optionClose = 0;
                        const bool optionWhole =
                            optionOpen != std::string::npos &&
                            findMatchingParen(option, optionOpen, optionClose) &&
                            optionClose + 1u == option.size();
                        const std::string optionInner = optionWhole
                            ? option.substr(optionOpen + 1u,
                                            optionClose - optionOpen - 1u)
                            : std::string();
                        if (args.size() == optionIndex) {
                            working.insert(args.back().end,
                                           ", bias(" + lodBias + ")");
                        } else if (optionWhole &&
                                   option.rfind("bias(", 0) == 0) {
                            working.replace(
                                args[optionIndex].start,
                                args[optionIndex].end - args[optionIndex].start,
                                " bias((" + optionInner + ") + " + lodBias + ")");
                        } else if (optionWhole &&
                                   option.rfind("gradientcube(", 0) == 0) {
                            std::size_t comma = std::string::npos;
                            std::size_t commas = 0;
                            int nesting = 0;
                            for (std::size_t i = 0; i < optionInner.size(); ++i) {
                                const char c = optionInner[i];
                                if (c == '(' || c == '[') {
                                    ++nesting;
                                } else if (c == ')' || c == ']') {
                                    --nesting;
                                } else if (c == ',' && nesting == 0) {
                                    comma = i;
                                    ++commas;
                                }
                            }
                            if (commas == 1u) {
                                const std::string scale =
                                    " * exp2(" + lodBias + ")";
                                working.replace(
                                    args[optionIndex].start,
                                    args[optionIndex].end - args[optionIndex].start,
                                    " gradientcube((" +
                                        trimmed(optionInner.substr(0, comma)) +
                                        ")" + scale + ", (" +
                                        trimmed(optionInner.substr(comma + 1u)) +
                                        ")" + scale + ")");
                            }
                        }
                    }
                }
                working.replace(coordStart, coordEnd - coordStart, replacement);
                wrapped = true;
                pos = coordStart + replacement.size();
            }
        }
    }
    // The comparison gathers that SPIRV-Cross calls through a function of its
    // own, which takes the texture as its first argument: a rectangle
    // texture's, spvGatherRectCompare(texture, coordinate, reference[,
    // offset]) and spvGatherRectCompareConstOffsets(texture, offsets,
    // coordinate, reference), and one with an array of offsets,
    // spvGatherCompareConstOffsets(texture, sampler, offsets, coordinate[,
    // layer], reference). Each takes the control the gathers above take: the
    // reference clamped, and under bit 0 the reflected footprint, read in the
    // letter's order. A rectangle coordinate is in texels, and a rectangle
    // gather goes through the control's own helpers (_appgl_cmpGatherRect,
    // _appgl_cmpGatherRectOffsets), which compare by the binding's function
    // with one sampler and clamp the reference themselves. With an
    // array of offsets each result is texel (i0, j0) of the footprint at its
    // own offset (GLSL 4.60 section 8.9.4); of a reflected footprint that
    // texel is the gather's first component (_appgl_cmpGatherOffsets). The
    // texture argument is the receiver as SPIRV-Cross passes it: its name, or
    // spvDepthCast(<name>) where the texture keeps its plain type. A call of
    // another shape is left as it is.
    {
        const auto splitHelperArgs = [&](const std::string& text) {
            std::vector<std::string> parts;
            int nesting = 0;
            std::size_t begin = 0;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (c == '(' || c == '[' || c == '{') {
                    ++nesting;
                } else if ((c == ')' || c == ']' || c == '}') && nesting > 0) {
                    --nesting;
                } else if (c == ',' && nesting == 0) {
                    parts.push_back(trimmed(text.substr(begin, i - begin)));
                    begin = i + 1;
                }
            }
            parts.push_back(trimmed(text.substr(begin)));
            return parts;
        };
        enum class HelperGather { Rect, RectOffsets, Offsets };
        struct HelperGatherForm {
            const char* name;
            HelperGather kind;
        };
        for (const auto& receiver : receivers) {
            if (receiver.cube ||
                (receiver.helperControlExpr.empty() && receiver.slot >= 32u)) {
                continue;
            }
            const std::string controlExpr =
                receiver.helperControlExpr.empty()
                    ? (std::string(kControlName) + "[" +
                       std::to_string(receiver.slot) + "]")
                    : receiver.helperControlExpr;
            const std::string flags = controlExpr + ".flags";
            for (const HelperGatherForm form : {
                     HelperGatherForm{"spvGatherRectCompare(", HelperGather::Rect},
                     HelperGatherForm{"spvGatherRectCompareConstOffsets(",
                                      HelperGather::RectOffsets},
                     HelperGatherForm{"spvGatherCompareConstOffsets(",
                                      HelperGather::Offsets},
                 }) {
                const std::string needle = form.name;
                std::size_t pos = 0;
                while ((pos = working.find(needle, pos)) != std::string::npos) {
                    const std::size_t open = pos + needle.size() - 1u;
                    std::size_t close = 0;
                    if ((pos > 0 && isIdentifierChar(working[pos - 1])) ||
                        !insideFunction(receiver.scope, pos) ||
                        !findMatchingParen(working, open, close)) {
                        pos += needle.size();
                        continue;
                    }
                    const std::vector<std::string> args = splitHelperArgs(
                        working.substr(open + 1, close - open - 1));
                    const bool layered = form.kind == HelperGather::Offsets &&
                        args.size() == 6u && args[4].rfind("uint(", 0) == 0;
                    std::size_t refAt = 0;
                    bool shaped = args[0] == receiver.name ||
                        args[0] == "spvDepthCast(" + receiver.name + ")";
                    switch (form.kind) {
                        case HelperGather::Rect:
                            refAt = 2u;
                            shaped = shaped && (args.size() == 3u || args.size() == 4u);
                            break;
                        case HelperGather::RectOffsets:
                            refAt = 3u;
                            shaped = shaped && args.size() == 4u;
                            break;
                        case HelperGather::Offsets:
                            refAt = layered ? 5u : 4u;
                            shaped = shaped && layered == receiver.array &&
                                args.size() == refAt + 1u;
                            break;
                    }
                    if (!shaped) {
                        pos += needle.size();
                        continue;
                    }
                    std::vector<std::string> callArgs = args;
                    if (form.kind == HelperGather::Offsets &&
                        callArgs[refAt].rfind("_appgl_cmpRef(", 0) != 0) {
                        callArgs[refAt] =
                            "_appgl_cmpRef(" + callArgs[refAt] + ", " + flags + ")";
                    }
                    std::string replacement;
                    if (form.kind == HelperGather::Rect) {
                        callArgs[1] = "_appgl_cmpFlipRectGatherCoord(" +
                            callArgs[1] + ", " + flags + ", float(" +
                            receiver.name + ".get_height()))";
                        if (callArgs.size() == 4u) {
                            callArgs[3] = "_appgl_cmpFlip2DOffset(" +
                                callArgs[3] + ", " + flags + ")";
                        } else {
                            callArgs.push_back("int2(0)");
                        }
                        callArgs.push_back(flags);
                        replacement = "_appgl_cmpGatherRect(";
                    } else {
                        replacement = form.kind == HelperGather::RectOffsets
                            ? "_appgl_cmpGatherRectOffsets("
                            : "_appgl_cmpGatherOffsets(";
                        callArgs.push_back(flags);
                    }
                    for (std::size_t argIndex = 0; argIndex < callArgs.size();
                         ++argIndex) {
                        replacement += (argIndex == 0 ? "" : ", ") +
                            callArgs[argIndex];
                    }
                    replacement += ")";
                    if (form.kind == HelperGather::Rect) {
                        replacement = "_appgl_cmpGatherOrder(" + replacement +
                            ", " + flags + ")";
                    }
                    working.replace(pos, close + 1 - pos, replacement);
                    wrapped = true;
                    needsGatherHelpers = true;
                    pos += replacement.size();
                }
            }
        }
    }
    if (!wrapped) {
        return false;
    }

    // Inject the compare-control parameter into main0(...). Slot selection
    // follows the _appgl_ClipControlYSign preferred-slot pattern: take
    // the first fragment-stage buffer index not already present in the
    // generated MSL; the frame graph reads the actual slot back from
    // the "[[buffer(N)]]" needle (depthCompareControlBufferSlot).
    // GLSL helper functions that perform the lookup are emitted by
    // SPIRV-Cross as standalone MSL functions with the texture/sampler
    // threaded through their parameter lists (the Warzone
    // shadow_mapping.glsl shape). The control buffer must be
    // threaded the same way or the wrapped call sites inside helpers
    // reference an out-of-scope identifier — which fails compilation,
    // and an uncached compile failure re-runs per draw (the e2a876d
    // live regression). Mirror SPIRV-Cross: every non-main0 function
    // whose parameter list contains a depth receiver gets one control
    // reference. Calls from main0 select the entry for their actual texture
    // argument; nested helpers forward their own reference.
    {
        for (std::size_t helperIndex = 0;
             helperIndex < helperNames.size(); ++helperIndex) {
            const std::string& name = helperNames[helperIndex];
            const std::string needle = name + "(";
            std::size_t pos = 0;
            while ((pos = working.find(needle, pos)) != std::string::npos) {
                // Reject partial identifier matches (e.g. xNAME().
                if (pos > 0 &&
                    (std::isalnum(static_cast<unsigned char>(working[pos - 1])) ||
                     working[pos - 1] == '_')) {
                    pos += needle.size();
                    continue;
                }
                std::size_t depth = 1;
                std::size_t cursor = pos + needle.size();
                while (cursor < working.size() && depth > 0) {
                    if (working[cursor] == '(') ++depth;
                    else if (working[cursor] == ')') --depth;
                    ++cursor;
                }
                if (depth != 0) {
                    return abandonRewrite("call-paren-imbalance");
                }
                const std::size_t closeParen = cursor - 1;
                std::size_t after = cursor;
                while (after < working.size() &&
                       std::isspace(static_cast<unsigned char>(working[after]))) {
                    ++after;
                }
                const bool isDefinition =
                    after < working.size() && working[after] == '{';
                std::string insertion;
                if (isDefinition) {
                    if (needs1DMips) {
                        insertion = oneDMipHelperParams;
                    }
                    insertion += ", constant _appgl_CmpControl& " +
                        std::string(kHelperControlName);
                } else {
                    const std::string callArgs = working.substr(
                        pos + needle.size(),
                        closeParen - (pos + needle.size()));
                    // The texture a call passes on is a receiver of the
                    // function the call stands in: an entry-point texture in
                    // main0, the helper's own depth parameter in a helper.
                    std::string callerScope;
                    if (insideFunction("main0", pos)) {
                        callerScope = "main0";
                    } else {
                        for (const std::string& helper : helperNames) {
                            if (insideFunction(helper, pos)) {
                                callerScope = helper;
                                break;
                            }
                        }
                    }
                    std::string controlArg;
                    std::string mipArrayArg;
                    for (const auto& receiver : receivers) {
                        if (!callerScope.empty() &&
                            receiver.scope != callerScope) {
                            continue;
                        }
                        std::size_t argPos = 0;
                        while ((argPos = callArgs.find(receiver.name, argPos)) !=
                               std::string::npos) {
                            const bool leftBoundary = argPos == 0 ||
                                (!std::isalnum(static_cast<unsigned char>(
                                     callArgs[argPos - 1])) &&
                                 callArgs[argPos - 1] != '_');
                            const std::size_t argEnd =
                                argPos + receiver.name.size();
                            const bool rightBoundary = argEnd == callArgs.size() ||
                                (!std::isalnum(static_cast<unsigned char>(
                                     callArgs[argEnd])) &&
                                 callArgs[argEnd] != '_');
                            if (leftBoundary && rightBoundary) {
                                if (receiver.helperControlExpr.empty()) {
                                    controlArg = std::string(kControlName) +
                                        "[" + std::to_string(receiver.slot) +
                                        "]";
                                    mipArrayArg = oneDMipGlobalArgs;
                                } else {
                                    controlArg = kHelperControlName;
                                    mipArrayArg = oneDMipHelperArgs;
                                }
                                break;
                            }
                            argPos = argEnd;
                        }
                        if (!controlArg.empty()) break;
                    }
                    if (controlArg.empty()) {
                        return abandonRewrite("helper-control-argument");
                    }
                    if (needs1DMips) {
                        insertion = ", " + mipArrayArg;
                    }
                    insertion += ", " + controlArg;
                }
                working.insert(closeParen, insertion);
                pos = closeParen + insertion.size() + 1;
            }
        }
    }

    // Array compares, and 2D compares with a texel offset, take the
    // texture's level-of-detail bias, and the texel offset of a 2D,
    // rectangle or array compare follows a reflected coordinate. GL 4.6 core
    // section 8.14.1 adds the TEXTURE_LOD_BIAS of the texture, or of the
    // sampler object bound with it, to the level of detail of every lookup
    // (equation 8.8), and the Metal sampler's own bias is not relied on: an
    // implicit array compare, or an implicit 2D compare with a texel offset,
    // gains it as a bias option, an explicit level or bias gets it added,
    // and both gradients are scaled by two to its power, which adds it to the
    // logarithm of the scale factor. The 2D shapes without an offset take it
    // above. On a rectangle texture, which has a single level, the bias
    // leaves the lookup as it was. The offset is added once the coordinate is
    // scaled to texels (equation 8.10), so when the wrap reflects the
    // coordinate in y, the offset's y is reflected with it, as the colour
    // lookups do; the wrap of a rectangle compare takes the level's height.
    // An array compare is recognised by its shape after the coordinate wrap
    // above: the wrapped coordinate, then the layer that SPIRV-Cross emits as
    // uint(...); a 2D or rectangle compare has its reference there. The
    // control record is read back from the wrap, so a call inside a helper
    // function keeps the helper's control parameter. A call with an option
    // of another kind, or one that already carries the bias, is left as it
    // is.
    {
        const auto splitCompareArgs = [&](const std::string& text) {
            std::vector<std::string> parts;
            int depth = 0;
            std::size_t begin = 0;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char c = text[i];
                if (c == '(' || c == '[') {
                    ++depth;
                } else if ((c == ')' || c == ']') && depth > 0) {
                    --depth;
                } else if (c == ',' && depth == 0) {
                    parts.push_back(trimmed(text.substr(begin, i - begin)));
                    begin = i + 1;
                }
            }
            parts.push_back(trimmed(text.substr(begin)));
            return parts;
        };
        // The arguments of a call `name(...)` that spans the whole text.
        const auto wholeCallArgs = [&](const std::string& text,
                                       const std::string& name) {
            std::vector<std::string> parts;
            std::size_t close = 0;
            if (text.size() > name.size() &&
                text.compare(0, name.size(), name) == 0 &&
                text[name.size()] == '(' &&
                findMatchingParen(text, name.size(), close) &&
                close + 1 == text.size()) {
                parts = splitCompareArgs(
                    text.substr(name.size() + 1, close - name.size() - 1));
            }
            return parts;
        };
        const auto withLodBias = [&](const std::string& option,
                                     const std::string& lodBias) {
            std::vector<std::string> parts = wholeCallArgs(option, "level");
            if (parts.size() == 1u && !parts[0].empty()) {
                return "level(max(0.0, (" + parts[0] + ") + " + lodBias +
                    "))";
            }
            parts = wholeCallArgs(option, "bias");
            if (parts.size() == 1u && !parts[0].empty()) {
                return "bias((" + parts[0] + ") + " + lodBias + ")";
            }
            parts = wholeCallArgs(option, "gradient2d");
            if (parts.size() == 2u && !parts[0].empty() &&
                !parts[1].empty()) {
                const std::string scale = "exp2(" + lodBias + ")";
                return "gradient2d((" + parts[0] + ") * " + scale + ", (" +
                    parts[1] + ") * " + scale + ")";
            }
            return std::string();
        };
        static constexpr const char kCompareCall[] = ".sample_compare(";
        static constexpr const char kFlagsSuffix[] = ".flags";
        const std::size_t flagsLength = sizeof(kFlagsSuffix) - 1u;
        std::size_t pos = 0;
        while ((pos = working.find(kCompareCall, pos)) != std::string::npos) {
            const std::size_t open = pos + sizeof(kCompareCall) - 2u;
            std::size_t close = 0;
            if (!findMatchingParen(working, open, close)) {
                break;
            }
            const std::vector<std::string> args = splitCompareArgs(
                working.substr(open + 1, close - open - 1));
            pos = close + 1;
            if (args.size() < 4u) {
                continue;
            }
            const bool arrayCompare = args[2].rfind("uint(", 0) == 0;
            // A 2D or array compare's coordinate is wrapped in
            // _appgl_cmpFlip2DCoord(c, flags), a rectangle compare's in
            // _appgl_cmpFlipRectCoord(c, flags, height).
            std::vector<std::string> flip =
                wholeCallArgs(args[1], "_appgl_cmpFlip2DCoord");
            if (flip.size() != 2u) {
                flip = wholeCallArgs(args[1], "_appgl_cmpFlipRectCoord");
                if (flip.size() != 3u) {
                    continue;
                }
            }
            if (flip[1].size() <= flagsLength ||
                flip[1].compare(flip[1].size() - flagsLength, flagsLength,
                                kFlagsSuffix) != 0) {
                continue;
            }
            const std::string control =
                flip[1].substr(0, flip[1].size() - flagsLength);
            const std::string lodBias = control + ".lodBias";
            // After the reference: at most one level-of-detail option, then
            // at most one texel offset.
            const std::size_t referenceIndex = arrayCompare ? 3u : 2u;
            std::size_t next = referenceIndex + 1u;
            std::string option;
            if (next < args.size() && args[next].rfind("int2(", 0) != 0) {
                if (args[next].find(lodBias) != std::string::npos) {
                    continue;
                }
                option = withLodBias(args[next], lodBias);
                if (option.empty()) {
                    continue;
                }
                ++next;
            }
            std::string offset;
            if (next < args.size() && args[next].rfind("int2(", 0) == 0) {
                offset = "_appgl_cmpFlip2DOffset(" + args[next] + ", " +
                    control + ".flags)";
                ++next;
            }
            if (next != args.size() || (!arrayCompare && offset.empty())) {
                continue;
            }
            // An implicit compare outside the fragment stage takes no bias
            // option (see above) and keeps its form.
            if (option.empty() && !fragmentStage) {
                continue;
            }
            std::vector<std::string> rewrittenArgs(
                args.begin(),
                args.begin() + static_cast<std::ptrdiff_t>(referenceIndex + 1u));
            rewrittenArgs.push_back(
                option.empty() ? "bias(" + lodBias + ")" : option);
            if (!offset.empty()) {
                rewrittenArgs.push_back(offset);
            }
            std::string rewritten;
            for (const std::string& argument : rewrittenArgs) {
                rewritten += (rewritten.empty() ? "" : ", ") + argument;
            }
            working.replace(open + 1, close - open - 1, rewritten);
            pos = open + 1 + rewritten.size() + 1;
        }
    }

    if (!findMain0ParameterEnd(working, paramEnd)) {
        return abandonRewrite("main0-signature");
    }
    std::uint32_t chosenControlSlot = 0;
    std::uint32_t chosenMipSlot = 0;
    bool haveControlSlot = false;
    for (const std::uint32_t candidate : {29u, 28u, 27u, 26u, 20u, 19u, 18u, 17u}) {
        const std::string attr = "[[buffer(" + std::to_string(candidate) + ")]]";
        if (working.find(attr) == std::string::npos) {
            chosenControlSlot = candidate;
            haveControlSlot = true;
            break;
        }
    }
    bool haveMipSlot = !needs1DMips;
    if (needs1DMips) {
        for (const std::uint32_t candidate :
             {2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u,
              14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u,
              24u, 25u, 26u, 27u, 28u, 29u, 30u}) {
            const std::string attr =
                "[[texture(" + std::to_string(candidate) + ")]]";
            if (working.find(attr) == std::string::npos) {
                chosenMipSlot = candidate;
                haveMipSlot = true;
                break;
            }
        }
    }
    if (!haveControlSlot || !haveMipSlot) {
        return abandonRewrite("no-free-buffer-slot");
    }
    std::string param;
    if (needs1DMips) {
        param = ", texture2d<float> " +
            std::string(kOneDMipName) + " [[texture(" +
            std::to_string(chosenMipSlot) + ")]]";
    }
    param += ", constant _appgl_CmpControl* " +
        std::string(kControlName) + " [[buffer(" +
        std::to_string(chosenControlSlot) + ")]]";
    working.insert(paramEnd, param);

    // Inject the coordinate helper ABOVE every function that may call
    // it — immediately after `using namespace metal;` (helpers precede
    // the fragment entry point in SPIRV-Cross emission, so anchoring on
    // "fragment " placed it too late for helper-body call sites).
    static constexpr const char* kHelper = R"APPGL(
// GL_DEPTH_TEXTURE_MODE expansion for the COMPARE path. The scalar that
// sample_compare returns is widened to a vec4 by whichever GLSL shim wrapped
// the legacy builtin, and those shims hardcode a mode: shadow1D/shadow2D bake
// LUMINANCE, shadow2DRect/shadow2DRectProj bake INTENSITY. The real mode is a
// per-texture GL parameter that can change between draws sharing one program,
// so it arrives in flags bits 11-12 and the widening is done here instead.
static inline float4 _appgl_cmpExpandMode(float v, uint flags)
{
    switch ((flags >> 11u) & 3u) {
        case 1u:  return float4(v, v, v, v);          // INTENSITY
        case 2u:  return float4(0.0, 0.0, 0.0, v);    // ALPHA
        case 3u:  return float4(v, 0.0, 0.0, 1.0);    // RED
        default:  return float4(v, v, v, 1.0);        // LUMINANCE
    }
}

// GL 4.6 section 8.23.1: the reference value of a comparison against a
// fixed-point depth texture is clamped to [0, 1] (flags bit 4, set per
// texture); a floating-point depth texture compares it as given.
static inline float _appgl_cmpRef(float ref, uint flags)
{
    return (flags & 16u) != 0u ? saturate(ref) : ref;
}

struct _appgl_CmpControl
{
    uint flags;
    uint mipFilter;
    float lodBias;
    float minLod;
    float maxLod;
    uint oneDSampleState;
    uint oneDMipCount;
    float borderDepth;
};

static inline float _appgl_cmp1DCompare(
    float depth, float ref, uint compareFunc)
{
    return float(compareFunc == 7u) +
           float(compareFunc == 1u) * float(ref < depth) +
           float(compareFunc == 2u) * float(ref == depth) +
           float(compareFunc == 3u) * float(ref <= depth) +
           float(compareFunc == 4u) * float(ref > depth) +
           float(compareFunc == 5u) * float(ref != depth) +
           float(compareFunc == 6u) * float(ref >= depth);
}

static inline float2 _appgl_cmpFlip2DCoord(float2 c, uint flags)
{
    return (flags & 1u) != 0u ? float2(c.x, 1.0f - c.y) : c;
}

// The texel offset of a compare whose coordinate _appgl_cmpFlip2DCoord or
// _appgl_cmpFlipRectCoord reflects in y (flags bit 0) is reflected with it.
static inline int2 _appgl_cmpFlip2DOffset(int2 offset, uint flags)
{
    return (flags & 1u) != 0u ? int2(offset.x, -offset.y) : offset;
}

// A rectangle texture is addressed in texels (GL 4.6 core section 8.14.1,
// equation 8.10), so the reflection of a rectangle compare's coordinate in y
// is the level's height h minus y, as the colour lookups of a rectangle
// texture reflect theirs (flags bit 0, as above).
static inline float2 _appgl_cmpFlipRectCoord(float2 c, uint flags, float h)
{
    return (flags & 1u) != 0u ? float2(c.x, h - c.y) : c;
}

static inline float _appgl_cmp1DRawLod(depth2d<float> tex, float2 c)
{
    float rho = max(abs(dfdx(c.x)), abs(dfdy(c.x))) *
        max(float(tex.get_width()), 1.0f);
    return log2(max(rho, 1.0e-20f));
}

static inline float _appgl_cmp1DGradientLod(depth2d<float> tex,
                                             gradient2d gradients)
{
    float rho = max(abs(gradients.dPdx.x), abs(gradients.dPdy.x)) *
        max(float(tex.get_width()), 1.0f);
    return log2(max(rho, 1.0e-20f));
}

static inline uint2 _appgl_cmp1DLevels(
    float lod, constant _appgl_CmpControl& control, thread float& blend)
{
    uint mipCount = max(control.oneDMipCount, 1u);
    float maxMip = float(mipCount - 1u);
    float minLod = clamp(control.minLod, 0.0f, maxMip);
    float maxLod = clamp(max(control.maxLod, minLod), minLod, maxMip);
    float clampedLod = control.mipFilter == 0u
        ? 0.0f : clamp(lod, minLod, maxLod);
    if (control.mipFilter == 2u) {
        float low = floor(clampedLod);
        float high = min(low + 1.0f, maxMip);
        blend = clampedLod - low;
        return uint2(uint(low), uint(high));
    }
    blend = 0.0f;
    uint level = uint(clamp(rint(clampedLod), 0.0f, maxMip));
    return uint2(level);
}

static inline uint _appgl_cmp1DMipIndex(
    uint level, constant _appgl_CmpControl& control)
{
    return level;
}

static inline float _appgl_cmp1DSampleAt(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, bool linear,
    constant _appgl_CmpControl& control);

static inline float _appgl_cmp1DSampleAtOffset(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, bool linear,
    constant _appgl_CmpControl& control, int2 offset);

static inline float4 _appgl_cmp1DGatherAt(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, constant _appgl_CmpControl& control);

static inline float4 _appgl_cmp1DGatherAtOffset(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, constant _appgl_CmpControl& control,
    int2 offset);

static inline float _appgl_cmp1DSampleLod(
    APPGL_CMP1D_MIP_PARAMS, sampler smp, float2 c, float ref,
    float lod, constant _appgl_CmpControl& control)
{
    float blend = 0.0f;
    uint2 levels = _appgl_cmp1DLevels(lod, control, blend);
    float2 coord(c.x, 0.25f);
    uint filterBit = lod <= 0.0f ? 3u : 2u;
    bool linear = ((control.oneDSampleState >> filterBit) & 1u) != 0u;
    float low = _appgl_cmp1DSampleAt(
        APPGL_CMP1D_MIP_ARGS, _appgl_cmp1DMipIndex(levels.x, control),
        smp, coord, ref, linear, control);
    if (levels.x == levels.y) return low;
    float high = _appgl_cmp1DSampleAt(
        APPGL_CMP1D_MIP_ARGS, _appgl_cmp1DMipIndex(levels.y, control),
        smp, coord, ref, linear, control);
    return mix(low, high, blend);
}

static inline float _appgl_cmp1DSampleLodOffset(
    APPGL_CMP1D_MIP_PARAMS, sampler smp, float2 c, float ref,
    float lod, constant _appgl_CmpControl& control, int2 offset)
{
    float blend = 0.0f;
    uint2 levels = _appgl_cmp1DLevels(lod, control, blend);
    float2 coord(c.x, 0.25f);
    int2 oneDOffset(offset.x, 0);
    uint filterBit = lod <= 0.0f ? 3u : 2u;
    bool linear = ((control.oneDSampleState >> filterBit) & 1u) != 0u;
    float low = _appgl_cmp1DSampleAtOffset(
        APPGL_CMP1D_MIP_ARGS, _appgl_cmp1DMipIndex(levels.x, control),
        smp, coord, ref, linear, control, oneDOffset);
    if (levels.x == levels.y) return low;
    float high = _appgl_cmp1DSampleAtOffset(
        APPGL_CMP1D_MIP_ARGS, _appgl_cmp1DMipIndex(levels.y, control),
        smp, coord, ref, linear, control, oneDOffset);
    return mix(low, high, blend);
}

static inline float _appgl_cmpSample1DImplicit(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref,
            bias(control.lodBias));
    }
    return _appgl_cmp1DSampleLod(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        _appgl_cmp1DRawLod(tex, c) + control.lodBias, control);
}

static inline float _appgl_cmpSample1DImplicitOffset(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control, int2 offset)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref,
            bias(control.lodBias), offset);
    }
    return _appgl_cmp1DSampleLodOffset(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        _appgl_cmp1DRawLod(tex, c) + control.lodBias, control, offset);
}

static inline float _appgl_cmpSample1DLevel(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control, level options)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref, options);
    }
    return _appgl_cmp1DSampleLod(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        options.lod + control.lodBias, control);
}

static inline float _appgl_cmpSample1DLevel(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control, level options,
    int2 offset)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref,
            options, offset);
    }
    return _appgl_cmp1DSampleLodOffset(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        options.lod + control.lodBias, control, offset);
}

static inline float _appgl_cmpSample1DGradient(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control,
    gradient2d gradients)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref, gradients);
    }
    return _appgl_cmp1DSampleLod(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        _appgl_cmp1DGradientLod(tex, gradients) + control.lodBias, control);
}

static inline float _appgl_cmpSample1DGradient(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control,
    gradient2d gradients, int2 offset)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref,
            gradients, offset);
    }
    return _appgl_cmp1DSampleLodOffset(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        _appgl_cmp1DGradientLod(tex, gradients) + control.lodBias,
        control, offset);
}

static inline float _appgl_cmpSample1DBias(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control, bias options)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref, options);
    }
    return _appgl_cmp1DSampleLod(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        _appgl_cmp1DRawLod(tex, c) + control.lodBias + options.value,
        control);
}

static inline float _appgl_cmpSample1DBias(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control, bias options,
    int2 offset)
{
    if ((control.flags & 4u) == 0u) {
        return tex.sample_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref,
            options, offset);
    }
    return _appgl_cmp1DSampleLodOffset(
        APPGL_CMP1D_MIP_ARGS, smp, c, ref,
        _appgl_cmp1DRawLod(tex, c) + control.lodBias + options.value,
        control, offset);
}

static inline float4 _appgl_cmpGather1D(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control)
{
    if ((control.flags & 4u) == 0u) {
        return tex.gather_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref);
    }
    return _appgl_cmp1DGatherAt(
        APPGL_CMP1D_MIP_ARGS, _appgl_cmp1DMipIndex(0u, control), smp,
        float2(c.x, 0.25f), ref, control);
}

static inline float4 _appgl_cmpGather1DOffset(
    depth2d<float> tex, APPGL_CMP1D_MIP_PARAMS, sampler smp,
    float2 c, float ref, constant _appgl_CmpControl& control, int2 offset)
{
    if ((control.flags & 4u) == 0u) {
        return tex.gather_compare(
            smp, _appgl_cmpFlip2DCoord(c, control.flags), ref, offset);
    }
    return _appgl_cmp1DGatherAtOffset(
        APPGL_CMP1D_MIP_ARGS, _appgl_cmp1DMipIndex(0u, control), smp,
        float2(c.x, 0.25f), ref, control, int2(offset.x, 0));
}

static inline float _appgl_cmpCubeRawLod(float3 c, gradientcube gradients,
                                         float width)
{
    float3 a = abs(c);
    float majorCoord;
    float2 minor;
    float2 dMinorDx;
    float2 dMinorDy;
    float dMajorDx;
    float dMajorDy;
    if (a.x >= a.y && a.x >= a.z) {
        majorCoord = c.x;
        minor = c.yz;
        dMinorDx = gradients.dPdx.yz;
        dMinorDy = gradients.dPdy.yz;
        dMajorDx = sign(majorCoord) * gradients.dPdx.x;
        dMajorDy = sign(majorCoord) * gradients.dPdy.x;
    } else if (a.y >= a.z) {
        majorCoord = c.y;
        minor = c.xz;
        dMinorDx = gradients.dPdx.xz;
        dMinorDy = gradients.dPdy.xz;
        dMajorDx = sign(majorCoord) * gradients.dPdx.y;
        dMajorDy = sign(majorCoord) * gradients.dPdy.y;
    } else {
        majorCoord = c.z;
        minor = c.xy;
        dMinorDx = gradients.dPdx.xy;
        dMinorDy = gradients.dPdy.xy;
        dMajorDx = sign(majorCoord) * gradients.dPdx.z;
        dMajorDy = sign(majorCoord) * gradients.dPdy.z;
    }
    float major = max(abs(majorCoord), 1.0e-20f);
    float denominator = major * major;
    float2 projectedDx =
        0.5f * (dMinorDx * major - minor * dMajorDx) / denominator;
    float2 projectedDy =
        0.5f * (dMinorDy * major - minor * dMajorDy) / denominator;
    float rho = max(length(projectedDx), length(projectedDy)) *
        max(width, 1.0f);
    return log2(max(rho, 1.0e-20f));
}

template<typename T>
static inline uint _appgl_cmpCubeLevel(T tex, float lod,
                                       constant _appgl_CmpControl& control)
{
    uint mipCount = max(tex.get_num_mip_levels(), 1u);
    float maxMip = float(mipCount - 1u);
    float minLod = clamp(control.minLod, 0.0f, maxMip);
    float maxLod = clamp(max(control.maxLod, minLod), minLod, maxMip);
    float clampedLod = clamp(lod, minLod, maxLod);
    float selectedLod = control.mipFilter == 2u
        ? ceil(clampedLod) : rint(clampedLod);
    return uint(clamp(selectedLod, 0.0f, maxMip));
}

static inline float3 _appgl_cmpClampCubeCoord(float3 c, float width,
                                              uint flags)
{
    if ((flags & 2u) == 0u) return c;
    float3 a = abs(c);
    float major = max(a.x, max(a.y, a.z));
    float edge = major * max(0.0f, 1.0f - 1.0f / max(width, 1.0f));
    float3 clamped = clamp(c, float3(-edge), float3(edge));
    if (a.x >= a.y && a.x >= a.z) clamped.x = c.x;
    else if (a.y >= a.z) clamped.y = c.y;
    else clamped.z = c.z;
    return clamped;
}

template<typename T>
static inline float3 _appgl_cmpClampCubeImplicitCoord(
    T tex, float3 c, constant _appgl_CmpControl& control)
{
    if ((control.flags & 2u) == 0u) return c;
    gradientcube gradients(dfdx(c), dfdy(c));
    float lod = _appgl_cmpCubeRawLod(
        c, gradients, float(tex.get_width())) + control.lodBias;
    uint level = _appgl_cmpCubeLevel(tex, lod, control);
    return _appgl_cmpClampCubeCoord(
        c, float(tex.get_width(level)), control.flags);
}

template<typename T>
static inline float3 _appgl_cmpClampCubeBiasCoord(
    T tex, float3 c, bias options,
    constant _appgl_CmpControl& control)
{
    if ((control.flags & 2u) == 0u) return c;
    gradientcube gradients(dfdx(c), dfdy(c));
    float lod = _appgl_cmpCubeRawLod(
        c, gradients, float(tex.get_width())) +
        control.lodBias + options.value;
    uint level = _appgl_cmpCubeLevel(tex, lod, control);
    return _appgl_cmpClampCubeCoord(
        c, float(tex.get_width(level)), control.flags);
}

template<typename T>
static inline float3 _appgl_cmpClampCubeGradientCoord(
    T tex, float3 c, gradientcube gradients,
    constant _appgl_CmpControl& control)
{
    if ((control.flags & 2u) == 0u) return c;
    float lod = _appgl_cmpCubeRawLod(
        c, gradients, float(tex.get_width())) + control.lodBias;
    uint level = _appgl_cmpCubeLevel(tex, lod, control);
    return _appgl_cmpClampCubeCoord(
        c, float(tex.get_width(level)), control.flags);
}

template<typename T>
static inline float3 _appgl_cmpClampCubeLevelCoord(
    T tex, float3 c, level options,
    constant _appgl_CmpControl& control)
{
    if ((control.flags & 2u) == 0u) return c;
    uint selectedLevel = _appgl_cmpCubeLevel(tex, options.lod, control);
    return _appgl_cmpClampCubeCoord(
        c, float(tex.get_width(selectedLevel)), control.flags);
}

// An implicit or biased compare on a cube map. GL computes the level of
// detail from the derivatives of the face coordinates of the unclamped
// direction and applies the wrap mode to the texel coordinates afterwards
// (GL 4.6 core sections 8.13.1, 8.14.1 and 8.14.2), so while seamless
// filtering is disabled (flags bit 1) the compare reads the clamped
// coordinate with explicit gradients of the unclamped direction, scaled by
// two to the power of the bias, which add the bias to the level of detail.
// An implicit level taken from the clamped coordinate stops varying near a
// face edge and reads a lower level. With seamless filtering enabled the
// compare keeps the implicit level and the bias option.
static inline float _appgl_cmpSampleCube(
    depthcube<float> tex, sampler smp, float3 c, float ref, float lodBias,
    constant _appgl_CmpControl& control)
{
    if ((control.flags & 2u) == 0u) {
        return tex.sample_compare(smp, c, ref, bias(lodBias));
    }
    gradientcube gradients(dfdx(c), dfdy(c));
    float lod = _appgl_cmpCubeRawLod(
        c, gradients, float(tex.get_width())) + lodBias;
    uint level = _appgl_cmpCubeLevel(tex, lod, control);
    float scale = exp2(lodBias);
    return tex.sample_compare(
        smp,
        _appgl_cmpClampCubeCoord(
            c, float(tex.get_width(level)), control.flags),
        ref,
        gradientcube(gradients.dPdx * scale, gradients.dPdy * scale));
}

static inline float _appgl_cmpSampleCube(
    depthcube_array<float> tex, sampler smp, float3 c, uint layer,
    float ref, float lodBias, constant _appgl_CmpControl& control)
{
    if ((control.flags & 2u) == 0u) {
        return tex.sample_compare(smp, c, layer, ref, bias(lodBias));
    }
    gradientcube gradients(dfdx(c), dfdy(c));
    float lod = _appgl_cmpCubeRawLod(
        c, gradients, float(tex.get_width())) + lodBias;
    uint level = _appgl_cmpCubeLevel(tex, lod, control);
    float scale = exp2(lodBias);
    return tex.sample_compare(
        smp,
        _appgl_cmpClampCubeCoord(
            c, float(tex.get_width(level)), control.flags),
        layer,
        ref,
        gradientcube(gradients.dPdx * scale, gradients.dPdy * scale));
}
)APPGL";
    std::string helperSource = std::string(
        "#define APPGL_CMP1D_MIP_PARAMS "
        "texture2d<float> _appgl_cmpMips\n"
        "#define APPGL_CMP1D_MIP_ARGS _appgl_cmpMips\n") +
        kHelper;
    helperSource += R"APPGL(
static inline int _appgl_cmp1DWrapIndex(
    int x, int width, uint state, thread bool& border)
{
    uint wrap = state & 3u;
    border = false;
    if (wrap == 0u) {
        int wrapped = x % width;
        return wrapped < 0 ? wrapped + width : wrapped;
    }
    if (wrap == 1u) {
        int period = width * 2;
        int mirrored = x % period;
        if (mirrored < 0) mirrored += period;
        return mirrored < width ? mirrored : period - mirrored - 1;
    }
    if (wrap == 3u) {
        border = x < 0 || x >= width;
    }
    return clamp(x, 0, width - 1);
}

static inline float _appgl_cmp1DTap(
    APPGL_CMP1D_MIP_PARAMS, uint index, int x, float ref,
    constant _appgl_CmpControl& control)
{
    int logicalWidth = int(max(_appgl_cmpMips.get_width() >> index, 1u));
    bool border = false;
    int wrapped = _appgl_cmp1DWrapIndex(
        x, logicalWidth, control.oneDSampleState, border);
    float depth = border
        ? control.borderDepth
        : _appgl_cmpMips.read(uint2(uint(wrapped), index * 2u)).x;
    return _appgl_cmp1DCompare(
        depth, ref, (control.flags >> 8u) & 7u);
}

static inline float _appgl_cmp1DSampleAtOffset(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, bool linear,
    constant _appgl_CmpControl& control, int2 offset)
{
    float logicalWidth = float(max(
        _appgl_cmpMips.get_width() >> index, 1u));
    if (!linear) {
        int x = int(floor(coord.x * logicalWidth)) + offset.x;
        return _appgl_cmp1DTap(
            APPGL_CMP1D_MIP_ARGS, index, x, ref, control);
    }
    float footprint = coord.x * logicalWidth - 0.5f;
    int lowX = int(floor(footprint)) + offset.x;
    float blend = fract(footprint);
    float low = _appgl_cmp1DTap(
        APPGL_CMP1D_MIP_ARGS, index, lowX, ref, control);
    float high = _appgl_cmp1DTap(
        APPGL_CMP1D_MIP_ARGS, index, lowX + 1, ref, control);
    return mix(low, high, blend);
}

static inline float _appgl_cmp1DSampleAt(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, bool linear,
    constant _appgl_CmpControl& control)
{
    return _appgl_cmp1DSampleAtOffset(
        APPGL_CMP1D_MIP_ARGS, index, smp, coord, ref, linear,
        control, int2(0));
}

static inline float4 _appgl_cmp1DGatherAt(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, constant _appgl_CmpControl& control)
{
    float value = _appgl_cmp1DSampleAt(
        APPGL_CMP1D_MIP_ARGS, index, smp, coord, ref, false,
        control);
    return float4(value);
}

static inline float4 _appgl_cmp1DGatherAtOffset(
    APPGL_CMP1D_MIP_PARAMS, uint index, sampler smp,
    float2 coord, float ref, constant _appgl_CmpControl& control,
    int2 offset)
{
    float value = _appgl_cmp1DSampleAtOffset(
        APPGL_CMP1D_MIP_ARGS, index, smp, coord, ref, false,
        control, offset);
    return float4(value);
}
#undef APPGL_CMP1D_MIP_ARGS
#undef APPGL_CMP1D_MIP_PARAMS
)APPGL";
    // The gathers' part of the control (see the gather rewrites above).
    static constexpr const char* kGatherHelper = R"APPGL(
// GL 4.6 core section 8.14.2: a gather's footprint is rows j0 = floor(v - 1/2)
// and j1 = j0 + 1. Under flags bit 0 the level's rows are stored in the
// reverse order (row j of the level is stored as row h - 1 - j), so the
// reflected footprint is stored rows h - 2 - j0 and h - 1 - j0: the coordinate
// placed between them, at v = h - 1 - j0, selects exactly those rows. A
// normalized coordinate, then one in texels (a rectangle texture).
static inline float2 _appgl_cmpFlipGatherCoord(float2 c, uint flags, float h)
{
    return (flags & 1u) != 0u
        ? float2(c.x, (h - 1.0f - floor(c.y * h - 0.5f)) / h) : c;
}

static inline float2 _appgl_cmpFlipRectGatherCoord(float2 c, uint flags,
                                                   float h)
{
    return (flags & 1u) != 0u
        ? float2(c.x, h - 1.0f - floor(c.y - 0.5f)) : c;
}

// A gather returns texels (i0, j1), (i1, j1), (i1, j0), (i0, j0) of the rows
// it reads (GLSL 4.60 section 8.9.4); of the reflected footprint those are
// the letter's (i0, j0), (i1, j0), (i1, j1), (i0, j1).
static inline float4 _appgl_cmpGatherOrder(float4 v, uint flags)
{
    return (flags & 1u) != 0u ? v.wzyx : v;
}

// textureGatherOffsets: result k is texel (i0, j0) of the footprint at offset
// k: a gather's w, or its x when the footprint is reflected.
template<typename Toff>
static inline float4 _appgl_cmpGatherOffsets(
    depth2d<float> tex, sampler smp, Toff offsets, float2 c, float ref,
    uint flags)
{
    float2 coord = _appgl_cmpFlipGatherCoord(c, flags, float(tex.get_height()));
    float4 g[4];
    for (uint i = 0u; i < 4u; i++) {
        g[i] = tex.gather_compare(smp, coord, ref,
                                  _appgl_cmpFlip2DOffset(offsets[i], flags));
    }
    return (flags & 1u) != 0u
        ? float4(g[0].x, g[1].x, g[2].x, g[3].x)
        : float4(g[0].w, g[1].w, g[2].w, g[3].w);
}

template<typename Toff>
static inline float4 _appgl_cmpGatherOffsets(
    depth2d_array<float> tex, sampler smp, Toff offsets, float2 c,
    uint layer, float ref, uint flags)
{
    float2 coord = _appgl_cmpFlipGatherCoord(c, flags, float(tex.get_height()));
    float4 g[4];
    for (uint i = 0u; i < 4u; i++) {
        g[i] = tex.gather_compare(smp, coord, layer, ref,
                                  _appgl_cmpFlip2DOffset(offsets[i], flags));
    }
    return (flags & 1u) != 0u
        ? float4(g[0].x, g[1].x, g[2].x, g[3].x)
        : float4(g[0].w, g[1].w, g[2].w, g[3].w);
}

// GL 4.6 core section 8.23.1, table 8.23, compared on the bits of the floats
// so that no math mode the text is compiled with changes a result: a float's
// sign and magnitude read as one integer order the floats as their values
// do, the two zeros alike, so a subnormal reference or texel is not taken
// for zero. A NaN compares unordered.
static inline int _appgl_cmpOrderKey(float v)
{
    const uint bits = as_type<uint>(v);
    const int magnitude = int(bits & 0x7fffffffu);
    return (bits & 0x80000000u) != 0u ? -magnitude : magnitude;
}

static inline bool _appgl_cmpIsNaN(float v)
{
    return (as_type<uint>(v) & 0x7fffffffu) > 0x7f800000u;
}

// Against a fixed-point format (flags bit 4) the reference and the texel are
// clamped to [0, 1]; a value inside the range keeps its bits.
static inline float _appgl_cmpClampExact(float v, uint flags)
{
    if ((flags & 16u) == 0u) {
        return v;
    }
    if (_appgl_cmpIsNaN(v) || _appgl_cmpOrderKey(v) < 0) {
        return 0.0f;
    }
    return _appgl_cmpOrderKey(v) > 0x3f800000 ? 1.0f : v;
}

// The result of comparing the reference with one texel by the binding's
// function (flags bits 8-10, numbered as MTLCompareFunction numbers it).
static inline float _appgl_cmpCompareExact(float ref, float texel, uint func)
{
    const bool ordered = !_appgl_cmpIsNaN(ref) && !_appgl_cmpIsNaN(texel);
    const int r = _appgl_cmpOrderKey(ref);
    const int t = _appgl_cmpOrderKey(texel);
    bool pass = false;
    switch (func) {
        case 0u: pass = false; break;
        case 1u: pass = ordered && r < t; break;
        case 2u: pass = ordered && r == t; break;
        case 4u: pass = ordered && r > t; break;
        case 5u: pass = !ordered || r != t; break;
        case 6u: pass = ordered && r >= t; break;
        case 7u: pass = true; break;
        default: pass = ordered && r <= t; break;
    }
    return pass ? 1.0f : 0.0f;
}

// A rectangle comparison gather at a normalized coordinate. Metal gathers
// only through a sampler with normalized coordinates and the sampler a
// rectangle texture is bound with has unnormalized ones, so the gather goes
// through a sampler of the text, which fixes its comparison function. Under
// that function, LEQUAL (the default), the gather compares as Metal compares,
// as it did before; under any other the same sampler gathers the four texels,
// which a gather without a reference does without comparing, and each is
// compared here. The text holds one sampler for this, whatever the function.
static inline float4 _appgl_cmpGatherRectAt(
    depth2d<float> tex, float2 c, float ref, int2 offset, uint flags)
{
    constexpr sampler smp(coord::normalized, address::clamp_to_edge,
                          filter::nearest, compare_func::less_equal);
    const uint func = (flags >> 8u) & 7u;
    if (func == 3u) {
        return tex.gather_compare(smp, c, _appgl_cmpRef(ref, flags), offset);
    }
    const float4 texels = tex.gather(smp, c, offset);
    const float r = _appgl_cmpClampExact(ref, flags);
    return float4(
        _appgl_cmpCompareExact(r, _appgl_cmpClampExact(texels.x, flags), func),
        _appgl_cmpCompareExact(r, _appgl_cmpClampExact(texels.y, flags), func),
        _appgl_cmpCompareExact(r, _appgl_cmpClampExact(texels.z, flags), func),
        _appgl_cmpCompareExact(r, _appgl_cmpClampExact(texels.w, flags), func));
}

// textureGather and textureGatherOffset of a rectangle texture, the
// coordinate in texels: the normalization of SPIRV-Cross's
// spvGatherRectCompare.
static inline float4 _appgl_cmpGatherRect(
    depth2d<float> tex, float2 c, float ref, int2 offset, uint flags)
{
    return _appgl_cmpGatherRectAt(
        tex, c / float2(tex.get_width(), tex.get_height()), ref, offset,
        flags);
}

// The rectangle form with an array of offsets: every result goes through
// the same gather.
template<typename Toff>
static inline float4 _appgl_cmpGatherRectOffsets(
    depth2d<float> tex, Toff offsets, float2 c, float ref, uint flags)
{
    float2 size = float2(tex.get_width(), tex.get_height());
    float2 coord = _appgl_cmpFlipRectGatherCoord(c, flags, size.y) / size;
    float4 g[4];
    for (uint i = 0u; i < 4u; i++) {
        g[i] = _appgl_cmpGatherRectAt(
            tex, coord, ref, _appgl_cmpFlip2DOffset(offsets[i], flags), flags);
    }
    return (flags & 1u) != 0u
        ? float4(g[0].x, g[1].x, g[2].x, g[3].x)
        : float4(g[0].w, g[1].w, g[2].w, g[3].w);
}
)APPGL";
    if (needsGatherHelpers) {
        helperSource += kGatherHelper;
    }
    static constexpr const char* kUsingAnchor = "using namespace metal;\n";
    const std::size_t usingPos = working.find(kUsingAnchor);
    if (usingPos != std::string::npos) {
        working.insert(usingPos + std::strlen(kUsingAnchor), helperSource);
    } else {
        const std::size_t entryPos =
            working.find(fragmentStage ? "fragment " : "vertex ");
        if (entryPos == std::string::npos) {
            return abandonRewrite("no-entry-anchor");
        }
        working.insert(entryPos, helperSource);
    }
    msl = std::move(working);
    return true;
}

// GL_EXT_fragment_shading_rate, sections 14.X.2 and 14.X.4: gl_ShadingRateEXT
// reports the draw call rate combined with the primitive rate by combinerOp0,
// and that result combined with the attachment rate by combinerOp1. The
// primitive rate is the value the last pre-rasterization stage wrote to
// gl_PrimitiveShadingRateEXT, or 0 (one pixel by one) when it wrote none.
// The translated vertex function hands the rate to the fragment function in
// its spv_ShadingRateEXT output, which the fragment function reads as an
// integer input of the same name. The output holds what the shader wrote (0
// from the zeroed output when it wrote nothing) until the function returns:
// the combined rate replaces it just before each return of the entry point,
// so that a write on any path, or none, gives the rate the letter gives. The
// draw call rate, the attachment rate of each view (four bits a view) and the
// two operations come in a buffer; a view other than the first exists only in
// a function of the multiview form, which declares gl_ViewIndex.
bool injectPrimitiveFragmentShadingRateCombiner(std::string& msl) {
    static constexpr const char* kRateMember =
        "spv_ShadingRateEXT [[primitive_shading_rate]]";
    static constexpr const char* kStateName = "_appgl_FSRState";
    static constexpr const char* kReturn = "return out;";
    if (msl.find(kRateMember) == std::string::npos ||
        msl.find(kStateName) != std::string::npos) {
        return false;
    }

    const std::string bufferAttr =
        "[[buffer(" + std::to_string(kFragmentShadingRateParamsBufferSlot) + ")]]";
    if (msl.find(bufferAttr) != std::string::npos) {
        return false;
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::size_t bodyOpen = paramEnd + 1;
    while (bodyOpen < msl.size() &&
           std::isspace(static_cast<unsigned char>(msl[bodyOpen]))) {
        ++bodyOpen;
    }
    std::size_t bodyClose = 0;
    if (!findMatchingBrace(msl, bodyOpen, bodyClose)) {
        return false;
    }

    // Every return of the entry point, each a statement on a line of its own.
    std::vector<std::size_t> returns;
    for (std::size_t at = msl.find(kReturn, bodyOpen);
         at != std::string::npos && at < bodyClose;
         at = msl.find(kReturn, at + 1)) {
        const std::size_t lineBreak = msl.rfind('\n', at);
        if (lineBreak == std::string::npos ||
            msl.find_first_not_of(" \t", lineBreak + 1) != at) {
            return false;
        }
        returns.push_back(at);
    }
    if (returns.empty()) {
        return false;
    }
    const std::size_t viewAt = msl.find("uint gl_ViewIndex = ", bodyOpen);
    const bool hasView = viewAt != std::string::npos && viewAt < returns.front();
    const std::string combine =
        std::string("out.spv_ShadingRateEXT = appgl_fsr_combine_vertex_rate("
                    "out.spv_ShadingRateEXT, ") +
        kStateName + (hasView ? ", gl_ViewIndex);\n" : ", 0u);\n");
    for (auto it = returns.rbegin(); it != returns.rend(); ++it) {
        const std::size_t lineStart = msl.rfind('\n', *it) + 1;
        msl.insert(*it, combine + msl.substr(lineStart, *it - lineStart));
    }

    const std::string param =
        ", constant AppGLFragmentShadingRateState& " + std::string(kStateName) +
        " [[buffer(" + std::to_string(kFragmentShadingRateParamsBufferSlot) + ")]]";
    msl.insert(paramEnd, param);

    const std::string support = R"MSL(
struct AppGLFragmentShadingRateState {
    uint apiRate;
    uint attachmentRate;
    uint combinerOp0;
    uint combinerOp1;
};

inline uint appgl_fsr_width(uint rate) {
    return 1u << ((rate >> 2u) & 3u);
}

inline uint appgl_fsr_height(uint rate) {
    return 1u << (rate & 3u);
}

inline uint appgl_fsr_pack(uint width, uint height) {
    const uint x = width >= 4u ? 2u : (width >= 2u ? 1u : 0u);
    const uint y = height >= 4u ? 2u : (height >= 2u ? 1u : 0u);
    return (x << 2u) | y;
}

inline uint appgl_fsr_combine(uint first, uint second, uint op) {
    if (op == 0u) return first;
    if (op == 1u) return second;
    const uint fw = appgl_fsr_width(first);
    const uint fh = appgl_fsr_height(first);
    const uint sw = appgl_fsr_width(second);
    const uint sh = appgl_fsr_height(second);
    if (op == 2u) return appgl_fsr_pack(fw < sw ? fw : sw, fh < sh ? fh : sh);
    if (op == 3u) return appgl_fsr_pack(fw > sw ? fw : sw, fh > sh ? fh : sh);
    if (op == 4u) return appgl_fsr_pack(fw * sw, fh * sh);
    return first;
}

inline uint appgl_fsr_combine_vertex_rate(uint primitiveRate,
                                          constant AppGLFragmentShadingRateState& state,
                                          uint view) {
    const uint primitiveCombined =
        appgl_fsr_combine(state.apiRate, primitiveRate, state.combinerOp0);
    const uint attachmentRate = (state.attachmentRate >> (4u * min(view, 7u))) & 15u;
    return appgl_fsr_combine(primitiveCombined, attachmentRate, state.combinerOp1);
}

)MSL";
    const std::string usingNeedle = "using namespace metal;\n";
    const std::size_t usingPos = msl.find(usingNeedle);
    const std::size_t insertPos =
        usingPos == std::string::npos ? 0 : usingPos + usingNeedle.size();
    msl.insert(insertPos, support);
    return true;
}

std::vector<std::string> findUnsafeArrayNamesForElementType(const std::string& msl,
                                                            const char* elementType) {
    const std::string kDeclPrefix =
        std::string("spvUnsafeArray<") + elementType + ",";
    std::vector<std::string> names;

    std::size_t scan = 0;
    while ((scan = msl.find(kDeclPrefix, scan)) != std::string::npos) {
        const std::size_t close = msl.find('>', scan + kDeclPrefix.size());
        if (close == std::string::npos) {
            break;
        }
        std::size_t nameStart = close + 1;
        while (nameStart < msl.size() &&
               std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
            ++nameStart;
        }
        if (nameStart >= msl.size() ||
            !isIdentifierChar(msl[nameStart]) ||
            std::isdigit(static_cast<unsigned char>(msl[nameStart]))) {
            scan = close + 1;
            continue;
        }
        std::size_t nameEnd = nameStart + 1;
        while (nameEnd < msl.size() && isIdentifierChar(msl[nameEnd])) {
            ++nameEnd;
        }
        names.emplace_back(msl.substr(nameStart, nameEnd - nameStart));
        scan = nameEnd;
    }
    return names;
}

bool eraseLiteralZeroComponentIndex(std::string& msl, std::size_t pos) {
    const std::size_t prefixEnd = msl.find('[', pos);
    if (prefixEnd == std::string::npos) {
        return false;
    }
    std::size_t indexEnd = prefixEnd + 1;
    while (indexEnd < msl.size() &&
           std::isdigit(static_cast<unsigned char>(msl[indexEnd]))) {
        ++indexEnd;
    }
    if (indexEnd == prefixEnd + 1 ||
        indexEnd + 3 >= msl.size() ||
        msl[indexEnd] != ']' ||
        msl[indexEnd + 1] != '[' ||
        msl[indexEnd + 2] != '0' ||
        msl[indexEnd + 3] != ']') {
        return false;
    }
    msl.erase(indexEnd + 1, 3);
    return true;
}

std::unordered_map<std::string, std::string> collectUserFieldTypes(const std::string& msl) {
    std::unordered_map<std::string, std::string> fields;
    std::size_t attr = 0;
    while ((attr = msl.find("[[user(", attr)) != std::string::npos) {
        const std::size_t lineStart = msl.rfind('\n', attr);
        std::size_t cursor = (lineStart == std::string::npos) ? 0 : lineStart + 1;
        while (cursor < attr && std::isspace(static_cast<unsigned char>(msl[cursor]))) {
            ++cursor;
        }
        const std::size_t typeStart = cursor;
        while (cursor < attr && isIdentifierChar(msl[cursor])) {
            ++cursor;
        }
        const std::string type = msl.substr(typeStart, cursor - typeStart);
        while (cursor < attr && std::isspace(static_cast<unsigned char>(msl[cursor]))) {
            ++cursor;
        }
        const std::size_t nameStart = cursor;
        while (cursor < attr && isIdentifierChar(msl[cursor])) {
            ++cursor;
        }
        if (nameStart != cursor &&
            (type == "float2" || type == "float3" || type == "float4")) {
            fields.emplace(msl.substr(nameStart, cursor - nameStart), type);
        }
        attr += 8;
    }
    return fields;
}

bool lhsAssignsUserFieldOfType(const std::string& msl,
                               std::size_t lineStart,
                               std::size_t rhsStart,
                               const std::string& elementType,
                               const std::unordered_map<std::string, std::string>& userFields) {
    const std::size_t eq = msl.rfind('=', rhsStart);
    if (eq == std::string::npos || eq < lineStart) {
        return false;
    }
    for (std::size_t cursor = eq + 1; cursor < rhsStart; ++cursor) {
        if (!std::isspace(static_cast<unsigned char>(msl[cursor]))) {
            return false;
        }
    }
    std::size_t end = eq;
    while (end > lineStart && std::isspace(static_cast<unsigned char>(msl[end - 1]))) {
        --end;
    }
    std::size_t fieldStart = end;
    while (fieldStart > lineStart && isIdentifierChar(msl[fieldStart - 1])) {
        --fieldStart;
    }
    if (fieldStart == end || fieldStart == lineStart || msl[fieldStart - 1] != '.') {
        return false;
    }
    const auto found = userFields.find(msl.substr(fieldStart, end - fieldStart));
    return found != userFields.end() && found->second == elementType;
}

bool fixUnsafeArrayDoubleIndex(std::string& msl) {
    // SPIRV-Cross can emit helper arrays as `array[i][0]` even when the
    // helper element is already the value being assigned. For scalar
    // floats this is always invalid; for vector varyings, keep the repair
    // scoped to assignments into same-typed user stage fields so legitimate
    // vector component reads are left intact.
    std::vector<std::string> scalarNames = findUnsafeArrayNamesForElementType(msl, "float");

    bool changed = false;
    for (const std::string& name : scalarNames) {
        const std::string prefix = name + "[";
        std::size_t pos = 0;
        while ((pos = msl.find(prefix, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += prefix.size();
                continue;
            }
            if (!eraseLiteralZeroComponentIndex(msl, pos)) {
                pos += prefix.size();
                continue;
            }
            pos += prefix.size();
            changed = true;
        }
    }

    const auto userFields = collectUserFieldTypes(msl);
    for (const char* elementType : {"float2", "float3", "float4"}) {
        for (const std::string& name : findUnsafeArrayNamesForElementType(msl, elementType)) {
            const std::string prefix = name + "[";
            std::size_t pos = 0;
            while ((pos = msl.find(prefix, pos)) != std::string::npos) {
                if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                    pos += prefix.size();
                    continue;
                }
                const std::size_t lineStart = msl.rfind('\n', pos);
                const std::size_t lineBegin = (lineStart == std::string::npos) ? 0 : lineStart + 1;
                if (!lhsAssignsUserFieldOfType(msl, lineBegin, pos, elementType, userFields) ||
                    !eraseLiteralZeroComponentIndex(msl, pos)) {
                    pos += prefix.size();
                    continue;
                }
                pos += prefix.size();
                changed = true;
            }
        }
    }
    return changed;
}

std::uint32_t chooseFreeBufferSlot(const std::string& msl,
                                   std::uint32_t preferredSlot) {
    bool used[kMaxMetalBufferSlot + 1u] = {};
    static constexpr const char* kBufferAttr = "[[buffer(";
    static constexpr std::size_t kBufferAttrLen = 9;
    std::size_t pos = 0;
    while ((pos = msl.find(kBufferAttr, pos)) != std::string::npos) {
        std::size_t cursor = pos + kBufferAttrLen;
        std::uint32_t slot = 0;
        bool haveDigit = false;
        while (cursor < msl.size() &&
               std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
            haveDigit = true;
            slot = slot * 10u + static_cast<std::uint32_t>(msl[cursor] - '0');
            ++cursor;
        }
        if (haveDigit && slot <= kMaxMetalBufferSlot) {
            used[slot] = true;
        }
        pos = cursor;
    }

    if (preferredSlot <= kMaxMetalBufferSlot && !used[preferredSlot]) {
        return preferredSlot;
    }
    for (int slot = static_cast<int>(kMaxMetalBufferSlot); slot >= 0; --slot) {
        if (!used[slot]) {
            return static_cast<std::uint32_t>(slot);
        }
    }
    return preferredSlot;
}

std::string findPositionFieldName(const std::string& msl) {
    const std::size_t attr = msl.find("[[position]]");
    if (attr == std::string::npos) {
        return {};
    }
    const std::size_t lineStart = msl.rfind('\n', attr);
    std::size_t cursor = attr;
    while (cursor > (lineStart == std::string::npos ? 0 : lineStart) &&
           !isIdentifierChar(msl[cursor - 1])) {
        --cursor;
    }
    const std::size_t nameEnd = cursor;
    while (cursor > (lineStart == std::string::npos ? 0 : lineStart) &&
           isIdentifierChar(msl[cursor - 1])) {
        --cursor;
    }
    if (cursor == nameEnd) {
        return {};
    }
    return msl.substr(cursor, nameEnd - cursor);
}

bool findMain0Body(const std::string& msl,
                   std::size_t& paramEnd,
                   std::size_t& bodyOpen,
                   std::size_t& bodyClose) {
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    bodyOpen = msl.find('{', paramEnd);
    if (bodyOpen == std::string::npos) {
        return false;
    }
    std::size_t depth = 1;
    bodyClose = bodyOpen + 1;
    while (bodyClose < msl.size() && depth > 0) {
        const char c = msl[bodyClose];
        if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0) {
                break;
            }
        }
        ++bodyClose;
    }
    return depth == 0 && bodyClose < msl.size();
}

std::uint32_t injectClipControlYSignFixup(std::string& msl,
                                          bool clipDistancesAllowed) {
    static constexpr const char* kParamName = "_appgl_ClipControlYSign";
    if (msl.find(kParamName) != std::string::npos) {
        return kMaxMetalBufferSlot + 1u;
    }
    // Clip/cull-distance shaders already carry explicit rasterizer clipping
    // state and, for cull distance, may use a CPU prepass plus filtered draw.
    // Keep those paths on the legacy viewport/readback orientation model.
    // A caller whose clip distances do not derive from the position the sign
    // flips (clipDistancesAllowed) keeps the parameter for them.
    if (msl.find("gl_CullDistance") != std::string::npos ||
        (!clipDistancesAllowed &&
         (msl.find("gl_ClipDistance") != std::string::npos ||
          msl.find("[[clip_distance]]") != std::string::npos))) {
        return kMaxMetalBufferSlot + 1u;
    }

    const std::string positionField = findPositionFieldName(msl);
    if (positionField.empty()) {
        return kMaxMetalBufferSlot + 1u;
    }

    std::size_t paramEnd = 0;
    std::size_t bodyOpen = 0;
    std::size_t bodyClose = 0;
    if (!findMain0Body(msl, paramEnd, bodyOpen, bodyClose)) {
        return kMaxMetalBufferSlot + 1u;
    }

    struct Insertion {
        std::size_t pos;
        std::string text;
    };
    std::vector<Insertion> insertions;
    std::size_t scan = bodyOpen + 1;
    while ((scan = msl.find("return", scan)) != std::string::npos && scan < bodyClose) {
        if ((scan > 0 && isIdentifierChar(msl[scan - 1])) ||
            (scan + 6 < msl.size() && isIdentifierChar(msl[scan + 6]))) {
            scan += 6;
            continue;
        }
        std::size_t cursor = scan + 6;
        while (cursor < bodyClose &&
               std::isspace(static_cast<unsigned char>(msl[cursor]))) {
            ++cursor;
        }
        if (cursor >= bodyClose ||
            !isIdentifierChar(msl[cursor]) ||
            std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
            scan += 6;
            continue;
        }
        const std::size_t nameStart = cursor;
        while (cursor < bodyClose && isIdentifierChar(msl[cursor])) {
            ++cursor;
        }
        const std::string resultName = msl.substr(nameStart, cursor - nameStart);
        while (cursor < bodyClose &&
               std::isspace(static_cast<unsigned char>(msl[cursor]))) {
            ++cursor;
        }
        if (cursor >= bodyClose || msl[cursor] != ';') {
            scan += 6;
            continue;
        }

        const std::size_t lineStart = msl.rfind('\n', scan);
        const std::size_t lineBegin = lineStart == std::string::npos ? 0 : lineStart + 1;
        std::size_t indentEnd = lineBegin;
        while (indentEnd < scan &&
               std::isspace(static_cast<unsigned char>(msl[indentEnd])) &&
               msl[indentEnd] != '\n') {
            ++indentEnd;
        }
        const std::string indent = msl.substr(lineBegin, indentEnd - lineBegin);
        insertions.push_back({
            scan,
            indent + resultName + "." + positionField +
                ".y *= " + kParamName + ";\n"
        });
        scan = cursor + 1;
    }
    if (insertions.empty()) {
        return kMaxMetalBufferSlot + 1u;
    }

    const std::uint32_t slot =
        chooseFreeBufferSlot(msl, kClipControlYSignPreferredBufferSlot);
    const std::size_t paramStart = msl.rfind('(', paramEnd);
    bool hasExistingParams = false;
    if (paramStart != std::string::npos) {
        for (std::size_t i = paramStart + 1; i < paramEnd; ++i) {
            if (!std::isspace(static_cast<unsigned char>(msl[i]))) {
                hasExistingParams = true;
                break;
            }
        }
    }
    const std::string param =
        std::string(hasExistingParams ? ", " : "") +
        "constant float& " + std::string(kParamName) +
        " [[buffer(" + std::to_string(slot) + ")]]";
    msl.insert(paramEnd, param);
    for (auto it = insertions.rbegin(); it != insertions.rend(); ++it) {
        msl.insert(it->pos + param.size(), it->text);
    }
    return slot;
}

// The member of `struct <structName>` that carries [[point_size]], with its
// type; false when the struct declares none or the member is not a float
// (the one type Metal takes for the attribute).
bool findPointSizeMember(const std::string& msl,
                         const std::string& structName,
                         std::string& memberType,
                         std::string& memberName) {
    const std::string head = "struct " + structName;
    std::size_t at = 0;
    while ((at = msl.find(head, at)) != std::string::npos) {
        const std::size_t after = at + head.size();
        if ((at == 0 || !isIdentifierChar(msl[at - 1])) &&
            after < msl.size() && !isIdentifierChar(msl[after])) {
            break;
        }
        at = after;
    }
    if (at == std::string::npos) {
        return false;
    }
    const std::size_t bodyOpen = msl.find('{', at);
    const std::size_t bodyClose =
        bodyOpen == std::string::npos ? std::string::npos
                                      : msl.find("};", bodyOpen);
    if (bodyClose == std::string::npos) {
        return false;
    }
    const std::size_t attr = msl.find("[[point_size]]", bodyOpen);
    if (attr == std::string::npos || attr > bodyClose) {
        return false;
    }
    const std::size_t lineStart = msl.rfind('\n', attr);
    std::size_t cursor = lineStart == std::string::npos ? 0 : lineStart + 1;
    auto takeToken = [&](std::string& token) {
        while (cursor < attr &&
               std::isspace(static_cast<unsigned char>(msl[cursor]))) {
            ++cursor;
        }
        const std::size_t begin = cursor;
        while (cursor < attr && isIdentifierChar(msl[cursor])) {
            ++cursor;
        }
        token = msl.substr(begin, cursor - begin);
    };
    takeToken(memberType);
    takeToken(memberName);
    while (cursor < attr &&
           std::isspace(static_cast<unsigned char>(msl[cursor]))) {
        ++cursor;
    }
    return cursor == attr && !memberName.empty() && memberType == "float";
}

// GL 4.6 core section 14.4: in program point size mode the size of a point
// is the gl_PointSize the last vertex processing stage writes, clamped to
// the implementation's point size range; only a size of zero or less is
// undefined. Metal takes the point_size a function hands to the rasterizer
// as it is and draws nothing for a size below one pixel. So a vertex
// function clamps the member of its output that carries [[point_size]]
// before each return of that output, and a mesh function (EXT_mesh_shader:
// the mesh stage is the last vertex processing stage) before each vertex
// it sets. Only the rasterizer reads that member: a stage that reads the
// size a vertex shader wrote (geometry, tessellation) and transform
// feedback take it from another form of the stage. A function that
// returns no point size, or a form this does not know, is left as it is.
// Returns whether the text changed.
bool clampWrittenPointSize(std::string& msl, bool meshFunction) {
    char low[32];
    char high[32];
    std::snprintf(low, sizeof(low), "%.9g",
                  static_cast<double>(kPointSizeRangeMin));
    std::snprintf(high, sizeof(high), "%.9g",
                  static_cast<double>(kPointSizeRangeMax));
    // The statement goes on a line of its own before the one it precedes,
    // which keeps its indentation. A statement that does not begin its
    // line (`if (c) return out;`) leaves the whole function as it is: the
    // clamp would not be under the same condition.
    struct Insertion {
        std::size_t pos;
        std::string text;
    };
    std::vector<Insertion> insertions;
    bool unknownForm = false;
    auto addClamp = [&](std::size_t statement, const std::string& value,
                        const std::string& type) {
        const std::size_t lineStart = msl.rfind('\n', statement);
        const std::size_t lineBegin =
            lineStart == std::string::npos ? 0 : lineStart + 1;
        for (std::size_t i = lineBegin; i < statement; ++i) {
            if (msl[i] != ' ' && msl[i] != '\t') {
                unknownForm = true;
                return;
            }
        }
        insertions.push_back(
            {statement, value + " = clamp(" + value + ", " + type + "(" + low +
                            "), " + type + "(" + high + "));\n" +
                            msl.substr(lineBegin, statement - lineBegin)});
    };
    if (meshFunction) {
        // `using spvMesh_t = mesh<V, P, ...>`: V is the vertex the mesh
        // function sets with spvMesh.set_vertex(index, value).
        static constexpr const char* kMeshType = "using spvMesh_t = mesh<";
        const std::size_t meshType = msl.find(kMeshType);
        if (meshType == std::string::npos) {
            return false;
        }
        const std::size_t vertexBegin = meshType + std::strlen(kMeshType);
        std::size_t vertexEnd = vertexBegin;
        while (vertexEnd < msl.size() && isIdentifierChar(msl[vertexEnd])) {
            ++vertexEnd;
        }
        std::string memberType;
        std::string memberName;
        if (vertexEnd == vertexBegin ||
            !findPointSizeMember(msl,
                                 msl.substr(vertexBegin, vertexEnd - vertexBegin),
                                 memberType, memberName)) {
            return false;
        }
        static constexpr const char* kSetVertex = "spvMesh.set_vertex(";
        std::size_t scan = 0;
        while ((scan = msl.find(kSetVertex, scan)) != std::string::npos) {
            const std::size_t statement = scan;
            scan += std::strlen(kSetVertex);
            const std::size_t comma = msl.find(',', scan);
            const std::size_t close = msl.find(')', scan);
            if (comma == std::string::npos || close == std::string::npos ||
                comma > close) {
                continue;
            }
            std::size_t valueBegin = comma + 1;
            while (valueBegin < close &&
                   std::isspace(static_cast<unsigned char>(msl[valueBegin]))) {
                ++valueBegin;
            }
            std::size_t valueEnd = valueBegin;
            while (valueEnd < close && isIdentifierChar(msl[valueEnd])) {
                ++valueEnd;
            }
            if (valueEnd == valueBegin || valueEnd != close ||
                close + 1 >= msl.size() || msl[close + 1] != ';') {
                unknownForm = true;
                break;
            }
            addClamp(statement,
                     msl.substr(valueBegin, valueEnd - valueBegin) + "." +
                         memberName,
                     memberType);
        }
    } else {
        std::size_t paramEnd = 0;
        std::size_t bodyOpen = 0;
        std::size_t bodyClose = 0;
        if (!findMain0Body(msl, paramEnd, bodyOpen, bodyClose)) {
            return false;
        }
        // The entry `vertex <output type> main0(`, a post-tessellation one
        // after its patch attribute.
        const std::size_t mainPos = msl.rfind("main0(", paramEnd);
        const std::size_t lineStart =
            mainPos == std::string::npos ? std::string::npos
                                         : msl.rfind('\n', mainPos);
        const std::size_t lineBegin =
            lineStart == std::string::npos ? 0 : lineStart + 1;
        if (mainPos == std::string::npos) {
            return false;
        }
        const std::string entryHead = msl.substr(lineBegin, mainPos - lineBegin);
        const std::size_t vertexWord = entryHead.find("vertex ");
        if (vertexWord == std::string::npos ||
            (vertexWord > 0 && isIdentifierChar(entryHead[vertexWord - 1]))) {
            return false;
        }
        std::size_t typeEnd = entryHead.size();
        while (typeEnd > 0 &&
               std::isspace(static_cast<unsigned char>(entryHead[typeEnd - 1]))) {
            --typeEnd;
        }
        std::size_t typeBegin = typeEnd;
        while (typeBegin > 0 && isIdentifierChar(entryHead[typeBegin - 1])) {
            --typeBegin;
        }
        std::string memberType;
        std::string memberName;
        if (typeBegin == typeEnd ||
            !findPointSizeMember(msl, entryHead.substr(typeBegin, typeEnd - typeBegin),
                                 memberType, memberName)) {
            return false;
        }
        std::size_t scan = bodyOpen + 1;
        while ((scan = msl.find("return", scan)) != std::string::npos &&
               scan < bodyClose) {
            const std::size_t statement = scan;
            scan += 6;
            if ((statement > 0 && isIdentifierChar(msl[statement - 1])) ||
                (scan < msl.size() && isIdentifierChar(msl[scan]))) {
                continue;
            }
            std::size_t cursor = scan;
            while (cursor < bodyClose &&
                   std::isspace(static_cast<unsigned char>(msl[cursor]))) {
                ++cursor;
            }
            const std::size_t nameBegin = cursor;
            while (cursor < bodyClose && isIdentifierChar(msl[cursor])) {
                ++cursor;
            }
            while (cursor < bodyClose &&
                   std::isspace(static_cast<unsigned char>(msl[cursor]))) {
                ++cursor;
            }
            if (cursor == nameBegin || cursor >= bodyClose ||
                msl[cursor] != ';' ||
                std::isdigit(static_cast<unsigned char>(msl[nameBegin]))) {
                unknownForm = true;
                break;
            }
            std::size_t nameEnd = nameBegin;
            while (nameEnd < cursor && isIdentifierChar(msl[nameEnd])) {
                ++nameEnd;
            }
            addClamp(statement,
                     msl.substr(nameBegin, nameEnd - nameBegin) + "." + memberName,
                     memberType);
        }
    }
    if (unknownForm || insertions.empty()) {
        return false;
    }
    for (auto it = insertions.rbegin(); it != insertions.rend(); ++it) {
        msl.insert(it->pos, it->text);
    }
    return true;
}

// GL_EXT_mesh_shader: GL takes the value of a flat per-vertex output from the
// provoking vertex of each line and triangle, the last vertex unless
// glProvokingVertex selects the first (GL 4.6 section 13.6; the extension
// assembles mesh primitives from the index arrays as DrawElements does), and
// Metal takes it from the first vertex the mesh function lists. The copy of
// the index array to the mesh at the end of main0 lists each primitive from
// its last vertex when the draw binds a nonzero _appgl_MeshProvokingLast: a
// cyclic rotation of a triangle, which keeps its winding, and a swap of a
// line's two vertices. Points are left as they are. Returns the buffer slot,
// or kMaxMetalBufferSlot + 1 when the function is left unchanged: no copy of
// a triangle or line index array in the form the translator writes, or no
// free buffer slot. A draw that needs the rotation then refuses by name.
std::uint32_t injectMeshProvokingVertexSwitch(std::string& msl) {
    static constexpr const char* kParamName = "_appgl_MeshProvokingLast";
    if (msl.find(kParamName) != std::string::npos) {
        return kMaxMetalBufferSlot + 1u;
    }
    struct IndexCopy {
        const char* head;   // the statement up to the index
        const char* array;  // the primitive's element of the index array
        const char* first;  // the component the copy takes in the shader's order
        const char* last;   // the component it takes listed from the last vertex
    };
    static constexpr IndexCopy kTriangles[] = {
        {"spvMesh.set_index(spvPI * 3u + 0u, ", "gl_PrimitiveTriangleIndicesEXT[spvPI]", ".x", ".z"},
        {"spvMesh.set_index(spvPI * 3u + 1u, ", "gl_PrimitiveTriangleIndicesEXT[spvPI]", ".y", ".x"},
        {"spvMesh.set_index(spvPI * 3u + 2u, ", "gl_PrimitiveTriangleIndicesEXT[spvPI]", ".z", ".y"},
    };
    static constexpr IndexCopy kLines[] = {
        {"spvMesh.set_index(spvPI * 2u + 0u, ", "gl_PrimitiveLineIndicesEXT[spvPI]", ".x", ".y"},
        {"spvMesh.set_index(spvPI * 2u + 1u, ", "gl_PrimitiveLineIndicesEXT[spvPI]", ".y", ".x"},
    };
    auto statementOf = [](const IndexCopy& copy) {
        return std::string(copy.head) + copy.array + copy.first + ");";
    };
    auto occurrences = [&msl](const std::string& text) {
        std::size_t count = 0;
        for (std::size_t pos = msl.find(text); pos != std::string::npos;
             pos = msl.find(text, pos + text.size())) {
            ++count;
        }
        return count;
    };
    auto eachOnce = [&](const IndexCopy* copies, std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            if (occurrences(statementOf(copies[i])) != 1) {
                return false;
            }
        }
        return true;
    };
    const IndexCopy* copies = nullptr;
    std::size_t copyCount = 0;
    if (eachOnce(kTriangles, sizeof(kTriangles) / sizeof(kTriangles[0]))) {
        copies = kTriangles;
        copyCount = sizeof(kTriangles) / sizeof(kTriangles[0]);
    } else if (eachOnce(kLines, sizeof(kLines) / sizeof(kLines[0]))) {
        copies = kLines;
        copyCount = sizeof(kLines) / sizeof(kLines[0]);
    } else {
        return kMaxMetalBufferSlot + 1u;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return kMaxMetalBufferSlot + 1u;
    }
    const std::uint32_t slot =
        chooseFreeBufferSlot(msl, kMeshProvokingVertexPreferredBufferSlot);
    if (msl.find("[[buffer(" + std::to_string(slot) + ")]]") != std::string::npos) {
        return kMaxMetalBufferSlot + 1u;
    }
    const std::size_t paramStart = msl.rfind('(', paramEnd);
    bool hasExistingParams = false;
    if (paramStart != std::string::npos) {
        for (std::size_t i = paramStart + 1; i < paramEnd; ++i) {
            if (!std::isspace(static_cast<unsigned char>(msl[i]))) {
                hasExistingParams = true;
                break;
            }
        }
    }
    msl.insert(paramEnd,
               std::string(hasExistingParams ? ", " : "") + "constant uint& " +
                   kParamName + " [[buffer(" + std::to_string(slot) + ")]]");
    for (std::size_t i = 0; i < copyCount; ++i) {
        const std::string original = statementOf(copies[i]);
        const std::string listed =
            std::string(copies[i].head) + kParamName + " != 0u ? " +
            copies[i].array + copies[i].last + " : " +
            copies[i].array + copies[i].first + ");";
        msl.replace(msl.find(original), original.size(), listed);
    }
    return slot;
}

bool parseUnsignedAfter(const std::string& text,
                        std::size_t cursor,
                        std::uint32_t& value,
                        std::size_t* end = nullptr) {
    if (cursor >= text.size() ||
        !std::isdigit(static_cast<unsigned char>(text[cursor]))) {
        return false;
    }
    std::uint32_t parsed = 0;
    while (cursor < text.size() &&
           std::isdigit(static_cast<unsigned char>(text[cursor]))) {
        parsed = parsed * 10u + static_cast<std::uint32_t>(text[cursor] - '0');
        ++cursor;
    }
    value = parsed;
    if (end != nullptr) {
        *end = cursor;
    }
    return true;
}

bool appendUnique(std::vector<std::string>& values, std::string value) {
    if (std::find(values.begin(), values.end(), value) != values.end()) {
        return false;
    }
    values.push_back(std::move(value));
    return true;
}

bool injectMultisampleSampledImageSidecars(std::string& msl) {
    static constexpr const char* kSidecarPrefix = "appgl_ms_sampled_sidecar_";
    static constexpr std::size_t kSidecarPrefixLen = 25;

    std::vector<std::string> params;
    std::size_t pos = 0;
    while ((pos = msl.find(kSidecarPrefix, pos)) != std::string::npos) {
        std::uint32_t sourceSlot = 0;
        std::size_t afterSlot = 0;
        if (!parseUnsignedAfter(msl, pos + kSidecarPrefixLen,
                                sourceSlot, &afterSlot)) {
            pos += kSidecarPrefixLen;
            continue;
        }

        const std::string sidecarName =
            std::string(kSidecarPrefix) + std::to_string(sourceSlot);
        if (msl.find(" " + sidecarName + " [[texture(") != std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::string textureAttr =
            "[[texture(" + std::to_string(sourceSlot) + ")]]";
        const std::size_t attrPos = msl.find(textureAttr);
        if (attrPos == std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::size_t lineStart = msl.rfind('\n', attrPos);
        std::size_t segmentBegin =
            (lineStart == std::string::npos) ? 0 : lineStart + 1u;
        const std::size_t paren = msl.rfind('(', attrPos);
        if (paren != std::string::npos && paren >= segmentBegin) {
            segmentBegin = paren + 1u;
        }
        std::size_t typeStart = msl.find("texture2d_ms", segmentBegin);
        if (typeStart == std::string::npos || typeStart > attrPos) {
            pos = afterSlot;
            continue;
        }
        const std::size_t templateStart = msl.find('<', typeStart);
        const std::size_t templateEnd = msl.find('>', templateStart);
        if (templateStart == std::string::npos ||
            templateEnd == std::string::npos ||
            templateEnd > attrPos) {
            pos = afterSlot;
            continue;
        }

        const std::string templateArgs =
            msl.substr(templateStart + 1, templateEnd - templateStart - 1);
        const std::uint32_t sidecarSlot =
            sourceSlot + kMultisampleSampledSidecarTextureSlotOffset;
        appendUnique(params,
            ", texture2d_array<" + templateArgs + "> " + sidecarName +
            " [[texture(" + std::to_string(sidecarSlot) + ")]]");
        pos = afterSlot;
    }

    if (params.empty()) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::string insertion;
    for (const auto& param : params) {
        insertion += param;
    }
    msl.insert(paramEnd, insertion);
    return true;
}

bool injectMultisampleStorageReadSidecars(std::string& msl) {
    static constexpr const char* kSidecarPrefix =
        "appgl_ms_storage_read_sidecar_";
    static constexpr std::size_t kSidecarPrefixLen =
        sizeof("appgl_ms_storage_read_sidecar_") - 1u;

    std::vector<std::string> params;
    std::size_t pos = 0;
    while ((pos = msl.find(kSidecarPrefix, pos)) != std::string::npos) {
        std::uint32_t sourceSlot = 0;
        std::size_t afterSlot = 0;
        if (!parseUnsignedAfter(msl, pos + kSidecarPrefixLen,
                                sourceSlot, &afterSlot)) {
            pos += kSidecarPrefixLen;
            continue;
        }

        const std::string sidecarName =
            std::string(kSidecarPrefix) + std::to_string(sourceSlot);
        if (msl.find(" " + sidecarName + " [[texture(") != std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::string textureAttr =
            "[[texture(" + std::to_string(sourceSlot) + ")]]";
        const std::size_t attrPos = msl.find(textureAttr);
        if (attrPos == std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::size_t lineStart = msl.rfind('\n', attrPos);
        const std::size_t lineBegin =
            (lineStart == std::string::npos) ? 0 : lineStart + 1u;
        const std::size_t typeStart = msl.rfind("texture2d_ms", attrPos);
        if (typeStart == std::string::npos || typeStart < lineBegin) {
            pos = afterSlot;
            continue;
        }
        const std::size_t templateStart = msl.find('<', typeStart);
        const std::size_t templateEnd = msl.find('>', templateStart);
        if (templateStart == std::string::npos ||
            templateEnd == std::string::npos ||
            templateEnd > attrPos) {
            pos = afterSlot;
            continue;
        }

        const std::string templateArgs =
            msl.substr(templateStart + 1, templateEnd - templateStart - 1);
        const std::uint32_t sidecarSlot =
            sourceSlot + kMultisampleSampledSidecarTextureSlotOffset;
        appendUnique(params,
            ", texture2d_array<" + templateArgs + "> " + sidecarName +
            " [[texture(" + std::to_string(sidecarSlot) + ")]]");
        pos = afterSlot;
    }

    if (params.empty()) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::string insertion;
    for (const auto& param : params) {
        insertion += param;
    }
    msl.insert(paramEnd, insertion);
    return true;
}

// The sample_mask attribute names two different things in a fragment
// function: the coverage input (`uint gl_SampleMaskIn [[sample_mask]]`
// in the parameter list) and the coverage output (a `[[sample_mask]]`
// member of main0_out, SPIRV-Cross's gl_SampleMask). Only the output
// member is a gl_SampleMask write; a shader that merely reads
// gl_SampleMaskIn has none, and every consumer that keys on the
// attribute must look inside the output struct.
bool mslOutputHasSampleMask(const std::string& msl) {
    const std::size_t structPos = msl.find("struct main0_out");
    if (structPos == std::string::npos) {
        return false;
    }
    const std::size_t structEnd = msl.find("};", structPos);
    if (structEnd == std::string::npos) {
        return false;
    }
    const std::size_t attr = msl.find("[[sample_mask]]", structPos);
    return attr != std::string::npos && attr < structEnd;
}

bool injectFixedFunctionSampleMask(std::string& msl) {
    if (mslOutputHasSampleMask(msl)) {
        return false;
    }
    const std::string structNeedle = "struct main0_out";
    const std::size_t structPos = msl.find(structNeedle);
    if (structPos == std::string::npos) {
        return false;
    }
    const std::size_t bracePos = msl.find('{', structPos);
    const std::size_t structEnd = msl.find("};", bracePos);
    if (bracePos == std::string::npos || structEnd == std::string::npos) {
        return false;
    }
    const std::string returnPattern = "    return out;";
    if (msl.find(returnPattern) == std::string::npos) {
        return false;
    }

    msl.insert(structEnd, "    uint appgl_SampleMask [[sample_mask]];\n");

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::uint32_t sampleMaskSlot = chooseFreeBufferSlot(msl, 21u);
    const std::size_t paramBegin = msl.rfind('(', paramEnd);
    bool hasExistingParam = false;
    if (paramBegin != std::string::npos) {
        for (std::size_t i = paramBegin + 1; i < paramEnd; ++i) {
            if (!std::isspace(static_cast<unsigned char>(msl[i]))) {
                hasExistingParam = true;
                break;
            }
        }
    }
    msl.insert(paramEnd,
               std::string(hasExistingParam ? ", " : "") +
               "constant uint& appgl_SampleMask [[buffer(" +
               std::to_string(sampleMaskSlot) + ")]]");

    const std::string assignment =
        "    out.appgl_SampleMask = appgl_SampleMask;\n";
    std::string out;
    out.reserve(msl.size() + assignment.size());
    std::size_t pos = 0;
    while (pos < msl.size()) {
        const std::size_t idx = msl.find(returnPattern, pos);
        if (idx == std::string::npos) {
            out.append(msl, pos, std::string::npos);
            break;
        }
        out.append(msl, pos, idx - pos);
        out.append(assignment);
        out.append(returnPattern);
        pos = idx + returnPattern.size();
    }
    msl = std::move(out);
    return true;
}

bool injectGlNumSamplesParameter(std::string& msl) {
    if (msl.find("_RESERVED_IDENTIFIER_FIXUP_gl_NumSamples") != std::string::npos) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::size_t paramBegin = msl.rfind('(', paramEnd);
    bool hasExistingParam = false;
    if (paramBegin != std::string::npos) {
        for (std::size_t i = paramBegin + 1; i < paramEnd; ++i) {
            if (!std::isspace(static_cast<unsigned char>(msl[i]))) {
                hasExistingParam = true;
                break;
            }
        }
    }
    msl.insert(paramEnd,
               std::string(hasExistingParam ? ", " : "") +
               "constant int& _RESERVED_IDENTIFIER_FIXUP_gl_NumSamples [[buffer(0)]]");
    return true;
}

bool injectSparseSampledImageSidecars(std::string& msl) {
    static constexpr const char* kSidecarPrefix =
        "appgl_sparse_sampled_sidecar_";
    static constexpr std::size_t kSidecarPrefixLen =
        sizeof("appgl_sparse_sampled_sidecar_") - 1u;

    std::vector<std::string> params;
    std::size_t pos = 0;
    while ((pos = msl.find(kSidecarPrefix, pos)) != std::string::npos) {
        std::uint32_t sourceSlot = 0;
        std::size_t afterSlot = 0;
        if (!parseUnsignedAfter(msl, pos + kSidecarPrefixLen,
                                sourceSlot, &afterSlot)) {
            pos += kSidecarPrefixLen;
            continue;
        }

        const std::string sidecarName =
            std::string(kSidecarPrefix) + std::to_string(sourceSlot);
        if (msl.find(" " + sidecarName + " [[texture(") != std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::string textureAttr =
            "[[texture(" + std::to_string(sourceSlot) + ")]]";
        const std::size_t attrPos = msl.find(textureAttr);
        if (attrPos == std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::size_t lineStart = msl.rfind('\n', attrPos);
        const std::size_t lineBegin =
            (lineStart == std::string::npos) ? 0 : lineStart + 1u;
        const std::size_t typeStart = msl.rfind("texture", attrPos);
        if (typeStart == std::string::npos || typeStart < lineBegin) {
            pos = afterSlot;
            continue;
        }

        const std::size_t templateStart = msl.find('<', typeStart);
        const std::size_t templateEnd = msl.find('>', templateStart);
        if (templateStart == std::string::npos ||
            templateEnd == std::string::npos ||
            templateEnd > attrPos) {
            pos = afterSlot;
            continue;
        }

        const std::string textureType =
            msl.substr(typeStart, templateEnd - typeStart + 1u);
        const std::uint32_t sidecarSlot =
            sourceSlot + kMultisampleSampledSidecarTextureSlotOffset;
        appendUnique(params,
            ", " + textureType + " " + sidecarName +
            " [[texture(" + std::to_string(sidecarSlot) + ")]]");
        pos = afterSlot;
    }

    if (params.empty()) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::string insertion;
    for (const auto& param : params) {
        insertion += param;
    }
    msl.insert(paramEnd, insertion);
    return true;
}

bool injectMultisampleStorageImageSampleCounts(std::string& msl) {
    static constexpr const char* kSampleCountsName =
        "appgl_ms_storage_image_samples";
    static constexpr const char* kSampleCountsParam =
        "constant uint* appgl_ms_storage_image_samples";
    if (msl.find(kSampleCountsName) == std::string::npos ||
        msl.find(kSampleCountsParam) != std::string::npos) {
        return false;
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) return false;
    const std::uint32_t slot = chooseFreeBufferSlot(
        msl, kMultisampleStorageImageSampleCountsBufferSlot);

    const std::string param =
        ", constant uint* " + std::string(kSampleCountsName) +
        " [[buffer(" +
        std::to_string(slot) + ")]]";
    msl.insert(paramEnd, param);
    return true;
}

bool injectMultisampleStorageSparseResidencyTextures(std::string& msl) {
    static constexpr const char* kResidencyPrefix =
        "appgl_ms_storage_sparse_";
    static constexpr const char* kMarkerPrefix =
        "APPGL_MS_STORAGE_SPARSE_RESIDENCY_SLOT_";
    static constexpr std::size_t kMarkerPrefixLen =
        sizeof("APPGL_MS_STORAGE_SPARSE_RESIDENCY_SLOT_") - 1u;

    std::vector<std::string> params;
    std::size_t pos = 0;
    while ((pos = msl.find(kMarkerPrefix, pos)) != std::string::npos) {
        std::uint32_t sourceSlot = 0;
        std::size_t afterSlot = 0;
        if (!parseUnsignedAfter(msl, pos + kMarkerPrefixLen,
                                sourceSlot, &afterSlot)) {
            pos += kMarkerPrefixLen;
            continue;
        }

        bool arrayed = false;
        const std::string arrayToken = "_ARRAY_";
        const std::size_t arrayTokenPos = msl.find(arrayToken, afterSlot);
        if (arrayTokenPos != std::string::npos && arrayTokenPos - afterSlot < 16u) {
            const std::size_t valuePos = arrayTokenPos + arrayToken.size();
            arrayed = valuePos < msl.size() && msl[valuePos] == '1';
        }

        const std::string residencyName =
            std::string(kResidencyPrefix) + std::to_string(sourceSlot);
        if (msl.find(" " + residencyName + " [[texture(") != std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::string textureAttr =
            "[[texture(" + std::to_string(sourceSlot) + ")]]";
        const std::size_t attrPos = msl.find(textureAttr);
        if (attrPos == std::string::npos) {
            pos = afterSlot;
            continue;
        }

        const std::size_t lineStart = msl.rfind('\n', attrPos);
        const std::size_t lineBegin =
            (lineStart == std::string::npos) ? 0 : lineStart + 1u;
        const std::size_t typeStart = msl.rfind("texture2d_array", attrPos);
        if (typeStart == std::string::npos || typeStart < lineBegin) {
            pos = afterSlot;
            continue;
        }

        const std::size_t templateStart = msl.find('<', typeStart);
        const std::size_t templateEnd = msl.find('>', templateStart);
        if (templateStart == std::string::npos ||
            templateEnd == std::string::npos ||
            templateEnd > attrPos) {
            pos = afterSlot;
            continue;
        }

        std::string templateArgs =
            msl.substr(templateStart + 1, templateEnd - templateStart - 1);
        const std::size_t accessPos = templateArgs.find("access::");
        if (accessPos != std::string::npos) {
            const std::size_t accessEnd = templateArgs.find(',', accessPos);
            templateArgs.replace(accessPos,
                                 accessEnd == std::string::npos
                                     ? std::string::npos
                                     : accessEnd - accessPos,
                                 "access::read");
        }

        const std::uint32_t residencySlot =
            sourceSlot + kMultisampleStorageSparseResidencyTextureSlotOffset;
        const std::string nativeType =
            arrayed ? "texture2d_ms_array" : "texture2d_ms";
        appendUnique(params,
            ", " + nativeType + "<" + templateArgs + "> " +
            residencyName + " [[texture(" +
            std::to_string(residencySlot) + ")]]");
        pos = afterSlot;
    }

    if (params.empty()) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::string insertion;
    for (const auto& param : params) {
        insertion += param;
    }
    msl.insert(paramEnd, insertion);
    return true;
}

std::string trimCopy(const std::string& value) {
    std::size_t begin = 0;
    while (begin < value.size() &&
           std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    std::size_t end = value.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::vector<std::string> splitTopLevelCommas(const std::string& text) {
    std::vector<std::string> parts;
    std::size_t begin = 0;
    int parenDepth = 0;
    int bracketDepth = 0;
    int angleDepth = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '(') {
            ++parenDepth;
        } else if (ch == ')' && parenDepth > 0) {
            --parenDepth;
        } else if (ch == '[') {
            ++bracketDepth;
        } else if (ch == ']' && bracketDepth > 0) {
            --bracketDepth;
        } else if (ch == '<') {
            ++angleDepth;
        } else if (ch == '>' && angleDepth > 0) {
            --angleDepth;
        } else if (ch == ',' && parenDepth == 0 &&
                   bracketDepth == 0 && angleDepth == 0) {
            parts.push_back(trimCopy(text.substr(begin, i - begin)));
            begin = i + 1;
        }
    }
    parts.push_back(trimCopy(text.substr(begin)));
    return parts;
}

bool findMatchingParen(const std::string& text,
                       std::size_t open,
                       std::size_t& close) {
    if (open >= text.size() || text[open] != '(') {
        return false;
    }
    int depth = 1;
    for (std::size_t i = open + 1; i < text.size(); ++i) {
        if (text[i] == '(') {
            ++depth;
        } else if (text[i] == ')') {
            --depth;
            if (depth == 0) {
                close = i;
                return true;
            }
        }
    }
    return false;
}

struct MultisampleTextureVar {
    std::string name;
    std::uint32_t metalSlot = 0;
    bool arrayed = false;
};

std::vector<MultisampleTextureVar> collectMultisampleSampledTextureVars(
    const std::string& msl) {
    std::vector<MultisampleTextureVar> vars;
    std::set<std::pair<std::string, std::uint32_t>> seen;

    std::size_t attrPos = 0;
    while ((attrPos = msl.find("[[texture(", attrPos)) != std::string::npos) {
        std::size_t cursor = attrPos + std::strlen("[[texture(");
        std::uint32_t slot = 0;
        if (!parseUnsignedAfter(msl, cursor, slot, &cursor)) {
            attrPos += std::strlen("[[texture(");
            continue;
        }

        const std::size_t lineStart = msl.rfind('\n', attrPos);
        std::size_t segmentBegin =
            (lineStart == std::string::npos) ? 0 : lineStart + 1u;
        const std::size_t comma = msl.rfind(',', attrPos);
        if (comma != std::string::npos && comma >= segmentBegin) {
            segmentBegin = comma + 1u;
        }
        const std::size_t paren = msl.rfind('(', attrPos);
        if (paren != std::string::npos && paren >= segmentBegin) {
            segmentBegin = paren + 1u;
        }
        const std::size_t typeStart = msl.find("texture2d_ms", segmentBegin);
        if (typeStart == std::string::npos || typeStart > attrPos) {
            attrPos += std::strlen("[[texture(");
            continue;
        }

        const bool arrayed =
            msl.compare(typeStart,
                        std::strlen("texture2d_ms_array"),
                        "texture2d_ms_array") == 0;
        const std::size_t templateStart = msl.find('<', typeStart);
        const std::size_t templateEnd = msl.find('>', templateStart);
        if (templateStart == std::string::npos ||
            templateEnd == std::string::npos ||
            templateEnd > attrPos) {
            attrPos += std::strlen("[[texture(");
            continue;
        }

        const std::string templateArgs =
            msl.substr(templateStart + 1, templateEnd - templateStart - 1);
        if (templateArgs.find("access::") != std::string::npos) {
            attrPos += std::strlen("[[texture(");
            continue;
        }

        std::size_t nameStart = templateEnd + 1;
        while (nameStart < attrPos &&
               std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
            ++nameStart;
        }
        std::size_t nameEnd = nameStart;
        while (nameEnd < attrPos && isIdentifierChar(msl[nameEnd])) {
            ++nameEnd;
        }
        if (nameEnd > nameStart) {
            std::string name = msl.substr(nameStart, nameEnd - nameStart);
            if (seen.insert({name, slot}).second) {
                vars.push_back({std::move(name), slot, arrayed});
            }
        }
        attrPos += std::strlen("[[texture(");
    }

    return vars;
}

// A multisample texture cannot be uploaded — `glTexImage2DMultisample`
// allocates storage without data — so its content always arrives by
// rendering into it through a framebuffer. AppGL renders Metal-native
// (top-left origin) and synthesises a GL-convention `gl_FragCoord.y` in
// the fragment shader (`injectFragmentCoordYFixup`), so the staging draw
// writes the *correct* GL value into the *mirrored* Metal row: GL texel
// row y physically lives at Metal row H-1-y.
//
// Normalized sampling compensates for this elsewhere
// (`kTextureReductionModeSampleYFlipBit`), but that path is unreachable
// here on three counts — it is gated on the draw target being the default
// framebuffer, its target whitelist excludes multisample, and its
// `1.0f - coord.y` form cannot express a reflection in absolute texel
// space anyway. An integer `texelFetch` therefore needs its own
// compensation, which is what this helper is.
const char* const kMsFetchFlipYHelper = R"APPGL(
static inline uint2 _appgl_msFetchFlipY(uint2 c, uint h)
{
    return uint2(c.x, (h == 0u ? 0u : h - 1u) - c.y);
}

static inline int2 _appgl_msFetchFlipY(int2 c, uint h)
{
    return int2(c.x, int(h == 0u ? 0u : h - 1u) - c.y);
}
)APPGL";

bool rewriteMultisampleSampledImageReads(std::string& msl) {
    bool changed = false;
    const auto vars = collectMultisampleSampledTextureVars(msl);

    for (const auto& var : vars) {
        const std::string sidecarName =
            "appgl_ms_sampled_sidecar_" + std::to_string(var.metalSlot);
        const std::string sampleCount =
            "appgl_ms_storage_image_samples[" +
            std::to_string(var.metalSlot) + "]";
        const std::string needle = var.name + ".read(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            const std::size_t open = pos + needle.size() - 1u;
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }

            const std::string original = msl.substr(pos, close - pos + 1u);
            const auto args =
                splitTopLevelCommas(msl.substr(open + 1u, close - open - 1u));
            std::string sidecarRead;
            if (!var.arrayed && args.size() >= 2u) {
                sidecarRead =
                    sidecarName + ".read(" + args[0] + ", uint(" +
                    args[1] + "))";
            } else if (var.arrayed && args.size() >= 3u) {
                sidecarRead =
                    sidecarName + ".read(" + args[0] + ", (uint(" +
                    args[1] + ") * max(" + sampleCount +
                    ", 1u) + uint(" + args[2] + ")))";
            } else {
                pos = close + 1u;
                continue;
            }

            // Compensate the framebuffer write orientation on the direct
            // read of the real multisample texture. Only this branch is
            // touched: the sidecar serves storage images, which may be
            // written by compute and never rasterised at all.
            const std::string flippedCoord =
                "_appgl_msFetchFlipY(" + args[0] + ", " +
                var.name + ".get_height())";
            const std::string flippedOriginal =
                var.arrayed
                    ? (var.name + ".read(" + flippedCoord + ", " +
                       args[1] + ", " + args[2] + ")")
                    : (var.name + ".read(" + flippedCoord + ", " +
                       args[1] + ")");

            const std::string replacement =
                "((" + sampleCount + " == 0u) ? " +
                flippedOriginal + " : " + sidecarRead + ")";
            msl.replace(pos, original.size(), replacement);
            pos += replacement.size();
            changed = true;
        }
    }

    // Helpers precede the entry point in SPIRV-Cross emission, and the
    // vertex path reads through `appgl_LegacyClipMain`, so anchoring on
    // the entry point would place this after a call site.
    if (changed) {
        const std::string usingNeedle = "using namespace metal;\n";
        const std::size_t anchor = msl.find(usingNeedle);
        if (anchor != std::string::npos) {
            msl.insert(anchor + usingNeedle.size(), kMsFetchFlipYHelper);
        }
    }

    return changed;
}

bool findMatchingBracket(const std::string& text,
                         std::size_t open,
                         std::size_t& close) {
    if (open >= text.size() || text[open] != '[') {
        return false;
    }
    int depth = 1;
    for (std::size_t i = open + 1; i < text.size(); ++i) {
        if (text[i] == '[') {
            ++depth;
        } else if (text[i] == ']') {
            --depth;
            if (depth == 0) {
                close = i;
                return true;
            }
        }
    }
    return false;
}

bool parseDecimalUInt(const std::string& text,
                      std::size_t& cursor,
                      std::uint32_t& value) {
    if (cursor >= text.size() ||
        !std::isdigit(static_cast<unsigned char>(text[cursor]))) {
        return false;
    }
    std::uint32_t parsed = 0;
    while (cursor < text.size() &&
           std::isdigit(static_cast<unsigned char>(text[cursor]))) {
        parsed = parsed * 10u +
            static_cast<std::uint32_t>(text[cursor] - '0');
        ++cursor;
    }
    value = parsed;
    return true;
}

void skipWhitespace(const std::string& text,
                    std::size_t& cursor,
                    std::size_t end = std::string::npos) {
    if (end == std::string::npos || end > text.size()) {
        end = text.size();
    }
    while (cursor < end &&
           std::isspace(static_cast<unsigned char>(text[cursor]))) {
        ++cursor;
    }
}

bool collapseOversizedDirectSamplerArrays(std::string& msl) {
    struct SamplerArray {
        std::string name;
        std::uint32_t size = 0;
    };
    std::vector<SamplerArray> collapsed;
    bool changed = false;
    static constexpr const char* kNeedle = "array<sampler,";
    static constexpr std::size_t kNeedleLen = sizeof("array<sampler,") - 1u;

    std::size_t pos = 0;
    while ((pos = msl.find(kNeedle, pos)) != std::string::npos) {
        std::size_t cursor = pos + kNeedleLen;
        skipWhitespace(msl, cursor);
        std::uint32_t arraySize = 0;
        if (!parseDecimalUInt(msl, cursor, arraySize)) {
            pos += kNeedleLen;
            continue;
        }
        skipWhitespace(msl, cursor);
        if (cursor >= msl.size() || msl[cursor] != '>') {
            pos += kNeedleLen;
            continue;
        }
        const std::size_t typeEnd = cursor + 1;
        std::size_t nameBegin = typeEnd;
        skipWhitespace(msl, nameBegin);
        std::size_t nameEnd = nameBegin;
        while (nameEnd < msl.size() && isIdentifierChar(msl[nameEnd])) {
            ++nameEnd;
        }
        if (nameEnd == nameBegin) {
            pos = typeEnd;
            continue;
        }

        const std::size_t lineEnd = msl.find('\n', nameEnd);
        const std::size_t searchEnd =
            lineEnd == std::string::npos ? msl.size() : lineEnd;
        const std::size_t samplerAttr = msl.find("[[sampler(", nameEnd);
        if (samplerAttr == std::string::npos || samplerAttr > searchEnd) {
            pos = typeEnd;
            continue;
        }
        cursor = samplerAttr + std::strlen("[[sampler(");
        std::uint32_t samplerSlot = 0;
        if (!parseDecimalUInt(msl, cursor, samplerSlot)) {
            pos = typeEnd;
            continue;
        }

        if (samplerSlot + arraySize <= kMaxDirectMetalSamplerSlots) {
            pos = typeEnd;
            continue;
        }

        const std::string name = msl.substr(nameBegin, nameEnd - nameBegin);
        msl.replace(pos, typeEnd - pos, "sampler");
        collapsed.push_back({name, arraySize});
        pos += std::strlen("sampler");
        changed = true;
    }

    std::sort(collapsed.begin(), collapsed.end(),
              [](const SamplerArray& a, const SamplerArray& b) {
                  return a.name < b.name;
              });
    collapsed.erase(
        std::unique(collapsed.begin(), collapsed.end(),
                    [](const SamplerArray& a, const SamplerArray& b) {
                        return a.name == b.name;
                    }),
        collapsed.end());

    // A helper function that reads the array receives it as a reference
    // parameter of the array's own name and size, `thread const
    // array<sampler, N>& name`: SPIRV-Cross passes a resource that a helper
    // reads to it under the resource's name. The entry point passes the one
    // sampler declared above, and the indices on the name are dropped below
    // in every function, so the parameter takes the element type, `thread
    // const sampler& name`. A parameter of another size is another variable
    // and keeps its type.
    for (const auto& sampler : collapsed) {
        pos = 0;
        while ((pos = msl.find(kNeedle, pos)) != std::string::npos) {
            std::size_t cursor = pos + kNeedleLen;
            skipWhitespace(msl, cursor);
            std::uint32_t arraySize = 0;
            if (!parseDecimalUInt(msl, cursor, arraySize)) {
                pos += kNeedleLen;
                continue;
            }
            skipWhitespace(msl, cursor);
            if (cursor >= msl.size() || msl[cursor] != '>') {
                pos += kNeedleLen;
                continue;
            }
            const std::size_t typeEnd = cursor + 1;
            std::size_t nameBegin = typeEnd;
            skipWhitespace(msl, nameBegin);
            if (nameBegin >= msl.size() || msl[nameBegin] != '&') {
                pos = typeEnd;
                continue;
            }
            ++nameBegin;
            skipWhitespace(msl, nameBegin);
            std::size_t nameEnd = nameBegin;
            while (nameEnd < msl.size() && isIdentifierChar(msl[nameEnd])) {
                ++nameEnd;
            }
            if (arraySize != sampler.size ||
                msl.compare(nameBegin, nameEnd - nameBegin,
                            sampler.name) != 0) {
                pos = typeEnd;
                continue;
            }
            msl.replace(pos, typeEnd - pos, "sampler");
            pos += std::strlen("sampler");
            changed = true;
        }
    }

    for (const auto& sampler : collapsed) {
        pos = 0;
        while ((pos = msl.find(sampler.name, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += sampler.name.size();
                continue;
            }
            const std::size_t afterName = pos + sampler.name.size();
            if (afterName < msl.size() && isIdentifierChar(msl[afterName])) {
                pos = afterName;
                continue;
            }
            std::size_t bracket = afterName;
            skipWhitespace(msl, bracket);
            if (bracket >= msl.size() || msl[bracket] != '[' ||
                (bracket + 1 < msl.size() && msl[bracket + 1] == '[')) {
                pos = afterName;
                continue;
            }
            std::size_t close = std::string::npos;
            if (!findMatchingBracket(msl, bracket, close)) {
                pos = afterName;
                continue;
            }
            msl.erase(afterName, close - afterName + 1);
            pos = afterName;
            changed = true;
        }
    }

    return changed;
}

// SPIRV-Cross can lower image1DArray atomics to `atomic_ptr[int2(...)]`.
// Metal only accepts scalar pointer subscripts, so linearize those vector
// coordinates through the same helper macros used for 2D/3D image atomics.
bool rewriteVectorImageAtomicBufferSubscripts(std::string& msl) {
    bool changed = false;
    static constexpr const char* kSuffix = "_atomic";
    static constexpr std::size_t kSuffixLen =
        sizeof("_atomic") - 1u;

    std::size_t pos = 0;
    while ((pos = msl.find("_atomic[", pos)) != std::string::npos) {
        std::size_t nameStart = pos;
        while (nameStart > 0 && isIdentifierChar(msl[nameStart - 1])) {
            --nameStart;
        }
        const std::size_t nameEnd = pos + kSuffixLen;
        if (nameStart >= pos || nameEnd >= msl.size() || msl[nameEnd] != '[') {
            pos = nameEnd + 1;
            continue;
        }

        const std::string atomicName =
            msl.substr(nameStart, nameEnd - nameStart);
        if (atomicName.size() <= kSuffixLen) {
            pos = nameEnd + 1;
            continue;
        }
        const std::string imageName =
            atomicName.substr(0, atomicName.size() - kSuffixLen);
        if (msl.find(" " + imageName + " [[texture(") == std::string::npos) {
            pos = nameEnd + 1;
            continue;
        }

        std::size_t close = std::string::npos;
        if (!findMatchingBracket(msl, nameEnd, close)) {
            pos = nameEnd + 1;
            continue;
        }
        const std::string indexExpr =
            trimCopy(msl.substr(nameEnd + 1, close - nameEnd - 1));
        const bool vector2Index =
            indexExpr.rfind("int2(", 0) == 0 ||
            indexExpr.rfind("uint2(", 0) == 0;
        const bool vector3Index =
            indexExpr.rfind("int3(", 0) == 0 ||
            indexExpr.rfind("uint3(", 0) == 0;
        if (!vector2Index && !vector3Index) {
            pos = close + 1;
            continue;
        }

        const char* helper = vector2Index
            ? "spvImage2DAtomicCoord("
            : "spvImage3DAtomicCoord(";
        const std::string replacement =
            std::string(helper) + indexExpr + ", " + imageName + ")";
        msl.replace(nameEnd + 1, close - nameEnd - 1, replacement);
        pos = nameEnd + 1 + replacement.size();
        changed = true;
    }
    return changed;
}

// Texel-buffer storage images with atomics are backed by one MTLBuffer.
// Keep imageLoad coherent with imageAtomic* by reading that buffer sidecar,
// not Metal's texture view alias, inside the same dispatch.
bool rewriteTexelBufferImageAtomicReads(std::string& msl) {
    bool changed = false;
    static constexpr const char* kReadNeedle =
        ".read(spvTexelBufferCoord(";
    static constexpr const char* kCoordFn = "spvTexelBufferCoord";

    auto atomicTypeForName = [&](const std::string& atomicName) -> std::string {
        std::size_t pos = 0;
        while ((pos = msl.find(atomicName + " [[buffer(", pos)) !=
               std::string::npos) {
            const std::size_t lineStart =
                msl.rfind('\n', pos) == std::string::npos
                    ? 0
                    : msl.rfind('\n', pos) + 1;
            const std::string line = msl.substr(lineStart, pos - lineStart);
            if (line.find("atomic_uint") != std::string::npos) {
                return "atomic_uint";
            }
            if (line.find("atomic_int") != std::string::npos) {
                return "atomic_int";
            }
            pos += atomicName.size();
        }
        return {};
    };

    std::size_t pos = 0;
    while ((pos = msl.find(kReadNeedle, pos)) != std::string::npos) {
        std::size_t nameStart = pos;
        while (nameStart > 0 && isIdentifierChar(msl[nameStart - 1])) {
            --nameStart;
        }
        if (nameStart == pos) {
            pos += std::strlen(kReadNeedle);
            continue;
        }
        const std::string imageName = msl.substr(nameStart, pos - nameStart);
        const std::string atomicName = imageName + "_atomic";
        const std::string atomicType = atomicTypeForName(atomicName);
        if (atomicType.empty()) {
            pos += std::strlen(kReadNeedle);
            continue;
        }

        const std::size_t readOpen = pos + std::strlen(".read");
        std::size_t readClose = std::string::npos;
        if (!findMatchingParen(msl, readOpen, readClose)) {
            pos += std::strlen(kReadNeedle);
            continue;
        }
        const std::size_t coordFn = msl.find(kCoordFn, readOpen);
        if (coordFn == std::string::npos || coordFn > readClose) {
            pos = readClose + 1;
            continue;
        }
        const std::size_t coordOpen = coordFn + std::strlen(kCoordFn);
        std::size_t coordClose = std::string::npos;
        if (!findMatchingParen(msl, coordOpen, coordClose) ||
            coordClose > readClose) {
            pos = readClose + 1;
            continue;
        }
        std::size_t component = readClose + 1;
        skipWhitespace(msl, component);
        if (component + 2 > msl.size() ||
            msl[component] != '.' || msl[component + 1] != 'x') {
            pos = readClose + 1;
            continue;
        }

        const std::string indexExpr =
            trimCopy(msl.substr(coordOpen + 1, coordClose - coordOpen - 1));
        const std::string replacement =
            "atomic_load_explicit((volatile device " + atomicType + "*)&" +
            atomicName + "[" + indexExpr + "], memory_order_relaxed)";
        const std::size_t replaceEnd = component + 2;
        msl.replace(nameStart, replaceEnd - nameStart, replacement);
        pos = nameStart + replacement.size();
        changed = true;
    }
    return changed;
}

// Where the name of a texture argument or parameter begins after its texture
// type, whose closing '>' is at typeEnd: past the spaces, and for an array of
// textures, `array<texturecube<T, A>, N> name` (a helper's parameter
// `array<...>& name`), past the array's closing '>' and the reference too.
// Searched below limit.
std::size_t textureNameStartAfterType(const std::string& msl,
                                      std::size_t typeEnd,
                                      std::size_t limit) {
    std::size_t pos = typeEnd + 1;
    while (pos < limit &&
           std::isspace(static_cast<unsigned char>(msl[pos]))) {
        ++pos;
    }
    if (pos < limit && msl[pos] == ',') {
        const std::size_t arrayClose = msl.find('>', pos);
        if (arrayClose == std::string::npos || arrayClose >= limit) {
            return pos;
        }
        pos = arrayClose + 1;
        while (pos < limit &&
               (msl[pos] == '&' ||
                std::isspace(static_cast<unsigned char>(msl[pos])))) {
            ++pos;
        }
    }
    return pos;
}

// Metal accepts cube-array textures for sampling, but storage-image writes are
// reliable through a 2D-array view. Rewrite SPIRV-Cross's generated accessors
// from (coord, face, cube) to (coord, cube * 6 + face) for those image params.
std::string cubeArrayLayerExpression(const std::string& faceExpr,
                                     const std::string& arrayExpr) {
    const std::string face = trimCopy(faceExpr);
    const std::string array = trimCopy(arrayExpr);
    auto prefixBefore = [](const std::string& s, const char* token) {
        const std::size_t pos = s.find(token);
        return pos == std::string::npos
            ? std::string()
            : trimCopy(s.substr(0, pos));
    };

    std::string facePrefix = prefixBefore(face, "% 6u");
    if (facePrefix.empty()) {
        facePrefix = prefixBefore(face, "% 6");
    }
    std::string arrayPrefix = prefixBefore(array, "/ 6u");
    if (arrayPrefix.empty()) {
        arrayPrefix = prefixBefore(array, "/ 6");
    }
    if (!facePrefix.empty() && facePrefix == arrayPrefix) {
        return facePrefix;
    }

    return "(" + face + " + (" + array + ") * 6u)";
}

bool retargetCubeArrayStorageImagesAs2DArray(
    std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots) {
    std::vector<std::string> variableNames;
    std::unordered_set<std::string> variableNameSet;
    bool changed = false;
    auto retargetAtTextureAttr = [&](std::size_t search,
                                     bool requireAccessQualifier) {
        const std::size_t typePos = msl.rfind("texturecube_array<", search);
        if (typePos == std::string::npos) {
            return;
        }
        const std::size_t typeEnd = msl.find('>', typePos);
        if (typeEnd == std::string::npos || typeEnd > search) {
            return;
        }
        const bool hasAccessQualifier = msl.find("access::", typePos) < typeEnd;
        if (requireAccessQualifier && !hasAccessQualifier) {
            return;
        }
        std::size_t nameStart = textureNameStartAfterType(msl, typeEnd, search);
        std::size_t nameEnd = nameStart;
        while (nameEnd < search && isIdentifierChar(msl[nameEnd])) {
            ++nameEnd;
        }
        if (nameStart >= search || nameEnd <= nameStart) {
            return;
        }
        const std::string variableName =
            msl.substr(nameStart, nameEnd - nameStart);
        if (variableNameSet.insert(variableName).second) {
            variableNames.push_back(variableName);
        }
        msl.replace(typePos,
                    std::strlen("texturecube_array"),
                    "texture2d_array");
        changed = true;
    };

    for (std::uint32_t slot : metalTextureSlots) {
        const std::string attr = "[[texture(" + std::to_string(slot) + ")]]";
        std::size_t search = 0;
        while ((search = msl.find(attr, search)) != std::string::npos) {
            retargetAtTextureAttr(search, false);
            search += attr.size();
        }
    }
    if (metalTextureSlots.empty()) {
        std::size_t typePos = 0;
        while ((typePos = msl.find("texturecube_array<", typePos)) !=
               std::string::npos) {
            const std::size_t attrPos = msl.find("[[texture(", typePos);
            if (attrPos != std::string::npos) {
                const std::size_t attrEnd = msl.find(")]]", attrPos);
                if (attrEnd != std::string::npos) {
                    retargetAtTextureAttr(attrPos, true);
                }
            }
            typePos += std::strlen("texturecube_array");
        }
    }

    auto retargetVariableDeclarations = [&](const std::string& varName) {
        std::size_t typePos = 0;
        while ((typePos = msl.find("texturecube_array<", typePos)) !=
               std::string::npos) {
            const std::size_t typeEnd = msl.find('>', typePos);
            if (typeEnd == std::string::npos) {
                break;
            }
            const std::size_t nameStart =
                textureNameStartAfterType(msl, typeEnd, msl.size());
            const std::size_t nameEnd = nameStart + varName.size();
            if (nameEnd <= msl.size() &&
                msl.compare(nameStart, varName.size(), varName) == 0 &&
                (nameEnd == msl.size() || !isIdentifierChar(msl[nameEnd]))) {
                msl.replace(typePos,
                            std::strlen("texturecube_array"),
                            "texture2d_array");
                typePos += std::strlen("texture2d_array");
                changed = true;
            } else {
                typePos += std::strlen("texturecube_array");
            }
        }
    };
    auto rewriteAccessor = [&](const std::string& varName,
                               const char* accessor,
                               std::size_t expectedArgs) {
        const std::string needle = varName + "." + accessor + "(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            const std::size_t open = pos + needle.size() - 1;
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }
            std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            if (args.size() != expectedArgs) {
                pos = close + 1;
                continue;
            }
            std::string replacement = varName + "." + accessor + "(";
            if (expectedArgs == 4) {
                replacement += args[0] + ", " + args[1] + ", " +
                    cubeArrayLayerExpression(args[2], args[3]) + ")";
            } else {
                replacement += args[0] + ", " +
                    cubeArrayLayerExpression(args[1], args[2]) + ")";
            }
            msl.replace(pos, close + 1 - pos, replacement);
            pos += replacement.size();
            changed = true;
        }
        // An element of an array of cube-array images:
        // `name[index].accessor(`.
        const std::string element = varName + "[";
        const std::string call = std::string(".") + accessor + "(";
        pos = 0;
        while ((pos = msl.find(element, pos)) != std::string::npos) {
            std::size_t bracketClose = std::string::npos;
            if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                !findMatchingBracket(msl, pos + varName.size(),
                                     bracketClose) ||
                msl.compare(bracketClose + 1, call.size(), call) != 0) {
                pos += element.size();
                continue;
            }
            const std::string object =
                msl.substr(pos, bracketClose + 1 - pos);
            const std::size_t open = bracketClose + call.size();
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }
            std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            if (args.size() != expectedArgs) {
                pos = close + 1;
                continue;
            }
            std::string replacement = object + call;
            if (expectedArgs == 4) {
                replacement += args[0] + ", " + args[1] + ", " +
                    cubeArrayLayerExpression(args[2], args[3]) + ")";
            } else {
                replacement += args[0] + ", " +
                    cubeArrayLayerExpression(args[1], args[2]) + ")";
            }
            msl.replace(pos, close + 1 - pos, replacement);
            pos += replacement.size();
            changed = true;
        }
    };
    auto rewriteArraySize = [&](const std::string& varName) {
        const std::string needle = varName + ".get_array_size()";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += needle.size();
                continue;
            }
            std::size_t suffix = pos + needle.size();
            while (suffix < msl.size() &&
                   std::isspace(static_cast<unsigned char>(msl[suffix]))) {
                ++suffix;
            }
            if (suffix < msl.size() && msl[suffix] == ')') {
                ++suffix;
                while (suffix < msl.size() &&
                       std::isspace(static_cast<unsigned char>(msl[suffix]))) {
                    ++suffix;
                }
            }
            if (msl.compare(suffix, 4, "/ 6") == 0) {
                pos += needle.size();
                continue;
            }
            const std::string replacement = "(" + needle + " / 6u)";
            msl.replace(pos, needle.size(), replacement);
            pos += replacement.size();
            changed = true;
        }
        // An element of an array of cube-array images.
        const std::string element = varName + "[";
        const std::string sizeCall = ".get_array_size()";
        pos = 0;
        while ((pos = msl.find(element, pos)) != std::string::npos) {
            std::size_t bracketClose = std::string::npos;
            if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                !findMatchingBracket(msl, pos + varName.size(),
                                     bracketClose) ||
                msl.compare(bracketClose + 1, sizeCall.size(), sizeCall) != 0) {
                pos += element.size();
                continue;
            }
            const std::size_t callEnd = bracketClose + 1 + sizeCall.size();
            std::size_t suffix = callEnd;
            while (suffix < msl.size() &&
                   std::isspace(static_cast<unsigned char>(msl[suffix]))) {
                ++suffix;
            }
            if (suffix < msl.size() && msl[suffix] == ')') {
                ++suffix;
                while (suffix < msl.size() &&
                       std::isspace(static_cast<unsigned char>(msl[suffix]))) {
                    ++suffix;
                }
            }
            if (msl.compare(suffix, 4, "/ 6") == 0) {
                pos = callEnd;
                continue;
            }
            const std::string replacement =
                "(" + msl.substr(pos, callEnd - pos) + " / 6u)";
            msl.replace(pos, callEnd - pos, replacement);
            pos += replacement.size();
            changed = true;
        }
    };

    for (const auto& name : variableNames) {
        retargetVariableDeclarations(name);
        rewriteAccessor(name, "write", 4);
        rewriteAccessor(name, "read", 3);
        // SPIRV-Cross routes compute-stage storage-image reads of a cube /
        // cube-array image through its sparse-residency wrapper
        // (spirv_msl.cpp appgl_sparse_storage_image_read, DimCube arm added by
        // fork commit a9b6fa8e), which emits `.sparse_read(` instead of
        // `.read(`. Without this line the (coord, face, cube) triple survives
        // into the texture2d_array view, where argument 2 is the array slice
        // and argument 3 is the LOD -- correct only while cube == 0, i.e. every
        // layer from 6 upward reads the wrong slice at the wrong level
        // (KHR-GL46.texture_cube_map_array.image_op_compute_sh, layer[6]).
        rewriteAccessor(name, "sparse_read", 3);
        rewriteArraySize(name);
    }

    return changed;
}

bool retargetCubeStorageImagesAs2DArray(
    std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots) {
    std::vector<std::string> variableNames;
    std::unordered_set<std::string> variableNameSet;
    bool changed = false;
    auto retargetAtTextureAttr = [&](std::size_t search,
                                     bool requireAccessQualifier) {
        const std::size_t typePos = msl.rfind("texturecube<", search);
        if (typePos == std::string::npos) {
            return;
        }
        const std::size_t typeEnd = msl.find('>', typePos);
        if (typeEnd == std::string::npos || typeEnd > search) {
            return;
        }
        const bool hasAccessQualifier = msl.find("access::", typePos) < typeEnd;
        if (requireAccessQualifier && !hasAccessQualifier) {
            return;
        }
        std::size_t nameStart = textureNameStartAfterType(msl, typeEnd, search);
        std::size_t nameEnd = nameStart;
        while (nameEnd < search && isIdentifierChar(msl[nameEnd])) {
            ++nameEnd;
        }
        if (nameStart >= search || nameEnd <= nameStart) {
            return;
        }
        const std::string variableName =
            msl.substr(nameStart, nameEnd - nameStart);
        if (variableNameSet.insert(variableName).second) {
            variableNames.push_back(variableName);
        }
        msl.replace(typePos, std::strlen("texturecube"), "texture2d_array");
        changed = true;
    };

    for (std::uint32_t slot : metalTextureSlots) {
        const std::string attr = "[[texture(" + std::to_string(slot) + ")]]";
        std::size_t search = 0;
        while ((search = msl.find(attr, search)) != std::string::npos) {
            retargetAtTextureAttr(search, false);
            search += attr.size();
        }
    }
    if (metalTextureSlots.empty()) {
        std::size_t typePos = 0;
        while ((typePos = msl.find("texturecube<", typePos)) !=
               std::string::npos) {
            const std::size_t attrPos = msl.find("[[texture(", typePos);
            if (attrPos != std::string::npos) {
                const std::size_t attrEnd = msl.find(")]]", attrPos);
                if (attrEnd != std::string::npos) {
                    retargetAtTextureAttr(attrPos, true);
                }
            }
            typePos += std::strlen("texturecube");
        }
    }

    auto retargetVariableDeclarations = [&](const std::string& varName) {
        std::size_t typePos = 0;
        while ((typePos = msl.find("texturecube<", typePos)) !=
               std::string::npos) {
            const std::size_t typeEnd = msl.find('>', typePos);
            if (typeEnd == std::string::npos) {
                break;
            }
            const std::size_t nameStart =
                textureNameStartAfterType(msl, typeEnd, msl.size());
            const std::size_t nameEnd = nameStart + varName.size();
            if (nameEnd <= msl.size() &&
                msl.compare(nameStart, varName.size(), varName) == 0 &&
                (nameEnd == msl.size() || !isIdentifierChar(msl[nameEnd]))) {
                msl.replace(typePos,
                            std::strlen("texturecube"),
                            "texture2d_array");
                typePos += std::strlen("texture2d_array");
                changed = true;
            } else {
                typePos += std::strlen("texturecube");
            }
        }
    };

    for (const auto& name : variableNames) {
        retargetVariableDeclarations(name);
    }

    return changed;
}

std::vector<std::pair<std::string, std::uint32_t>>
collectTextureVariableSlotsForMetalSlots(
    const std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots,
    const char* typePrefix) {
    std::vector<std::pair<std::string, std::uint32_t>> variableSlots;
    std::set<std::pair<std::string, std::uint32_t>> seen;

    auto collectAtAttr = [&](const std::string& attr,
                             std::uint32_t metalSlot) {
        std::size_t search = 0;
        while ((search = msl.find(attr, search)) != std::string::npos) {
            const std::size_t lineStart = msl.rfind('\n', search);
            const std::size_t lineBegin =
                (lineStart == std::string::npos) ? 0 : lineStart + 1u;
            std::size_t segmentBegin = lineBegin;
            {
                // The parameter starts after the last ',' or '(' at template
                // depth 0: a type such as texture2d_array<float, access::read>
                // carries a comma of its own, which must not cut the type off.
                int depth = 0;
                for (std::size_t p = search; p > lineBegin; --p) {
                    const char ch = msl[p - 1];
                    if (ch == '>') {
                        ++depth;
                    } else if (ch == '<') {
                        if (depth > 0) --depth;
                    } else if (depth == 0 && (ch == ',' || ch == '(')) {
                        segmentBegin = p;
                        break;
                    }
                }
            }
            const std::size_t typePos = msl.find(typePrefix, segmentBegin);
            if (typePos == std::string::npos || typePos > search) {
                search += attr.size();
                continue;
            }
            if (typePos > 0 && isIdentifierChar(msl[typePos - 1])) {
                search += attr.size();
                continue;
            }
            const std::size_t typeTemplate = msl.find('<', typePos);
            if (typeTemplate == std::string::npos || typeTemplate > search) {
                search += attr.size();
                continue;
            }
            const std::size_t typeEnd = msl.find('>', typeTemplate);
            if (typeEnd == std::string::npos || typeEnd > search) {
                search += attr.size();
                continue;
            }
            std::size_t nameStart = typeEnd + 1;
            while (nameStart < search &&
                   std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                ++nameStart;
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < search && isIdentifierChar(msl[nameEnd])) {
                ++nameEnd;
            }
            if (nameEnd > nameStart) {
                std::string name = msl.substr(nameStart, nameEnd - nameStart);
                if (seen.insert({name, metalSlot}).second) {
                    variableSlots.push_back({std::move(name), metalSlot});
                }
            }
            search += attr.size();
        }
    };

    for (std::uint32_t slot : metalTextureSlots) {
        collectAtAttr("[[texture(" + std::to_string(slot) + ")]]", slot);
        collectAtAttr("[[id(" + std::to_string(slot) + ")]]", slot);
    }

    return variableSlots;
}

// An arrayed multisample companion (MultisampleStorageImageEmulation.mm)
// keeps a layer's samples in consecutive slices or, above the slices a
// Metal array texture holds, in consecutive columns of one slice. With c
// columns (1, or the sample count; max(c, 1) is passed in) sample s of
// texel (x, y) of layer l is at (x * c + s % c, y) of slice
// l * (samples / c) + s / c; one column is the slice addressing of before.
std::string multisampleCompanionCoord(const std::string& coord,
                                      const std::string& sample,
                                      const std::string& columns) {
    return "uint2(uint2(" + coord + ").x * " + columns + " + uint(" +
        sample + ") % " + columns + ", uint2(" + coord + ").y)";
}

std::string multisampleCompanionSlice(const std::string& layer,
                                      const std::string& sample,
                                      const std::string& sampleCount,
                                      const std::string& columns) {
    return "(uint(" + layer + ") * (" + sampleCount + " / " + columns +
        ") + uint(" + sample + ") / " + columns + ")";
}

bool rewriteMultisampleStorageImageWritesToSidecars(
    std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots,
    const std::vector<std::uint32_t>& arrayMetalTextureSlots) {
    struct StorageMSVar {
        std::string name;
        std::uint32_t metalSlot = 0;
        bool arrayed = false;
        // An array of images (its elements take consecutive slots).
        bool elementArray = false;
    };
    std::vector<StorageMSVar> variables;
    std::set<std::pair<std::string, std::uint32_t>> seen;
    const std::set<std::uint32_t> arraySlots(
        arrayMetalTextureSlots.begin(), arrayMetalTextureSlots.end());
    bool changed = false;

    auto collectAndRetargetAtAttr =
        [&](const std::string& attr, std::uint32_t metalSlot) {
        std::size_t search = 0;
        while ((search = msl.find(attr, search)) != std::string::npos) {
            const std::size_t lineStart = msl.rfind('\n', search);
            const std::size_t lineBegin =
                (lineStart == std::string::npos) ? 0 : lineStart + 1u;
            auto validTypePos = [&](std::size_t pos,
                                    std::size_t len) -> bool {
                return pos != std::string::npos &&
                    pos >= lineBegin &&
                    pos < search &&
                    (pos == 0 || !isIdentifierChar(msl[pos - 1])) &&
                    (pos + len >= msl.size() ||
                     !isIdentifierChar(msl[pos + len]));
            };
            std::size_t typePos = std::string::npos;
            bool arrayedByType = false;
            const std::size_t arrayTypeLen =
                std::strlen("texture2d_ms_array");
            const std::size_t plainTypeLen = std::strlen("texture2d_ms");
            const std::size_t arrayTypePos =
                msl.rfind("texture2d_ms_array", search);
            if (validTypePos(arrayTypePos, arrayTypeLen)) {
                typePos = arrayTypePos;
                arrayedByType = true;
            }
            const std::size_t plainTypePos =
                msl.rfind("texture2d_ms", search);
            if (validTypePos(plainTypePos, plainTypeLen) &&
                (typePos == std::string::npos || plainTypePos > typePos)) {
                typePos = plainTypePos;
                arrayedByType = false;
            }
            if (typePos == std::string::npos) {
                search += attr.size();
                continue;
            }
            const bool arrayed =
                arrayedByType ||
                arraySlots.find(metalSlot) != arraySlots.end();
            const std::size_t typeNameLen = arrayed
                ? arrayTypeLen
                : plainTypeLen;
            const std::size_t typeTemplate = msl.find('<', typePos);
            if (typeTemplate == std::string::npos || typeTemplate > search) {
                search += attr.size();
                continue;
            }
            const std::size_t typeEnd = msl.find('>', typeTemplate);
            if (typeEnd == std::string::npos || typeEnd > search) {
                search += attr.size();
                continue;
            }
            const bool writable =
                msl.find("access::write", typeTemplate) < typeEnd ||
                msl.find("access::read_write", typeTemplate) < typeEnd;
            if (!writable) {
                search += attr.size();
                continue;
            }

            std::size_t nameStart = typeEnd + 1;
            while (nameStart < search &&
                   std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                ++nameStart;
            }
            // An array of images, `array<texture2d_ms<T, A>, N> name`: the
            // name follows the array's closing bracket.
            bool elementArray = false;
            if (nameStart < search && msl[nameStart] == ',') {
                const std::size_t arrayClose = msl.find('>', nameStart);
                if (arrayClose != std::string::npos && arrayClose < search) {
                    nameStart = arrayClose + 1;
                    while (nameStart < search &&
                           std::isspace(static_cast<unsigned char>(
                               msl[nameStart]))) {
                        ++nameStart;
                    }
                    elementArray = true;
                }
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < search && isIdentifierChar(msl[nameEnd])) {
                ++nameEnd;
            }
            if (nameEnd > nameStart) {
                std::string name = msl.substr(nameStart, nameEnd - nameStart);
                if (seen.insert({name, metalSlot}).second) {
                    variables.push_back(
                        {std::move(name), metalSlot, arrayed, elementArray});
                }
            }

            msl.replace(typePos, typeNameLen, "texture2d_array");
            const std::ptrdiff_t delta =
                static_cast<std::ptrdiff_t>(std::strlen("texture2d_array")) -
                static_cast<std::ptrdiff_t>(typeNameLen);
            search = static_cast<std::size_t>(
                static_cast<std::ptrdiff_t>(search) + delta) + attr.size();
            changed = true;
        }
    };

    for (std::uint32_t slot : metalTextureSlots) {
        collectAndRetargetAtAttr(
            "[[texture(" + std::to_string(slot) + ")]]", slot);
        collectAndRetargetAtAttr(
            "[[id(" + std::to_string(slot) + ")]]", slot);
    }
    {
        std::set<std::uint32_t> fallbackTextureSlots;
        std::set<std::uint32_t> fallbackIdSlots;
        std::size_t typePos = 0;
        while ((typePos = msl.find("texture2d_ms", typePos)) !=
               std::string::npos) {
            const std::size_t templateStart = msl.find('<', typePos);
            const std::size_t templateEnd = msl.find('>', templateStart);
            if (templateStart == std::string::npos ||
                templateEnd == std::string::npos) {
                typePos += std::strlen("texture2d_ms");
                continue;
            }
            const bool writable =
                msl.find("access::write", templateStart) < templateEnd ||
                msl.find("access::read_write", templateStart) < templateEnd;
            if (!writable) {
                typePos += std::strlen("texture2d_ms");
                continue;
            }
            const std::size_t paramEnd =
                msl.find_first_of(",)", templateEnd);
            auto collectSlot = [&](const char* attrPrefix,
                                   std::set<std::uint32_t>& slots) {
                const std::size_t attr = msl.find(attrPrefix, templateEnd);
                if (attr == std::string::npos ||
                    (paramEnd != std::string::npos && attr > paramEnd)) {
                    return;
                }
                std::uint32_t slot = 0;
                std::size_t after = 0;
                if (parseUnsignedAfter(
                        msl,
                        attr + std::strlen(attrPrefix),
                        slot,
                        &after)) {
                    slots.insert(slot);
                }
            };
            collectSlot("[[texture(", fallbackTextureSlots);
            collectSlot("[[id(", fallbackIdSlots);
            typePos = templateEnd + 1;
        }
        for (std::uint32_t slot : fallbackTextureSlots) {
            collectAndRetargetAtAttr(
                "[[texture(" + std::to_string(slot) + ")]]", slot);
        }
        for (std::uint32_t slot : fallbackIdSlots) {
            collectAndRetargetAtAttr(
                "[[id(" + std::to_string(slot) + ")]]", slot);
        }
    }

    auto retargetVariableDeclarations =
        [&](const std::string& varName) {
        std::size_t namePos = 0;
        while ((namePos = msl.find(varName, namePos)) != std::string::npos) {
            if ((namePos > 0 && isIdentifierChar(msl[namePos - 1])) ||
                (namePos + varName.size() < msl.size() &&
                 isIdentifierChar(msl[namePos + varName.size()]))) {
                namePos += varName.size();
                continue;
            }
            const std::size_t lineStart = msl.rfind('\n', namePos);
            std::size_t segmentBegin =
                (lineStart == std::string::npos) ? 0 : lineStart + 1u;
            const std::size_t paren = msl.rfind('(', namePos);
            if (paren != std::string::npos && paren >= segmentBegin) {
                segmentBegin = paren + 1u;
            }

            const std::size_t arrayTypeLen =
                std::strlen("texture2d_ms_array");
            const std::size_t plainTypeLen = std::strlen("texture2d_ms");
            std::size_t typePos =
                msl.rfind("texture2d_ms_array", namePos);
            std::size_t typeLen = arrayTypeLen;
            if (typePos == std::string::npos || typePos < segmentBegin ||
                typePos > namePos) {
                typePos = msl.rfind("texture2d_ms", namePos);
                typeLen = plainTypeLen;
            }
            if (typePos == std::string::npos || typePos < segmentBegin ||
                typePos > namePos) {
                namePos += varName.size();
                continue;
            }
            const std::size_t typeTemplate = msl.find('<', typePos);
            const std::size_t typeEnd = msl.find('>', typeTemplate);
            if (typeTemplate == std::string::npos ||
                typeEnd == std::string::npos ||
                typeEnd > namePos) {
                namePos += varName.size();
                continue;
            }
            msl.replace(typePos, typeLen, "texture2d_array");
            namePos += varName.size();
            changed = true;
        }
    };

    for (const auto& var : variables) {
        retargetVariableDeclarations(var.name);
    }

    auto identifierBeforeMember =
        [](const std::string& expr,
           const std::string& member) -> std::string {
        const std::size_t memberPos = expr.find(member);
        if (memberPos == std::string::npos) {
            return {};
        }
        std::size_t nameBegin = memberPos;
        while (nameBegin > 0 && isIdentifierChar(expr[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == memberPos) {
            return {};
        }
        return expr.substr(nameBegin, memberPos - nameBegin);
    };
    auto findVectorTempInitializer =
        [&](const std::string& tempName,
            std::size_t before,
            std::string& xy,
            std::string& z) -> bool {
        if (tempName.empty()) {
            return false;
        }
        for (const char* ctor : {"int3(", "uint3("}) {
            const std::string needle = tempName + " = " + ctor;
            const std::size_t assign = msl.rfind(needle, before);
            if (assign == std::string::npos) {
                continue;
            }
            if (assign > 0 && isIdentifierChar(msl[assign - 1])) {
                continue;
            }
            const std::size_t open =
                assign + tempName.size() + std::strlen(" = ");
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open + std::strlen(ctor) - 1u, close)) {
                continue;
            }
            const auto ctorArgs = splitTopLevelCommas(
                msl.substr(open + std::strlen(ctor),
                           close - open - std::strlen(ctor)));
            if (ctorArgs.size() < 2u) {
                continue;
            }
            xy = ctorArgs[0];
            z = ctorArgs[1];
            return true;
        }
        return false;
    };
    auto implicitArraySampleKey =
        [&](const std::string& coord,
            const std::string& layer,
            std::size_t before) -> std::string {
        std::string keyCoord = coord;
        std::string keyLayer = layer;
        const std::string coordTemp =
            identifierBeforeMember(coord, ".xy");
        const std::string layerTemp =
            identifierBeforeMember(layer, ".z");
        std::string sourceCoord;
        std::string sourceLayer;
        if (!layerTemp.empty() &&
            findVectorTempInitializer(
                layerTemp, before, sourceCoord, sourceLayer)) {
            keyLayer = sourceLayer;
            if (!coordTemp.empty() && coordTemp == layerTemp) {
                keyCoord = sourceCoord;
            }
        }
        return keyCoord + "|" + keyLayer;
    };

    // The next call of `method` on the image at or after `from`: where the
    // call begins, its opening parenthesis, the object it is called on and
    // the element of the per-image sample counts that object reads. For an
    // array of images the call is `name[index].method(`, and element `index`
    // takes the slot `first slot + index`, so its own sample count.
    auto nextCall = [&](const StorageMSVar& var, const std::string& method,
                        std::size_t from, std::size_t& callBegin,
                        std::size_t& open, std::string& object,
                        std::string& countElement,
                        std::string& columnsElement) -> bool {
        if (var.elementArray) {
            const std::string element = var.name + "[";
            const std::string call = "." + method + "(";
            std::size_t at = from;
            while ((at = msl.find(element, at)) != std::string::npos) {
                std::size_t bracketClose = std::string::npos;
                if ((at > 0 && isIdentifierChar(msl[at - 1])) ||
                    !findMatchingBracket(msl, at + var.name.size(),
                                         bracketClose) ||
                    msl.compare(bracketClose + 1u, call.size(), call) != 0) {
                    at += element.size();
                    continue;
                }
                const std::size_t indexBegin = at + element.size();
                const std::string index =
                    msl.substr(indexBegin, bracketClose - indexBegin);
                callBegin = at;
                open = bracketClose + call.size();
                object = msl.substr(at, bracketClose + 1u - at);
                countElement = "appgl_ms_storage_image_samples[" +
                    std::to_string(var.metalSlot) + "u + uint(" + index + ")]";
                columnsElement = "appgl_ms_storage_image_samples[" +
                    std::to_string(var.metalSlot +
                                   kMultisampleStorageImageColumnsOffset) +
                    "u + uint(" + index + ")]";
                return true;
            }
            return false;
        }
        const std::string needle = var.name + "." + method + "(";
        std::size_t at = from;
        while ((at = msl.find(needle, at)) != std::string::npos) {
            if (at > 0 && isIdentifierChar(msl[at - 1])) {
                at += needle.size();
                continue;
            }
            callBegin = at;
            open = at + needle.size() - 1u;
            object = var.name;
            countElement = "appgl_ms_storage_image_samples[" +
                std::to_string(var.metalSlot) + "]";
            columnsElement = "appgl_ms_storage_image_samples[" +
                std::to_string(var.metalSlot +
                               kMultisampleStorageImageColumnsOffset) + "]";
            return true;
        }
        return false;
    };

    for (const auto& var : variables) {
        std::string sampleCountElement;
        std::string columnsElement;
        std::string object;
        std::unordered_map<std::string, std::uint32_t> implicitSampleByLayer;
        std::size_t pos = 0;
        std::size_t open = 0;
        while (nextCall(var, "write", pos, pos, open, object,
                        sampleCountElement, columnsElement)) {
            const std::string sampleCount =
                "max(" + sampleCountElement + ", 1u)";
            const std::string columns = "max(" + columnsElement + ", 1u)";
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }

            const auto args = splitTopLevelCommas(
                msl.substr(open + 1u, close - open - 1u));
            if ((!var.arrayed && args.size() < 2u) ||
                (var.arrayed && args.size() < 3u)) {
                pos = close + 1u;
                continue;
            }

            const std::string value = args[0];
            const std::string coord = args[1];
            const std::string layer = var.arrayed ? args[2] : std::string("0u");
            std::string sample;
            if ((!var.arrayed && args.size() >= 3u) ||
                (var.arrayed && args.size() >= 4u)) {
                sample = var.arrayed ? args[3] : args[2];
            } else if (msl.find("gl_SampleID") != std::string::npos) {
                sample = "gl_SampleID";
            } else {
                const std::string key = var.arrayed
                    ? implicitArraySampleKey(coord, layer, pos)
                    : coord + "|" + layer;
                const std::uint32_t ordinal = implicitSampleByLayer[key]++;
                sample = std::to_string(ordinal) + "u";
            }

            const std::string sidecarCoord = var.arrayed
                ? multisampleCompanionCoord(coord, sample, columns)
                : coord;
            const std::string sidecarSlice = var.arrayed
                ? multisampleCompanionSlice(layer, sample, sampleCount, columns)
                : "(uint(" + sample + ") + (" + sampleCountElement + " * 0u))";
            const std::string replacement =
                object + ".write(" + value + ", " + sidecarCoord +
                ", " + sidecarSlice + ")";
            msl.replace(pos, close + 1u - pos, replacement);
            pos += replacement.size();
            changed = true;
        }

        // A load of the same image reads the companion too: the slice of the
        // sample, layer * samples + sample when arrayed (the array texture's
        // read takes a mipmap level where the multisample read took the
        // sample). The sample count is named in both forms, so a stage that
        // only loads the image is bound to the companion as well.
        pos = 0;
        while (nextCall(var, "read", pos, pos, open, object,
                        sampleCountElement, columnsElement)) {
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }
            const auto args = splitTopLevelCommas(
                msl.substr(open + 1u, close - open - 1u));
            if ((!var.arrayed && args.size() != 2u) ||
                (var.arrayed && args.size() != 3u)) {
                pos = close + 1u;
                continue;
            }
            const std::string columns = "max(" + columnsElement + ", 1u)";
            const std::string sidecarCoord = var.arrayed
                ? multisampleCompanionCoord(args[0], args[2], columns)
                : args[0];
            const std::string sidecarSlice = var.arrayed
                ? multisampleCompanionSlice(args[1], args[2],
                      "max(" + sampleCountElement + ", 1u)", columns)
                : "(uint(" + args[1] + ") + (" + sampleCountElement +
                      " * 0u))";
            const std::string replacement =
                object + ".read(" + sidecarCoord + ", " + sidecarSlice + ")";
            msl.replace(pos, close + 1u - pos, replacement);
            pos += replacement.size();
            changed = true;
        }

        // A native image atomic of the image (a stage translated at MSL 3.1)
        // names the sample after the coordinate and the layer, as the load
        // does: it takes the companion's address too. The arguments after
        // the sample (the operand, or a compare-exchange's expected and
        // desired values) are kept.
        static constexpr const char* kTextureAtomicMethods[] = {
            "atomic_fetch_add", "atomic_fetch_sub", "atomic_fetch_and",
            "atomic_fetch_or", "atomic_fetch_xor", "atomic_fetch_min",
            "atomic_fetch_max", "atomic_exchange",
            "atomic_compare_exchange_weak", "atomic_load"};
        const std::size_t addressArgs = var.arrayed ? 3u : 2u;
        for (const char* method : kTextureAtomicMethods) {
            pos = 0;
            while (nextCall(var, method, pos, pos, open, object,
                            sampleCountElement, columnsElement)) {
                std::size_t close = std::string::npos;
                if (!findMatchingParen(msl, open, close)) {
                    break;
                }
                const auto args = splitTopLevelCommas(
                    msl.substr(open + 1u, close - open - 1u));
                if (args.size() < addressArgs) {
                    pos = close + 1u;
                    continue;
                }
                const std::string& sample = args[addressArgs - 1u];
                const std::string columns = "max(" + columnsElement + ", 1u)";
                const std::string sidecarCoord = var.arrayed
                    ? multisampleCompanionCoord(args[0], sample, columns)
                    : args[0];
                const std::string sidecarSlice = var.arrayed
                    ? multisampleCompanionSlice(args[1], sample,
                          "max(" + sampleCountElement + ", 1u)", columns)
                    : "(uint(" + sample + ") + (" + sampleCountElement +
                          " * 0u))";
                std::string replacement = object + "." + method + "(" +
                    sidecarCoord + ", " + sidecarSlice;
                for (std::size_t a = addressArgs; a < args.size(); ++a) {
                    replacement += ", " + args[a];
                }
                replacement += ")";
                msl.replace(pos, close + 1u - pos, replacement);
                pos += replacement.size();
                changed = true;
            }
        }
    }

    return changed;
}

bool rewriteMultisampleStorageImageReadsFromSidecars(
    std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots,
    const std::vector<std::uint32_t>& arrayMetalTextureSlots) {
    struct StorageMSVar {
        std::string name;
        std::uint32_t metalSlot = 0;
        bool arrayed = false;
    };
    std::vector<StorageMSVar> variables;
    std::set<std::pair<std::string, std::uint32_t>> seen;
    const std::set<std::uint32_t> arraySlots(
        arrayMetalTextureSlots.begin(), arrayMetalTextureSlots.end());
    bool changed = false;

    auto collectAndRetargetAtAttr =
        [&](const std::string& attr, std::uint32_t metalSlot) {
        std::size_t search = 0;
        while ((search = msl.find(attr, search)) != std::string::npos) {
            const std::size_t lineStart = msl.rfind('\n', search);
            const std::size_t lineBegin =
                (lineStart == std::string::npos) ? 0 : lineStart + 1u;
            auto validTypePos = [&](std::size_t pos,
                                    std::size_t len) -> bool {
                return pos != std::string::npos &&
                    pos >= lineBegin &&
                    pos < search &&
                    (pos == 0 || !isIdentifierChar(msl[pos - 1])) &&
                    (pos + len >= msl.size() ||
                     !isIdentifierChar(msl[pos + len]));
            };
            std::size_t typePos = std::string::npos;
            bool arrayedByType = false;
            const std::size_t arrayTypeLen =
                std::strlen("texture2d_ms_array");
            const std::size_t plainTypeLen = std::strlen("texture2d_ms");
            const std::size_t arrayTypePos =
                msl.rfind("texture2d_ms_array", search);
            if (validTypePos(arrayTypePos, arrayTypeLen)) {
                typePos = arrayTypePos;
                arrayedByType = true;
            }
            const std::size_t plainTypePos =
                msl.rfind("texture2d_ms", search);
            if (validTypePos(plainTypePos, plainTypeLen) &&
                (typePos == std::string::npos || plainTypePos > typePos)) {
                typePos = plainTypePos;
                arrayedByType = false;
            }
            if (typePos == std::string::npos) {
                search += attr.size();
                continue;
            }
            const bool arrayed =
                arrayedByType ||
                arraySlots.find(metalSlot) != arraySlots.end();
            const std::size_t typeTemplate = msl.find('<', typePos);
            if (typeTemplate == std::string::npos || typeTemplate > search) {
                search += attr.size();
                continue;
            }
            const std::size_t typeEnd = msl.find('>', typeTemplate);
            if (typeEnd == std::string::npos || typeEnd > search) {
                search += attr.size();
                continue;
            }
            const bool readonly =
                msl.find("access::read", typeTemplate) < typeEnd &&
                msl.find("access::read_write", typeTemplate) >= typeEnd;
            if (!readonly) {
                search += attr.size();
                continue;
            }

            std::size_t nameStart = typeEnd + 1;
            while (nameStart < search &&
                   std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                ++nameStart;
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < search && isIdentifierChar(msl[nameEnd])) {
                ++nameEnd;
            }
            if (nameEnd > nameStart) {
                std::string name = msl.substr(nameStart, nameEnd - nameStart);
                if (seen.insert({name, metalSlot}).second) {
                    variables.push_back({std::move(name), metalSlot, arrayed});
                }
            }

            search += attr.size();
        }
    };

    for (std::uint32_t slot : metalTextureSlots) {
        collectAndRetargetAtAttr(
            "[[texture(" + std::to_string(slot) + ")]]", slot);
        collectAndRetargetAtAttr(
            "[[id(" + std::to_string(slot) + ")]]", slot);
    }

    for (const auto& var : variables) {
        const std::string sampleCountElement =
            "appgl_ms_storage_image_samples[" +
            std::to_string(var.metalSlot) + "]";
        const std::string sampleCount =
            "max(" + sampleCountElement + ", 1u)";
        const std::string sidecarName =
            "appgl_ms_storage_read_sidecar_" +
            std::to_string(var.metalSlot);
        const std::string columns =
            "max(appgl_ms_storage_image_samples[" +
            std::to_string(var.metalSlot +
                           kMultisampleStorageImageColumnsOffset) + "], 1u)";
        const std::string needle = var.name + ".read(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += needle.size();
                continue;
            }
            const std::size_t open = pos + needle.size() - 1u;
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }

            const std::string original = msl.substr(pos, close - pos + 1u);
            const auto args = splitTopLevelCommas(
                msl.substr(open + 1u, close - open - 1u));
            if ((!var.arrayed && args.size() < 2u) ||
                (var.arrayed && args.size() < 3u)) {
                pos = close + 1u;
                continue;
            }

            const std::string coord = args[0];
            const std::string sample = var.arrayed ? args[2] : args[1];
            const std::string sidecarCoord = var.arrayed
                ? multisampleCompanionCoord(coord, sample, columns)
                : coord;
            const std::string sidecarSlice = var.arrayed
                ? multisampleCompanionSlice(args[1], sample, sampleCount, columns)
                : "uint(" + sample + ")";
            const std::string replacement =
                "((" + sampleCountElement + " == 0u) ? " + original +
                " : " + sidecarName + ".read(" + sidecarCoord + ", " +
                sidecarSlice + "))";
            msl.replace(pos, close + 1u - pos, replacement);
            pos += replacement.size();
            changed = true;
        }
    }

    return changed;
}

bool rewriteMultisampleStorageImageArraySizes(
    std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots) {
    bool changed = false;
    const auto variableSlots = collectTextureVariableSlotsForMetalSlots(
        msl, metalTextureSlots, "texture2d_array");

    for (const auto& entry : variableSlots) {
        const std::string& varName = entry.first;
        const std::uint32_t metalSlot = entry.second;
        const std::string bareNeedle = varName + ".get_array_size()";
        std::size_t pos = 0;
        while ((pos = msl.find(bareNeedle, pos)) != std::string::npos) {
            std::size_t exprStart = pos;
            const std::size_t exprEnd = pos + bareNeedle.size();

            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += bareNeedle.size();
                continue;
            }
            if (pos > 0 && msl[pos - 1] == '.') {
                std::size_t prefixStart = pos - 1;
                while (prefixStart > 0 &&
                       isIdentifierChar(msl[prefixStart - 1])) {
                    --prefixStart;
                }
                if (prefixStart == pos - 1) {
                    pos += bareNeedle.size();
                    continue;
                }
                exprStart = prefixStart;
            }

            const std::string expr = msl.substr(exprStart, exprEnd - exprStart);
            if (expr.find("appgl_ms_storage_image_samples") != std::string::npos) {
                pos = exprEnd;
                continue;
            }
            // Layers: slices * columns / samples (a slice per layer and
            // sample, or a slice per layer with the samples in columns).
            const std::string replacement =
                "(" + expr + " * max(appgl_ms_storage_image_samples[" +
                std::to_string(metalSlot + kMultisampleStorageImageColumnsOffset) +
                "], 1u) / max(appgl_ms_storage_image_samples[" +
                std::to_string(metalSlot) + "], 1u))";
            msl.replace(exprStart, exprEnd - exprStart, replacement);
            pos = exprStart + replacement.size();
            changed = true;
        }
        // Width: a companion that keeps the samples in columns is samples
        // times as wide as the image.
        const std::string widthNeedle = varName + ".get_width()";
        pos = 0;
        while ((pos = msl.find(widthNeedle, pos)) != std::string::npos) {
            std::size_t exprStart = pos;
            const std::size_t exprEnd = pos + widthNeedle.size();
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += widthNeedle.size();
                continue;
            }
            if (pos > 0 && msl[pos - 1] == '.') {
                std::size_t prefixStart = pos - 1;
                while (prefixStart > 0 &&
                       isIdentifierChar(msl[prefixStart - 1])) {
                    --prefixStart;
                }
                if (prefixStart == pos - 1) {
                    pos += widthNeedle.size();
                    continue;
                }
                exprStart = prefixStart;
            }
            const std::string expr = msl.substr(exprStart, exprEnd - exprStart);
            const std::string replacement =
                "(" + expr + " / max(appgl_ms_storage_image_samples[" +
                std::to_string(metalSlot + kMultisampleStorageImageColumnsOffset) +
                "], 1u))";
            msl.replace(exprStart, exprEnd - exprStart, replacement);
            pos = exprStart + replacement.size();
            changed = true;
        }
    }

    return changed;
}

bool rewriteMultisampleStorageImageSampleQueries(
    std::string& msl,
    const std::vector<std::uint32_t>& metalTextureSlots) {
    bool changed = false;
    const auto variableSlots = collectTextureVariableSlotsForMetalSlots(
        msl, metalTextureSlots, "texture2d");

    for (const auto& entry : variableSlots) {
        const std::string& varName = entry.first;
        const std::uint32_t metalSlot = entry.second;
        const std::string bareNeedle = varName + ".get_num_samples()";
        std::size_t pos = 0;
        while ((pos = msl.find(bareNeedle, pos)) != std::string::npos) {
            std::size_t exprStart = pos;
            const std::size_t exprEnd = pos + bareNeedle.size();

            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += bareNeedle.size();
                continue;
            }
            if (pos > 0 && msl[pos - 1] == '.') {
                std::size_t prefixStart = pos - 1;
                while (prefixStart > 0 &&
                       isIdentifierChar(msl[prefixStart - 1])) {
                    --prefixStart;
                }
                if (prefixStart == pos - 1) {
                    pos += bareNeedle.size();
                    continue;
                }
                exprStart = prefixStart;
            }

            const std::string expr = msl.substr(exprStart, exprEnd - exprStart);
            if (expr.find("appgl_ms_storage_image_samples") != std::string::npos) {
                pos = exprEnd;
                continue;
            }
            const std::string replacement =
                "appgl_ms_storage_image_samples[" +
                std::to_string(metalSlot) + "]";
            msl.replace(exprStart, exprEnd - exprStart, replacement);
            pos = exprStart + replacement.size();
            changed = true;
        }

        const std::string shimNeedle =
            "_appgl_imageSamples_" + varName + "(";
        pos = 0;
        while ((pos = msl.find(shimNeedle, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += shimNeedle.size();
                continue;
            }
            const std::size_t open = pos + shimNeedle.size() - 1u;
            std::size_t close = std::string::npos;
            if (!findMatchingParen(msl, open, close)) {
                pos += shimNeedle.size();
                continue;
            }
            std::size_t afterCall = close + 1u;
            while (afterCall < msl.size() &&
                   std::isspace(static_cast<unsigned char>(msl[afterCall]))) {
                ++afterCall;
            }
            if (afterCall < msl.size() && msl[afterCall] == '{') {
                pos += shimNeedle.size();
                continue;
            }
            const std::string replacement =
                "appgl_ms_storage_image_samples[" +
                std::to_string(metalSlot) + "]";
            msl.replace(pos, close + 1u - pos, replacement);
            pos += replacement.size();
            changed = true;
        }
    }

    return changed;
}

bool rewriteAppglImageSamplesShimQueries(std::string& msl) {
    static constexpr const char* kPrefix = "_appgl_imageSamples_";
    static constexpr std::size_t kPrefixLen =
        sizeof("_appgl_imageSamples_") - 1u;
    bool changed = false;

    auto findTextureSlotForName =
        [&](const std::string& varName, std::uint32_t& slot) -> bool {
        std::size_t pos = 0;
        while ((pos = msl.find(varName, pos)) != std::string::npos) {
            if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                (pos + varName.size() < msl.size() &&
                 isIdentifierChar(msl[pos + varName.size()]))) {
                pos += varName.size();
                continue;
            }
            std::size_t cursor = pos + varName.size();
            while (cursor < msl.size() &&
                   std::isspace(static_cast<unsigned char>(msl[cursor]))) {
                ++cursor;
            }
            static constexpr const char* kTextureAttr = "[[texture(";
            if (cursor >= msl.size() ||
                msl.compare(cursor, std::strlen(kTextureAttr), kTextureAttr) !=
                    0) {
                pos += varName.size();
                continue;
            }
            return parseUnsignedAfter(
                msl, cursor + std::strlen(kTextureAttr), slot, nullptr);
        }
        return false;
    };

    std::size_t pos = 0;
    while ((pos = msl.find(kPrefix, pos)) != std::string::npos) {
        if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
            pos += kPrefixLen;
            continue;
        }
        std::size_t nameEnd = pos + kPrefixLen;
        while (nameEnd < msl.size() && isIdentifierChar(msl[nameEnd])) {
            ++nameEnd;
        }
        if (nameEnd == pos + kPrefixLen ||
            nameEnd >= msl.size() ||
            msl[nameEnd] != '(') {
            pos += kPrefixLen;
            continue;
        }
        std::size_t close = std::string::npos;
        if (!findMatchingParen(msl, nameEnd, close)) {
            pos += kPrefixLen;
            continue;
        }
        std::size_t afterCall = close + 1u;
        while (afterCall < msl.size() &&
               std::isspace(static_cast<unsigned char>(msl[afterCall]))) {
            ++afterCall;
        }
        if (afterCall < msl.size() && msl[afterCall] == '{') {
            pos += kPrefixLen;
            continue;
        }

        const std::string varName =
            msl.substr(pos + kPrefixLen, nameEnd - pos - kPrefixLen);
        std::uint32_t slot = 0;
        if (!findTextureSlotForName(varName, slot)) {
            pos += kPrefixLen;
            continue;
        }
        const std::string replacement =
            "appgl_ms_storage_image_samples[" + std::to_string(slot) + "]";
        msl.replace(pos, close + 1u - pos, replacement);
        pos += replacement.size();
        changed = true;
    }

    return changed;
}

bool findMatchingBrace(const std::string& text,
                       std::size_t open,
                       std::size_t& close) {
    if (open >= text.size() || text[open] != '{') {
        return false;
    }
    int depth = 1;
    for (std::size_t i = open + 1; i < text.size(); ++i) {
        if (text[i] == '{') {
            ++depth;
        } else if (text[i] == '}') {
            --depth;
            if (depth == 0) {
                close = i;
                return true;
            }
        }
    }
    return false;
}

struct MslFunctionDefinition {
    std::string name;
    std::size_t paramOpen = 0;
    std::size_t paramClose = 0;
    std::size_t bodyOpen = 0;
    std::size_t bodyClose = 0;
};

std::vector<MslFunctionDefinition> findTopLevelFunctionDefinitions(
    const std::string& msl) {
    std::vector<MslFunctionDefinition> functions;
    int braceDepth = 0;
    for (std::size_t i = 0; i < msl.size(); ++i) {
        const char ch = msl[i];
        if (ch == '{') {
            ++braceDepth;
            continue;
        }
        if (ch == '}') {
            if (braceDepth > 0) {
                --braceDepth;
            }
            continue;
        }
        if (ch != '(' || braceDepth != 0) {
            continue;
        }

        std::size_t nameEnd = i;
        while (nameEnd > 0 &&
               std::isspace(static_cast<unsigned char>(msl[nameEnd - 1]))) {
            --nameEnd;
        }
        std::size_t nameBegin = nameEnd;
        while (nameBegin > 0 && isIdentifierChar(msl[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == nameEnd) {
            continue;
        }

        std::size_t paramClose = 0;
        if (!findMatchingParen(msl, i, paramClose)) {
            continue;
        }
        std::size_t afterParams = paramClose + 1;
        while (afterParams < msl.size() &&
               std::isspace(static_cast<unsigned char>(msl[afterParams]))) {
            ++afterParams;
        }
        if (afterParams >= msl.size() || msl[afterParams] != '{') {
            i = paramClose;
            continue;
        }
        std::size_t bodyClose = 0;
        if (!findMatchingBrace(msl, afterParams, bodyClose)) {
            continue;
        }

        MslFunctionDefinition fn;
        fn.name = msl.substr(nameBegin, nameEnd - nameBegin);
        fn.paramOpen = i;
        fn.paramClose = paramClose;
        fn.bodyOpen = afterParams;
        fn.bodyClose = bodyClose;
        functions.push_back(std::move(fn));
        i = bodyClose;
    }
    return functions;
}

bool containsFunctionCallInRange(const std::string& text,
                                 std::size_t begin,
                                 std::size_t end,
                                 const std::string& callee) {
    std::size_t pos = begin;
    while ((pos = text.find(callee, pos)) != std::string::npos && pos < end) {
        const std::size_t afterName = pos + callee.size();
        if ((pos > 0 && isIdentifierChar(text[pos - 1])) ||
            (afterName < text.size() && isIdentifierChar(text[afterName]))) {
            pos = afterName;
            continue;
        }
        std::size_t open = afterName;
        while (open < end &&
               std::isspace(static_cast<unsigned char>(text[open]))) {
            ++open;
        }
        if (open >= end || text[open] != '(') {
            pos = afterName;
            continue;
        }
        std::size_t close = 0;
        if (!findMatchingParen(text, open, close)) {
            return false;
        }
        return close <= end;
    }
    return false;
}

void threadTextureReductionModesThroughHelpers(std::string& msl,
                                               const std::string& paramName) {
    const std::vector<MslFunctionDefinition> functions =
        findTopLevelFunctionDefinitions(msl);
    if (functions.empty()) {
        return;
    }

    std::unordered_set<std::string> needsModes;
    for (const auto& fn : functions) {
        const std::string body =
            msl.substr(fn.bodyOpen + 1, fn.bodyClose - fn.bodyOpen - 1);
        if (body.find(paramName) != std::string::npos) {
            needsModes.insert(fn.name);
        }
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& fn : functions) {
            if (needsModes.find(fn.name) != needsModes.end()) {
                continue;
            }
            for (const auto& callee : needsModes) {
                if (containsFunctionCallInRange(
                        msl, fn.bodyOpen + 1, fn.bodyClose, callee)) {
                    needsModes.insert(fn.name);
                    changed = true;
                    break;
                }
            }
        }
    }
    if (needsModes.empty()) {
        return;
    }

    struct Insertion {
        std::size_t pos = 0;
        std::string text;
    };
    std::vector<Insertion> insertions;
    const std::string helperParam = "constant uint* " + paramName;
    for (const auto& fn : functions) {
        for (const auto& callee : needsModes) {
            if (callee == fn.name && callee != "main0") {
                continue;
            }
            std::size_t pos = fn.bodyOpen + 1;
            while ((pos = msl.find(callee, pos)) != std::string::npos &&
                   pos < fn.bodyClose) {
                const std::size_t afterName = pos + callee.size();
                if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                    (afterName < msl.size() && isIdentifierChar(msl[afterName]))) {
                    pos = afterName;
                    continue;
                }
                std::size_t open = afterName;
                while (open < fn.bodyClose &&
                       std::isspace(static_cast<unsigned char>(msl[open]))) {
                    ++open;
                }
                if (open >= fn.bodyClose || msl[open] != '(') {
                    pos = afterName;
                    continue;
                }
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close) || close > fn.bodyClose) {
                    break;
                }
                const std::string args = msl.substr(open + 1, close - open - 1);
                if (args.find(paramName) == std::string::npos) {
                    const std::string trimmed = trimCopy(args);
                    insertions.push_back({
                        close,
                        trimmed.empty() ? paramName : ", " + paramName});
                }
                pos = close + 1;
            }
        }

        if (fn.name == "main0" ||
            needsModes.find(fn.name) == needsModes.end()) {
            continue;
        }
        const std::string params =
            msl.substr(fn.paramOpen + 1, fn.paramClose - fn.paramOpen - 1);
        if (params.find(paramName) != std::string::npos) {
            continue;
        }
        insertions.push_back({
            fn.paramClose,
            trimCopy(params).empty() ? helperParam : ", " + helperParam});
    }

    std::sort(insertions.begin(), insertions.end(),
              [](const Insertion& a, const Insertion& b) {
                  return a.pos > b.pos;
              });
    for (const auto& insertion : insertions) {
        msl.insert(insertion.pos, insertion.text);
    }
}

void threadNamedParameterThroughHelpers(std::string& msl,
                                        const std::string& paramName,
                                        const std::string& helperParam) {
    const std::vector<MslFunctionDefinition> functions =
        findTopLevelFunctionDefinitions(msl);
    if (functions.empty()) {
        return;
    }

    std::unordered_set<std::string> needsParam;
    for (const auto& fn : functions) {
        const std::string body =
            msl.substr(fn.bodyOpen + 1, fn.bodyClose - fn.bodyOpen - 1);
        if (body.find(paramName) != std::string::npos) {
            needsParam.insert(fn.name);
        }
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& fn : functions) {
            if (needsParam.find(fn.name) != needsParam.end()) {
                continue;
            }
            for (const auto& callee : needsParam) {
                if (containsFunctionCallInRange(
                        msl, fn.bodyOpen + 1, fn.bodyClose, callee)) {
                    needsParam.insert(fn.name);
                    changed = true;
                    break;
                }
            }
        }
    }
    if (needsParam.empty()) {
        return;
    }

    struct Insertion {
        std::size_t pos = 0;
        std::string text;
    };
    std::vector<Insertion> insertions;
    for (const auto& fn : functions) {
        for (const auto& callee : needsParam) {
            if (callee == fn.name && callee != "main0") {
                continue;
            }
            std::size_t pos = fn.bodyOpen + 1;
            while ((pos = msl.find(callee, pos)) != std::string::npos &&
                   pos < fn.bodyClose) {
                const std::size_t afterName = pos + callee.size();
                if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                    (afterName < msl.size() &&
                     isIdentifierChar(msl[afterName]))) {
                    pos = afterName;
                    continue;
                }
                std::size_t open = afterName;
                while (open < fn.bodyClose &&
                       std::isspace(static_cast<unsigned char>(msl[open]))) {
                    ++open;
                }
                if (open >= fn.bodyClose || msl[open] != '(') {
                    pos = afterName;
                    continue;
                }
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close) ||
                    close > fn.bodyClose) {
                    break;
                }
                const std::string args =
                    msl.substr(open + 1, close - open - 1);
                if (args.find(paramName) == std::string::npos) {
                    const std::string trimmed = trimCopy(args);
                    insertions.push_back({
                        close,
                        trimmed.empty() ? paramName : ", " + paramName});
                }
                pos = close + 1;
            }
        }

        if (fn.name == "main0" ||
            needsParam.find(fn.name) == needsParam.end()) {
            continue;
        }
        const std::string params =
            msl.substr(fn.paramOpen + 1, fn.paramClose - fn.paramOpen - 1);
        if (params.find(paramName) != std::string::npos) {
            continue;
        }
        insertions.push_back({
            fn.paramClose,
            trimCopy(params).empty() ? helperParam : ", " + helperParam});
    }

    std::sort(insertions.begin(), insertions.end(),
              [](const Insertion& a, const Insertion& b) {
                  return a.pos > b.pos;
              });
    for (const auto& insertion : insertions) {
        msl.insert(insertion.pos, insertion.text);
    }
}

void threadMainTextureParamsThroughHelpers(std::string& msl,
                                           const std::string& paramPrefix) {
    const std::vector<MslFunctionDefinition> functions =
        findTopLevelFunctionDefinitions(msl);
    const auto mainIt =
        std::find_if(functions.begin(), functions.end(),
                     [](const MslFunctionDefinition& fn) {
                         return fn.name == "main0";
                     });
    if (mainIt == functions.end()) {
        return;
    }

    const std::vector<std::string> params = splitTopLevelCommas(
        msl.substr(mainIt->paramOpen + 1,
                   mainIt->paramClose - mainIt->paramOpen - 1));
    for (const std::string& param : params) {
        if (param.find(paramPrefix) == std::string::npos ||
            param.find("[[texture(") == std::string::npos) {
            continue;
        }
        const std::size_t attr = param.find("[[texture(");
        std::string helperParam = trimCopy(param.substr(0, attr));
        if (helperParam.empty()) {
            continue;
        }
        std::size_t nameEnd = helperParam.size();
        while (nameEnd > 0 &&
               std::isspace(static_cast<unsigned char>(
                   helperParam[nameEnd - 1]))) {
            --nameEnd;
        }
        std::size_t nameBegin = nameEnd;
        while (nameBegin > 0 && isIdentifierChar(helperParam[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == nameEnd) {
            continue;
        }
        const std::string paramName =
            helperParam.substr(nameBegin, nameEnd - nameBegin);
        if (paramName.find(paramPrefix) != 0) {
            continue;
        }
        threadNamedParameterThroughHelpers(msl, paramName, helperParam);
    }
}

enum class TextureReductionTextureKind {
    Unsupported,
    Texture1D,
    Texture1DArray,
    Texture2D,
    Texture2DArray,
    Texture3D,
    TextureCube,
    // Recognised by the LOD-bias pass; the min / max reduction helpers do not
    // cover cube-map arrays, and that pass leaves the kind alone.
    TextureCubeArray,
};

struct TextureReductionParam {
    std::string name;
    TextureReductionTextureKind kind = TextureReductionTextureKind::Unsupported;
    std::uint32_t slot = 0;
    // A texture of signed or unsigned integer texels: its lookups take the
    // row-order reflection of the binding's mode word and nothing else.
    bool integerTexels = false;
};

TextureReductionTextureKind textureReductionKindForType(const std::string& type) {
    auto isFloatTexture = [&](const char* textureName) {
        const std::string needle = std::string(textureName) + "<float";
        const std::size_t pos = type.find(needle);
        if (pos == std::string::npos) {
            return false;
        }
        const std::size_t after = pos + needle.size();
        return after < type.size() && (type[after] == '>' || type[after] == ',');
    };
    if (isFloatTexture("texture1d_array")) {
        return TextureReductionTextureKind::Texture1DArray;
    }
    if (isFloatTexture("texture1d")) {
        return TextureReductionTextureKind::Texture1D;
    }
    if (isFloatTexture("texture2d_array")) {
        return TextureReductionTextureKind::Texture2DArray;
    }
    if (isFloatTexture("texture2d")) {
        return TextureReductionTextureKind::Texture2D;
    }
    if (isFloatTexture("texture3d")) {
        return TextureReductionTextureKind::Texture3D;
    }
    if (isFloatTexture("texturecube")) {
        return TextureReductionTextureKind::TextureCube;
    }
    if (isFloatTexture("texturecube_array")) {
        return TextureReductionTextureKind::TextureCubeArray;
    }
    return TextureReductionTextureKind::Unsupported;
}

// The two-dimensional, array and three-dimensional textures of integer
// texels, the targets whose bindings can carry the row-order reflection
// bits (a framebuffer write stores a level of them in the render order).
TextureReductionTextureKind integerTexelReflectionKindForType(
    const std::string& type) {
    auto isIntegerTexture = [&](const char* textureName) {
        for (const char* component : {"<int", "<uint"}) {
            const std::string needle = std::string(textureName) + component;
            const std::size_t pos = type.find(needle);
            if (pos == std::string::npos) {
                continue;
            }
            const std::size_t after = pos + needle.size();
            if (after < type.size() &&
                (type[after] == '>' || type[after] == ',')) {
                return true;
            }
        }
        return false;
    };
    if (isIntegerTexture("texture2d_array")) {
        return TextureReductionTextureKind::Texture2DArray;
    }
    if (isIntegerTexture("texture2d")) {
        return TextureReductionTextureKind::Texture2D;
    }
    if (isIntegerTexture("texture3d")) {
        return TextureReductionTextureKind::Texture3D;
    }
    return TextureReductionTextureKind::Unsupported;
}

std::vector<TextureReductionParam> textureReductionParams(
    const std::string& msl,
    bool includeIntegerTexels = false) {
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return {};
    }
    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) {
        return {};
    }
    const std::size_t paramStart = mainPos + std::strlen("main0");
    const std::vector<std::string> params =
        splitTopLevelCommas(msl.substr(paramStart + 1, paramEnd - paramStart - 1));

    std::vector<TextureReductionParam> result;
    for (const std::string& param : params) {
        const std::size_t textureAttr = param.find("[[texture(");
        if (textureAttr == std::string::npos) {
            continue;
        }
        std::uint32_t slot = 0;
        std::size_t afterSlot = 0;
        if (!parseUnsignedAfter(param, textureAttr + std::strlen("[[texture("),
                                slot, &afterSlot)) {
            continue;
        }

        std::string prefix = trimCopy(param.substr(0, textureAttr));
        if (prefix.empty()) {
            continue;
        }
        std::size_t nameEnd = prefix.size();
        while (nameEnd > 0 &&
               std::isspace(static_cast<unsigned char>(prefix[nameEnd - 1]))) {
            --nameEnd;
        }
        std::size_t nameBegin = nameEnd;
        while (nameBegin > 0 && isIdentifierChar(prefix[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == nameEnd) {
            continue;
        }
        TextureReductionParam parsed;
        parsed.name = prefix.substr(nameBegin, nameEnd - nameBegin);
        parsed.kind = textureReductionKindForType(prefix.substr(0, nameBegin));
        parsed.slot = slot;
        if (parsed.kind == TextureReductionTextureKind::Unsupported &&
            includeIntegerTexels &&
            parsed.name.rfind("appgl_", 0) != 0 &&
            parsed.name.rfind("_appgl_", 0) != 0) {
            parsed.kind = integerTexelReflectionKindForType(
                prefix.substr(0, nameBegin));
            parsed.integerTexels = true;
        }
        if (parsed.kind != TextureReductionTextureKind::Unsupported) {
            result.push_back(std::move(parsed));
        }
    }
    return result;
}

enum class IntegerBorderTextureKind {
    Unsupported,
    Int1D,
    UInt1D,
    Int1DArray,
    UInt1DArray,
    Int2D,
    UInt2D,
    Int2DArray,
    UInt2DArray,
    Int3D,
    UInt3D,
};

struct IntegerBorderTextureParam {
    std::string name;
    IntegerBorderTextureKind kind = IntegerBorderTextureKind::Unsupported;
    std::uint32_t slot = 0;
};

bool mslTextureTypeMatches(const std::string& type,
                           const char* textureName,
                           const char* scalarName) {
    const std::string needle =
        std::string(textureName) + "<" + scalarName;
    const std::size_t pos = type.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    const std::size_t after = pos + needle.size();
    return after < type.size() && (type[after] == '>' || type[after] == ',');
}

IntegerBorderTextureKind integerBorderKindForType(const std::string& type) {
    if (mslTextureTypeMatches(type, "texture1d_array", "int")) {
        return IntegerBorderTextureKind::Int1DArray;
    }
    if (mslTextureTypeMatches(type, "texture1d_array", "uint")) {
        return IntegerBorderTextureKind::UInt1DArray;
    }
    if (mslTextureTypeMatches(type, "texture1d", "int")) {
        return IntegerBorderTextureKind::Int1D;
    }
    if (mslTextureTypeMatches(type, "texture1d", "uint")) {
        return IntegerBorderTextureKind::UInt1D;
    }
    if (mslTextureTypeMatches(type, "texture2d_array", "int")) {
        return IntegerBorderTextureKind::Int2DArray;
    }
    if (mslTextureTypeMatches(type, "texture2d_array", "uint")) {
        return IntegerBorderTextureKind::UInt2DArray;
    }
    if (mslTextureTypeMatches(type, "texture2d", "int")) {
        return IntegerBorderTextureKind::Int2D;
    }
    if (mslTextureTypeMatches(type, "texture2d", "uint")) {
        return IntegerBorderTextureKind::UInt2D;
    }
    if (mslTextureTypeMatches(type, "texture3d", "int")) {
        return IntegerBorderTextureKind::Int3D;
    }
    if (mslTextureTypeMatches(type, "texture3d", "uint")) {
        return IntegerBorderTextureKind::UInt3D;
    }
    return IntegerBorderTextureKind::Unsupported;
}

std::vector<IntegerBorderTextureParam> integerBorderTextureParams(
    const std::string& msl) {
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return {};
    }
    const std::size_t mainPos = msl.find("main0(");
    if (mainPos == std::string::npos) {
        return {};
    }
    const std::size_t paramStart = mainPos + std::strlen("main0");
    const std::vector<std::string> params =
        splitTopLevelCommas(msl.substr(paramStart + 1, paramEnd - paramStart - 1));

    std::vector<IntegerBorderTextureParam> result;
    for (const std::string& param : params) {
        const std::size_t textureAttr = param.find("[[texture(");
        if (textureAttr == std::string::npos) {
            continue;
        }
        std::uint32_t slot = 0;
        std::size_t afterSlot = 0;
        if (!parseUnsignedAfter(param,
                                textureAttr + std::strlen("[[texture("),
                                slot,
                                &afterSlot)) {
            continue;
        }

        std::string prefix = trimCopy(param.substr(0, textureAttr));
        if (prefix.empty()) {
            continue;
        }
        std::size_t nameEnd = prefix.size();
        while (nameEnd > 0 &&
               std::isspace(static_cast<unsigned char>(prefix[nameEnd - 1]))) {
            --nameEnd;
        }
        std::size_t nameBegin = nameEnd;
        while (nameBegin > 0 && isIdentifierChar(prefix[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == nameEnd) {
            continue;
        }

        IntegerBorderTextureParam parsed;
        parsed.name = prefix.substr(nameBegin, nameEnd - nameBegin);
        parsed.kind = integerBorderKindForType(prefix.substr(0, nameBegin));
        parsed.slot = slot;
        if (parsed.kind != IntegerBorderTextureKind::Unsupported) {
            result.push_back(std::move(parsed));
        }
    }
    return result;
}

const char* integerTextureBorderClampHelperSource() {
    return R"APPGL(

static inline bool appgl_integer_border_oob_1d(float coord, constant uint* modes, uint slot) {
    uint mask = modes[slot];
    return ((mask & 0x1u) != 0u) && (coord < 0.0f || coord >= 1.0f);
}

static inline bool appgl_integer_border_oob_2d(float2 coord, constant uint* modes, uint slot) {
    uint mask = modes[slot];
    return (((mask & 0x1u) != 0u) && (coord.x < 0.0f || coord.x >= 1.0f)) ||
           (((mask & 0x2u) != 0u) && (coord.y < 0.0f || coord.y >= 1.0f));
}

static inline bool appgl_integer_border_oob_2d_size(float2 coord, constant uint* modes, uint slot, uint width, uint height) {
    uint mask = modes[slot];
    bool rectCoords = (mask & 0x8u) != 0u;
    float maxX = rectCoords ? float(width) : 1.0f;
    float maxY = rectCoords ? float(height) : 1.0f;
    return (((mask & 0x1u) != 0u) && (coord.x < 0.0f || coord.x >= maxX)) ||
           (((mask & 0x2u) != 0u) && (coord.y < 0.0f || coord.y >= maxY));
}

static inline bool appgl_integer_border_oob_3d(float3 coord, constant uint* modes, uint slot) {
    uint mask = modes[slot];
    return (((mask & 0x1u) != 0u) && (coord.x < 0.0f || coord.x >= 1.0f)) ||
           (((mask & 0x2u) != 0u) && (coord.y < 0.0f || coord.y >= 1.0f)) ||
           (((mask & 0x4u) != 0u) && (coord.z < 0.0f || coord.z >= 1.0f));
}

static inline int4 appgl_texture_border_i_1d(texture1d<int> tex, sampler smp, float coord, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_1d(coord, modes, slot)) return colors[slot];
    return tex.sample(smp, coord);
}

static inline uint4 appgl_texture_border_u_1d(texture1d<uint> tex, sampler smp, float coord, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_1d(coord, modes, slot)) return as_type<uint4>(colors[slot]);
    return tex.sample(smp, coord);
}

static inline int4 appgl_texture_border_i_1d_array(texture1d_array<int> tex, sampler smp, float coord, uint layer, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_1d(coord, modes, slot)) return colors[slot];
    return tex.sample(smp, coord, layer);
}

static inline uint4 appgl_texture_border_u_1d_array(texture1d_array<uint> tex, sampler smp, float coord, uint layer, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_1d(coord, modes, slot)) return as_type<uint4>(colors[slot]);
    return tex.sample(smp, coord, layer);
}

static inline int4 appgl_texture_border_i_2d(texture2d<int> tex, sampler smp, float2 coord, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_2d_size(coord, modes, slot, tex.get_width(), tex.get_height())) return colors[slot];
    return tex.sample(smp, coord);
}

static inline uint4 appgl_texture_border_u_2d(texture2d<uint> tex, sampler smp, float2 coord, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_2d_size(coord, modes, slot, tex.get_width(), tex.get_height())) return as_type<uint4>(colors[slot]);
    return tex.sample(smp, coord);
}

static inline int4 appgl_texture_border_i_2d_array(texture2d_array<int> tex, sampler smp, float2 coord, uint layer, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_2d(coord, modes, slot)) return colors[slot];
    return tex.sample(smp, coord, layer);
}

static inline uint4 appgl_texture_border_u_2d_array(texture2d_array<uint> tex, sampler smp, float2 coord, uint layer, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_2d(coord, modes, slot)) return as_type<uint4>(colors[slot]);
    return tex.sample(smp, coord, layer);
}

static inline int4 appgl_texture_border_i_3d(texture3d<int> tex, sampler smp, float3 coord, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_3d(coord, modes, slot)) return colors[slot];
    return tex.sample(smp, coord);
}

static inline uint4 appgl_texture_border_u_3d(texture3d<uint> tex, sampler smp, float3 coord, constant uint* modes, constant int4* colors, uint slot) {
    if (appgl_integer_border_oob_3d(coord, modes, slot)) return as_type<uint4>(colors[slot]);
    return tex.sample(smp, coord);
}
)APPGL";
}

void threadIntegerTextureBorderClampParamsThroughHelpers(
    std::string& msl,
    const std::string& modesName,
    const std::string& colorsName) {
    const std::vector<MslFunctionDefinition> functions =
        findTopLevelFunctionDefinitions(msl);
    if (functions.empty()) {
        return;
    }

    std::unordered_set<std::string> needsParams;
    for (const auto& fn : functions) {
        const std::string body =
            msl.substr(fn.bodyOpen + 1, fn.bodyClose - fn.bodyOpen - 1);
        if (body.find(modesName) != std::string::npos ||
            body.find(colorsName) != std::string::npos) {
            needsParams.insert(fn.name);
        }
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& fn : functions) {
            if (needsParams.find(fn.name) != needsParams.end()) {
                continue;
            }
            for (const auto& callee : needsParams) {
                if (containsFunctionCallInRange(
                        msl, fn.bodyOpen + 1, fn.bodyClose, callee)) {
                    needsParams.insert(fn.name);
                    changed = true;
                    break;
                }
            }
        }
    }
    if (needsParams.empty()) {
        return;
    }

    struct Insertion {
        std::size_t pos = 0;
        std::string text;
    };
    std::vector<Insertion> insertions;
    const std::string helperParams =
        "constant uint* " + modesName +
        ", constant int4* " + colorsName;
    const std::string callParams = ", " + modesName + ", " + colorsName;
    for (const auto& fn : functions) {
        for (const auto& callee : needsParams) {
            if (callee == fn.name && callee != "main0") {
                continue;
            }
            std::size_t pos = fn.bodyOpen + 1;
            while ((pos = msl.find(callee, pos)) != std::string::npos &&
                   pos < fn.bodyClose) {
                const std::size_t afterName = pos + callee.size();
                if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                    (afterName < msl.size() && isIdentifierChar(msl[afterName]))) {
                    pos = afterName;
                    continue;
                }
                std::size_t open = afterName;
                while (open < fn.bodyClose &&
                       std::isspace(static_cast<unsigned char>(msl[open]))) {
                    ++open;
                }
                if (open >= fn.bodyClose || msl[open] != '(') {
                    pos = afterName;
                    continue;
                }
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close) || close > fn.bodyClose) {
                    break;
                }
                const std::string args = msl.substr(open + 1, close - open - 1);
                if (args.find(modesName) == std::string::npos &&
                    args.find(colorsName) == std::string::npos) {
                    const std::string trimmed = trimCopy(args);
                    insertions.push_back({
                        close,
                        trimmed.empty() ? modesName + ", " + colorsName : callParams});
                }
                pos = close + 1;
            }
        }

        if (fn.name == "main0" ||
            needsParams.find(fn.name) == needsParams.end()) {
            continue;
        }
        const std::string params =
            msl.substr(fn.paramOpen + 1, fn.paramClose - fn.paramOpen - 1);
        if (params.find(modesName) != std::string::npos ||
            params.find(colorsName) != std::string::npos) {
            continue;
        }
        insertions.push_back({
            fn.paramClose,
            trimCopy(params).empty() ? helperParams : ", " + helperParams});
    }

    std::sort(insertions.begin(), insertions.end(),
              [](const Insertion& a, const Insertion& b) {
                  return a.pos > b.pos;
              });
    for (const auto& insertion : insertions) {
        msl.insert(insertion.pos, insertion.text);
    }
}

bool injectIntegerTextureBorderClamp(std::string& msl) {
    static constexpr const char* kModesName =
        "_appgl_TextureBorderClampModes";
    static constexpr const char* kColorsName =
        "_appgl_TextureBorderClampColors";
    if (msl.find(kModesName) != std::string::npos ||
        msl.find(".sample(") == std::string::npos) {
        return false;
    }
    const std::vector<IntegerBorderTextureParam> params =
        integerBorderTextureParams(msl);
    if (params.empty()) {
        return false;
    }

    struct Replacement {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string text;
    };
    std::vector<Replacement> replacements;
    for (const IntegerBorderTextureParam& param : params) {
        const std::string needle = param.name + ".sample(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += needle.size();
                continue;
            }
            const std::size_t open =
                pos + param.name.size() + std::strlen(".sample");
            std::size_t close = 0;
            if (!findMatchingParen(msl, open, close)) {
                pos += needle.size();
                continue;
            }
            const std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            const std::string slot = std::to_string(param.slot) + "u";
            std::string helper;
            std::vector<std::string> helperArgs;
            switch (param.kind) {
                case IntegerBorderTextureKind::Int1D:
                    if (args.size() == 2) {
                        helper = "appgl_texture_border_i_1d";
                        helperArgs = {args[0], args[1]};
                    }
                    break;
                case IntegerBorderTextureKind::UInt1D:
                    if (args.size() == 2) {
                        helper = "appgl_texture_border_u_1d";
                        helperArgs = {args[0], args[1]};
                    }
                    break;
                case IntegerBorderTextureKind::Int1DArray:
                    if (args.size() == 3) {
                        helper = "appgl_texture_border_i_1d_array";
                        helperArgs = {args[0], args[1], args[2]};
                    }
                    break;
                case IntegerBorderTextureKind::UInt1DArray:
                    if (args.size() == 3) {
                        helper = "appgl_texture_border_u_1d_array";
                        helperArgs = {args[0], args[1], args[2]};
                    }
                    break;
                case IntegerBorderTextureKind::Int2D:
                    if (args.size() == 2) {
                        helper = "appgl_texture_border_i_2d";
                        helperArgs = {args[0], args[1]};
                    }
                    break;
                case IntegerBorderTextureKind::UInt2D:
                    if (args.size() == 2) {
                        helper = "appgl_texture_border_u_2d";
                        helperArgs = {args[0], args[1]};
                    }
                    break;
                case IntegerBorderTextureKind::Int2DArray:
                    if (args.size() == 3) {
                        helper = "appgl_texture_border_i_2d_array";
                        helperArgs = {args[0], args[1], args[2]};
                    }
                    break;
                case IntegerBorderTextureKind::UInt2DArray:
                    if (args.size() == 3) {
                        helper = "appgl_texture_border_u_2d_array";
                        helperArgs = {args[0], args[1], args[2]};
                    }
                    break;
                case IntegerBorderTextureKind::Int3D:
                    if (args.size() == 2) {
                        helper = "appgl_texture_border_i_3d";
                        helperArgs = {args[0], args[1]};
                    }
                    break;
                case IntegerBorderTextureKind::UInt3D:
                    if (args.size() == 2) {
                        helper = "appgl_texture_border_u_3d";
                        helperArgs = {args[0], args[1]};
                    }
                    break;
                case IntegerBorderTextureKind::Unsupported:
                    break;
            }

            if (!helper.empty()) {
                std::string replacement = helper + "(" + param.name;
                for (const std::string& arg : helperArgs) {
                    replacement += ", " + trimCopy(arg);
                }
                replacement += ", " + std::string(kModesName) +
                    ", " + std::string(kColorsName) +
                    ", " + slot + ")";
                replacements.push_back({pos, close + 1, std::move(replacement)});
            }
            pos = close + 1;
        }
    }
    if (replacements.empty()) {
        return false;
    }

    std::sort(replacements.begin(), replacements.end(),
              [](const Replacement& a, const Replacement& b) {
                  return a.begin > b.begin;
              });
    for (const Replacement& replacement : replacements) {
        msl.replace(replacement.begin,
                    replacement.end - replacement.begin,
                    replacement.text);
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::uint32_t modesSlot =
        chooseFreeBufferSlot(msl, kTextureBorderClampModesPreferredBufferSlot);
    std::string withModesParam = msl;
    const std::string modesParam =
        ", constant uint* " + std::string(kModesName) +
        " [[buffer(" + std::to_string(modesSlot) + ")]]";
    withModesParam.insert(paramEnd, modesParam);
    const std::uint32_t colorsSlot =
        chooseFreeBufferSlot(withModesParam,
                             kTextureBorderClampColorsPreferredBufferSlot);
    const std::string paramsText =
        modesParam +
        ", constant int4* " + std::string(kColorsName) +
        " [[buffer(" + std::to_string(colorsSlot) + ")]]";
    msl.insert(paramEnd, paramsText);
    threadIntegerTextureBorderClampParamsThroughHelpers(
        msl, kModesName, kColorsName);

    const std::string usingNeedle = "using namespace metal;\n";
    const std::size_t usingPos = msl.find(usingNeedle);
    if (usingPos != std::string::npos) {
        msl.insert(usingPos + usingNeedle.size(),
                   integerTextureBorderClampHelperSource());
    } else {
        msl.insert(0, std::string(integerTextureBorderClampHelperSource()) + "\n");
    }
    return true;
}

// appgl_texred_mode keeps the reduction mode of a packed mode word: the
// bits above it (kTextureReductionModeMask) are orientation flags.
std::string textureReductionHelperSource(
    const std::unordered_set<std::string>& lodBiasedHelpers) {
    std::string source = R"APPGL(

static inline float4 appgl_texred_reduce4(float4 a, float4 b, uint mode) {
    return mode == 0x8007u ? min(a, b) : max(a, b);
}

static inline float appgl_texred_center(int i, uint size) {
    uint safeSize = size == 0u ? 1u : size;
    return (float(i) + 0.5f) / float(safeSize);
}

static inline uint appgl_texred_mode(uint packedMode) {
    return packedMode & 0x0000ffffu;
}

// The reflected t of a lookup of a level whose rows are stored in reverse,
// in texels (a rectangle texture's) or in [0, 1] units of its height h. A
// lookup that filters NEAREST takes texel floor(t) of [k, k + 1) (GL 4.6
// core section 8.14.2); h - t turns that interval over and at an exact
// texel boundary would select the row below, so such a lookup takes the
// centre of the mirrored texel, h - 1 - floor(t) + 1/2. A LINEAR lookup
// keeps h - t, whose footprint and weights are GL's.
static inline float appgl_texred_reflect_texels(float t, float h, uint packedMode) {
    return (packedMode & 0x20000000u) != 0u ? h - 0.5f - floor(t) : h - t;
}

static inline float appgl_texred_reflect_unit(float t, float h, uint packedMode) {
    if ((packedMode & 0x20000000u) == 0u) { return 1.0f - t; }
    float hh = h > 0.0f ? h : 1.0f;
    return (hh - 0.5f - floor(t * hh)) / hh;
}

// Rectangle textures sample in absolute texel space, so their reflection is
// `H - y`, not `1 - y`. `h` is the sampled texture's height in texels.
static inline float2 appgl_texred_sample_coord_2d_h(float2 coord, uint packedMode, float h) {
    if ((packedMode & 0x40000000u) != 0u) {
        return float2(coord.x, appgl_texred_reflect_texels(coord.y, h, packedMode));
    }
    if ((packedMode & 0x80000000u) != 0u) {
        return float2(coord.x, appgl_texred_reflect_unit(coord.y, h, packedMode));
    }
    return coord;
}

static inline float3 appgl_texred_sample_coord_3d_h(float3 coord, uint packedMode, float h) {
    return (packedMode & 0x80000000u) != 0u
        ? float3(coord.x, appgl_texred_reflect_unit(coord.y, h, packedMode), coord.z)
        : coord;
}

static inline int2 appgl_texred_sample_offset_2d(int2 offset, uint packedMode) {
    return (packedMode & 0xc0000000u) != 0u ? int2(offset.x, -offset.y) : offset;
}

static inline int3 appgl_texred_sample_offset_3d(int3 offset, uint packedMode) {
    return (packedMode & 0x80000000u) != 0u ? int3(offset.x, -offset.y, offset.z) : offset;
}

// A gather returns the four texels a bilinear lookup would read, whatever
// their weights, (i0, j1), (i1, j1), (i1, j0), (i0, j0) with j1 = j0 + 1
// and j0 = floor(v - 0.5) (GL 4.6 core section 8.14.2). For a level whose
// rows are stored in reverse, the coordinate is put at the corner between
// the stored rows of j1 and j0, h - 1 - j0 texels from the bottom: Metal's
// gather there returns the same texels with the rows of the footprint
// exchanged, which appgl_texred_gather_rows puts back.
static inline float2 appgl_texred_gather_coord_2d(float2 coord, uint packedMode, float h) {
    if ((packedMode & 0x40000000u) != 0u) {
        return float2(coord.x, h - 1.0f - floor(coord.y - 0.5f));
    }
    if ((packedMode & 0x80000000u) != 0u) {
        float hh = h > 0.0f ? h : 1.0f;
        return float2(coord.x, (hh - 1.0f - floor(coord.y * hh - 0.5f)) / hh);
    }
    return coord;
}

static inline float4 appgl_texred_gather_rows(float4 texels, uint packedMode) {
    return (packedMode & 0xc0000000u) != 0u ? texels.wzyx : texels;
}

static inline int4 appgl_texred_gather_rows(int4 texels, uint packedMode) {
    return (packedMode & 0xc0000000u) != 0u ? texels.wzyx : texels;
}

static inline uint4 appgl_texred_gather_rows(uint4 texels, uint packedMode) {
    return (packedMode & 0xc0000000u) != 0u ? texels.wzyx : texels;
}

static inline float4 appgl_texture_minmax_1d(texture1d<float> tex, sampler smp, float coord, constant uint* modes, uint slot) {
    uint mode = appgl_texred_mode(modes[slot]);
    if (mode == 0x9367u) return tex.sample(smp, coord);
    uint w = tex.get_width();
    float p = coord * float(w == 0u ? 1u : w) - 0.5f;
    int base = int(floor(p));
    float4 r = tex.sample(smp, appgl_texred_center(base, w));
    r = appgl_texred_reduce4(r, tex.sample(smp, appgl_texred_center(base + 1, w)), mode);
    return r;
}

static inline float4 appgl_texture_minmax_1d_array(texture1d_array<float> tex, sampler smp, float coord, uint layer, constant uint* modes, uint slot) {
    uint mode = appgl_texred_mode(modes[slot]);
    if (mode == 0x9367u) return tex.sample(smp, coord, layer);
    uint w = tex.get_width();
    float p = coord * float(w == 0u ? 1u : w) - 0.5f;
    int base = int(floor(p));
    float4 r = tex.sample(smp, appgl_texred_center(base, w), layer);
    r = appgl_texred_reduce4(r, tex.sample(smp, appgl_texred_center(base + 1, w), layer), mode);
    return r;
}

// A reduction other than the weighted average reads the two-by-two
// footprint around the reflected coordinate, which the NEAREST form of the
// reflection would move: it keeps the reflected coordinate.
static inline uint appgl_texred_reduction_flip(uint packedMode, uint mode) {
    return mode == 0x9367u ? packedMode : (packedMode & 0xdfffffffu);
}

static inline float4 appgl_texture_minmax_2d(texture2d<float> tex, sampler smp, float2 coord, constant uint* modes, uint slot) {
    uint packedMode = modes[slot];
    uint mode = appgl_texred_mode(packedMode);
    coord = appgl_texred_sample_coord_2d_h(coord, appgl_texred_reduction_flip(packedMode, mode), float(tex.get_height()));
    if (mode == 0x9367u) return tex.sample(smp, coord);
    uint w = tex.get_width();
    uint h = tex.get_height();
    float2 size = float2(float(w == 0u ? 1u : w), float(h == 0u ? 1u : h));
    int2 base = int2(floor(coord * size - float2(0.5f)));
    float2 c00 = float2(appgl_texred_center(base.x, w), appgl_texred_center(base.y, h));
    float2 c10 = float2(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y, h));
    float2 c01 = float2(appgl_texred_center(base.x, w), appgl_texred_center(base.y + 1, h));
    float2 c11 = float2(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y + 1, h));
    float4 r = tex.sample(smp, c00);
    r = appgl_texred_reduce4(r, tex.sample(smp, c10), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, c01), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, c11), mode);
    return r;
}

static inline float4 appgl_texture_minmax_2d_array(texture2d_array<float> tex, sampler smp, float2 coord, uint layer, constant uint* modes, uint slot) {
    uint packedMode = modes[slot];
    uint mode = appgl_texred_mode(packedMode);
    coord = appgl_texred_sample_coord_2d_h(coord, appgl_texred_reduction_flip(packedMode, mode), float(tex.get_height()));
    if (mode == 0x9367u) return tex.sample(smp, coord, layer);
    uint w = tex.get_width();
    uint h = tex.get_height();
    float2 size = float2(float(w == 0u ? 1u : w), float(h == 0u ? 1u : h));
    int2 base = int2(floor(coord * size - float2(0.5f)));
    float2 c00 = float2(appgl_texred_center(base.x, w), appgl_texred_center(base.y, h));
    float2 c10 = float2(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y, h));
    float2 c01 = float2(appgl_texred_center(base.x, w), appgl_texred_center(base.y + 1, h));
    float2 c11 = float2(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y + 1, h));
    float4 r = tex.sample(smp, c00, layer);
    r = appgl_texred_reduce4(r, tex.sample(smp, c10, layer), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, c01, layer), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, c11, layer), mode);
    return r;
}

static inline float4 appgl_texture_minmax_3d(texture3d<float> tex, sampler smp, float3 coord, constant uint* modes, uint slot) {
    uint packedMode = modes[slot];
    uint mode = appgl_texred_mode(packedMode);
    coord = appgl_texred_sample_coord_3d_h(coord, appgl_texred_reduction_flip(packedMode, mode), float(tex.get_height()));
    if (mode == 0x9367u) return tex.sample(smp, coord);
    uint w = tex.get_width();
    uint h = tex.get_height();
    uint d = tex.get_depth();
    float3 size = float3(float(w == 0u ? 1u : w), float(h == 0u ? 1u : h), float(d == 0u ? 1u : d));
    int3 base = int3(floor(coord * size - float3(0.5f)));
    float4 r = tex.sample(smp, float3(appgl_texred_center(base.x, w), appgl_texred_center(base.y, h), appgl_texred_center(base.z, d)));
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y, h), appgl_texred_center(base.z, d))), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x, w), appgl_texred_center(base.y + 1, h), appgl_texred_center(base.z, d))), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y + 1, h), appgl_texred_center(base.z, d))), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x, w), appgl_texred_center(base.y, h), appgl_texred_center(base.z + 1, d))), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y, h), appgl_texred_center(base.z + 1, d))), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x, w), appgl_texred_center(base.y + 1, h), appgl_texred_center(base.z + 1, d))), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, float3(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y + 1, h), appgl_texred_center(base.z + 1, d))), mode);
    return r;
}

struct appgl_texred_cube_coord {
    float2 uv;
    uint face;
};

static inline appgl_texred_cube_coord appgl_texred_cube_face(float3 dir) {
    float3 ad = abs(dir);
    appgl_texred_cube_coord out;
    if (ad.x >= ad.y && ad.x >= ad.z) {
        float inv = 1.0f / (ad.x > 0.000001f ? ad.x : 0.000001f);
        out.face = dir.x >= 0.0f ? 0u : 1u;
        out.uv = dir.x >= 0.0f ? float2(-dir.z, -dir.y) * inv : float2(dir.z, -dir.y) * inv;
    } else if (ad.y >= ad.x && ad.y >= ad.z) {
        float inv = 1.0f / (ad.y > 0.000001f ? ad.y : 0.000001f);
        out.face = dir.y >= 0.0f ? 2u : 3u;
        out.uv = dir.y >= 0.0f ? float2(dir.x, dir.z) * inv : float2(dir.x, -dir.z) * inv;
    } else {
        float inv = 1.0f / (ad.z > 0.000001f ? ad.z : 0.000001f);
        out.face = dir.z >= 0.0f ? 4u : 5u;
        out.uv = dir.z >= 0.0f ? float2(dir.x, -dir.y) * inv : float2(-dir.x, -dir.y) * inv;
    }
    out.uv = out.uv * 0.5f + float2(0.5f);
    return out;
}

static inline float3 appgl_texred_cube_dir(uint face, float2 uv) {
    float sc = uv.x * 2.0f - 1.0f;
    float tc = uv.y * 2.0f - 1.0f;
    if (face == 0u) return normalize(float3(1.0f, -tc, -sc));
    if (face == 1u) return normalize(float3(-1.0f, -tc, sc));
    if (face == 2u) return normalize(float3(sc, 1.0f, tc));
    if (face == 3u) return normalize(float3(sc, -1.0f, -tc));
    if (face == 4u) return normalize(float3(sc, -tc, 1.0f));
    return normalize(float3(-sc, -tc, -1.0f));
}

static inline float4 appgl_texture_minmax_cube(texturecube<float> tex, sampler smp, float3 coord, constant uint* modes, uint slot) {
    uint mode = appgl_texred_mode(modes[slot]);
    if (mode == 0x9367u) return tex.sample(smp, coord);
    uint w = tex.get_width();
    appgl_texred_cube_coord fc = appgl_texred_cube_face(coord);
    float2 size = float2(float(w == 0u ? 1u : w));
    int2 base = int2(floor(fc.uv * size - float2(0.5f)));
    float2 c00 = float2(appgl_texred_center(base.x, w), appgl_texred_center(base.y, w));
    float2 c10 = float2(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y, w));
    float2 c01 = float2(appgl_texred_center(base.x, w), appgl_texred_center(base.y + 1, w));
    float2 c11 = float2(appgl_texred_center(base.x + 1, w), appgl_texred_center(base.y + 1, w));
    float4 r = tex.sample(smp, appgl_texred_cube_dir(fc.face, c00));
    r = appgl_texred_reduce4(r, tex.sample(smp, appgl_texred_cube_dir(fc.face, c10)), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, appgl_texred_cube_dir(fc.face, c01)), mode);
    r = appgl_texred_reduce4(r, tex.sample(smp, appgl_texred_cube_dir(fc.face, c11)), mode);
    return r;
}
)APPGL";
    // Keep injected helper-local samples out of the later resource-name pass,
    // which would otherwise apply the same LOD bias a second time.
    const std::string helperTextureName = "_appgl_texred_tex";
    std::size_t textureNamePos = 0;
    while ((textureNamePos = source.find("tex", textureNamePos)) !=
           std::string::npos) {
        const std::size_t afterName = textureNamePos + std::strlen("tex");
        if ((textureNamePos == 0 ||
             !isIdentifierChar(source[textureNamePos - 1])) &&
            (afterName == source.size() ||
             !isIdentifierChar(source[afterName]))) {
            source.replace(textureNamePos,
                           std::strlen("tex"),
                           helperTextureName);
            textureNamePos += helperTextureName.size();
        } else {
            textureNamePos = afterName;
        }
    }
    if (lodBiasedHelpers.empty()) {
        return source;
    }

    struct Insertion {
        std::size_t pos = 0;
        std::string text;
    };
    std::vector<Insertion> insertions;
    const std::string sampleNeedle = helperTextureName + ".sample(";
    for (const MslFunctionDefinition& fn :
         findTopLevelFunctionDefinitions(source)) {
        if (lodBiasedHelpers.find(fn.name) == lodBiasedHelpers.end()) {
            continue;
        }
        insertions.push_back({fn.paramClose, ", float lodBias"});
        std::size_t samplePos = fn.bodyOpen + 1;
        while ((samplePos = source.find(sampleNeedle, samplePos)) !=
                   std::string::npos &&
               samplePos < fn.bodyClose) {
            const std::size_t open = samplePos +
                helperTextureName.size() + std::strlen(".sample");
            std::size_t close = 0;
            if (!findMatchingParen(source, open, close) ||
                close > fn.bodyClose) {
                break;
            }
            insertions.push_back({close, ", bias(lodBias)"});
            samplePos = close + 1;
        }
    }
    std::sort(insertions.begin(), insertions.end(),
              [](const Insertion& a, const Insertion& b) {
                  return a.pos > b.pos;
              });
    for (const Insertion& insertion : insertions) {
        source.insert(insertion.pos, insertion.text);
    }
    return source;
}

bool injectTextureReductionMinmax(std::string& msl,
                                  bool applyImplicitLodBias) {
    static constexpr const char* kParamName = "_appgl_TextureReductionModes";
    static constexpr const char* kLodBiasParamName =
        "_appgl_TextureLodBiases";
    static constexpr const char* kImplicitCorrectionName =
        "_appgl_ImplicitLodBiasCorrection";
    if (msl.find(kParamName) != std::string::npos ||
        (msl.find(".sample(") == std::string::npos &&
         msl.find(".gather(") == std::string::npos)) {
        return false;
    }
    const std::vector<TextureReductionParam> params =
        textureReductionParams(msl, true);
    if (params.empty()) {
        return false;
    }

    struct Replacement {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string text;
    };
    std::vector<Replacement> replacements;
    std::unordered_set<std::string> lodBiasedHelpers;
    for (const TextureReductionParam& param : params) {
        const std::string needle = param.name + ".sample(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += needle.size();
                continue;
            }
            const std::size_t open = pos + param.name.size() + std::strlen(".sample");
            std::size_t close = 0;
            if (!findMatchingParen(msl, open, close)) {
                pos += needle.size();
                continue;
            }
            const std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            std::string replacement;
            bool usesReductionHelper = false;
            const std::string slot = std::to_string(param.slot) + "u";
            // A texture of integer texels takes the coordinate's
            // reflection alone (the reduction helpers read float texels).
            const bool reductionForm = !param.integerTexels;
            if (reductionForm &&
                param.kind == TextureReductionTextureKind::Texture1D &&
                args.size() == 2) {
                replacement = "appgl_texture_minmax_1d(" + param.name + ", " +
                    args[0] + ", " + args[1] + ", " + kParamName + ", " + slot + ")";
                usesReductionHelper = true;
            } else if (reductionForm &&
                       param.kind == TextureReductionTextureKind::Texture1DArray &&
                       args.size() == 3) {
                replacement = "appgl_texture_minmax_1d_array(" + param.name + ", " +
                    args[0] + ", " + args[1] + ", " + args[2] + ", " +
                    kParamName + ", " + slot + ")";
                usesReductionHelper = true;
            } else if (reductionForm &&
                       param.kind == TextureReductionTextureKind::Texture2D &&
                       args.size() == 2) {
                replacement = "appgl_texture_minmax_2d(" + param.name + ", " +
                    args[0] + ", " + args[1] + ", " + kParamName + ", " + slot + ")";
                usesReductionHelper = true;
            } else if (reductionForm &&
                       param.kind == TextureReductionTextureKind::Texture2DArray &&
                       args.size() == 3) {
                replacement = "appgl_texture_minmax_2d_array(" + param.name + ", " +
                    args[0] + ", " + args[1] + ", " + args[2] + ", " +
                    kParamName + ", " + slot + ")";
                usesReductionHelper = true;
            } else if (reductionForm &&
                       param.kind == TextureReductionTextureKind::Texture3D &&
                       args.size() == 2) {
                replacement = "appgl_texture_minmax_3d(" + param.name + ", " +
                    args[0] + ", " + args[1] + ", " + kParamName + ", " + slot + ")";
                usesReductionHelper = true;
            } else if (reductionForm &&
                       param.kind == TextureReductionTextureKind::TextureCube &&
                       args.size() == 2) {
                replacement = "appgl_texture_minmax_cube(" + param.name + ", " +
                    args[0] + ", " + args[1] + ", " + kParamName + ", " + slot + ")";
                usesReductionHelper = true;
            } else {
                std::vector<std::string> rewrittenArgs = args;
                std::size_t firstExtraArg = 0;
                const char* coordHelper = nullptr;
                const char* offsetType = nullptr;
                const char* offsetHelper = nullptr;
                // The first argument after the coordinate (an integer
                // texture's plain lookup has none).
                const std::size_t plainArgs =
                    param.integerTexels ? 1u : 0u;
                if (param.kind == TextureReductionTextureKind::Texture2D &&
                    args.size() + plainArgs > 2) {
                    firstExtraArg = 2;
                    coordHelper = "appgl_texred_sample_coord_2d_h";
                    offsetType = "int2";
                    offsetHelper = "appgl_texred_sample_offset_2d";
                } else if (param.kind == TextureReductionTextureKind::Texture2DArray &&
                           args.size() + plainArgs > 3) {
                    firstExtraArg = 3;
                    coordHelper = "appgl_texred_sample_coord_2d_h";
                    offsetType = "int2";
                    offsetHelper = "appgl_texred_sample_offset_2d";
                } else if (param.kind == TextureReductionTextureKind::Texture3D &&
                           args.size() + plainArgs > 2) {
                    firstExtraArg = 2;
                    coordHelper = "appgl_texred_sample_coord_3d_h";
                    offsetType = "int3";
                    offsetHelper = "appgl_texred_sample_offset_3d";
                }
                if (coordHelper != nullptr) {
                    // Every kind routes through a height-aware helper: a
                    // GL_TEXTURE_RECTANGLE source (unnormalized coords)
                    // reflects as `H - y` instead of `1 - y`, and a lookup
                    // that filters NEAREST takes the centre of the mirrored
                    // texel, which needs the height.
                    rewrittenArgs[1] = std::string(coordHelper) + "(" +
                        trimCopy(rewrittenArgs[1]) + ", " + kParamName + "[" +
                        slot + "]" +
                        ", float(" + param.name + ".get_height())" +
                        ")";
                    for (std::size_t i = firstExtraArg;
                         i < rewrittenArgs.size();
                         ++i) {
                        const std::string trimmed = trimCopy(rewrittenArgs[i]);
                        std::size_t afterType = std::strlen(offsetType);
                        while (afterType < trimmed.size() &&
                               std::isspace(static_cast<unsigned char>(
                                   trimmed[afterType]))) {
                            ++afterType;
                        }
                        if (trimmed.rfind(offsetType, 0) == 0 &&
                            afterType < trimmed.size() &&
                            trimmed[afterType] == '(') {
                            rewrittenArgs[i] = std::string(offsetHelper) + "(" +
                                trimmed + ", " + kParamName + "[" + slot + "])";
                        }
                    }
                    replacement = param.name + ".sample(";
                    for (std::size_t i = 0; i < rewrittenArgs.size(); ++i) {
                        if (i > 0) {
                            replacement += ", ";
                        }
                        replacement += trimCopy(rewrittenArgs[i]);
                    }
                    replacement += ")";
                }
            }
            if (!replacement.empty()) {
                // Metal has bias sample options for 2D/3D/cube textures, but
                // not texture1d; specialize only compatible helper kinds.
                std::string helperName;
                switch (param.kind) {
                    case TextureReductionTextureKind::Texture2D:
                        helperName = "appgl_texture_minmax_2d";
                        break;
                    case TextureReductionTextureKind::Texture2DArray:
                        helperName = "appgl_texture_minmax_2d_array";
                        break;
                    case TextureReductionTextureKind::Texture3D:
                        helperName = "appgl_texture_minmax_3d";
                        break;
                    case TextureReductionTextureKind::TextureCube:
                        helperName = "appgl_texture_minmax_cube";
                        break;
                    default:
                        break;
                }
                if (usesReductionHelper && applyImplicitLodBias &&
                    !helperName.empty()) {
                    replacement.insert(
                        replacement.size() - 1,
                        ", (" + std::string(kLodBiasParamName) + "[" + slot +
                            "] + " + kImplicitCorrectionName + ")");
                    lodBiasedHelpers.insert(std::move(helperName));
                }
                replacements.push_back({pos, close + 1, std::move(replacement)});
            }
            pos = close + 1;
        }
    }
    // A gather of a two-dimensional or array texture (a rectangle texture
    // is a two-dimensional Metal texture): the coordinate moved to the
    // reflected footprint, the offset's y negated and the footprint's rows
    // exchanged when the binding's mode word says the gathered level is
    // stored in the render order. The forms SPIRV-Cross writes are
    // (sampler, coordinate[, offset][, component]) and, for an array,
    // (sampler, coordinate, layer[, offset][, component]).
    for (const TextureReductionParam& param : params) {
        if (param.kind != TextureReductionTextureKind::Texture2D &&
            param.kind != TextureReductionTextureKind::Texture2DArray) {
            continue;
        }
        const std::string needle = param.name + ".gather(";
        const std::size_t offsetIndex =
            param.kind == TextureReductionTextureKind::Texture2DArray ? 3u : 2u;
        const std::string mode =
            std::string(kParamName) + "[" + std::to_string(param.slot) + "u]";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 && (isIdentifierChar(msl[pos - 1]) || msl[pos - 1] == '.')) {
                pos += needle.size();
                continue;
            }
            const std::size_t open = pos + param.name.size() + std::strlen(".gather");
            std::size_t close = 0;
            if (!findMatchingParen(msl, open, close)) {
                pos += needle.size();
                continue;
            }
            std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            // A call inside a template of the translator's helpers (a pack
            // of parameters) and a call that overlaps another rewritten
            // call are left as they are.
            bool leaveCall = args.size() < offsetIndex;
            for (std::string& arg : args) {
                arg = trimCopy(arg);
                if (arg.find("...") != std::string::npos) {
                    leaveCall = true;
                }
            }
            for (const Replacement& other : replacements) {
                if (pos < other.end && other.begin < close + 1) {
                    leaveCall = true;
                }
            }
            if (leaveCall) {
                pos = close + 1;
                continue;
            }
            args[1] = "appgl_texred_gather_coord_2d(" + args[1] + ", " + mode +
                ", float(" + param.name + ".get_height()))";
            if (args.size() > offsetIndex &&
                args[offsetIndex].rfind("component::", 0) != 0) {
                args[offsetIndex] = "appgl_texred_sample_offset_2d(" +
                    args[offsetIndex] + ", " + mode + ")";
            }
            std::string text = "appgl_texred_gather_rows(" + param.name + ".gather(";
            for (std::size_t i = 0; i < args.size(); ++i) {
                if (i > 0) {
                    text += ", ";
                }
                text += args[i];
            }
            text += "), " + mode + ")";
            replacements.push_back({pos, close + 1, std::move(text)});
            pos = close + 1;
        }
    }
    if (replacements.empty()) {
        return false;
    }

    std::sort(replacements.begin(), replacements.end(),
              [](const Replacement& a, const Replacement& b) {
                  return a.begin > b.begin;
              });
    for (const Replacement& replacement : replacements) {
        msl.replace(replacement.begin,
                    replacement.end - replacement.begin,
                    replacement.text);
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    const std::uint32_t bufferSlot =
        chooseFreeBufferSlot(msl, kTextureReductionModesPreferredBufferSlot);
    const std::string param =
        ", constant uint* " + std::string(kParamName) +
        " [[buffer(" + std::to_string(bufferSlot) + ")]]";
    msl.insert(paramEnd, param);
    threadTextureReductionModesThroughHelpers(msl, kParamName);

    const std::string usingNeedle = "using namespace metal;\n";
    const std::size_t usingPos = msl.find(usingNeedle);
    const std::string helperSource =
        textureReductionHelperSource(lodBiasedHelpers);
    if (usingPos != std::string::npos) {
        msl.insert(usingPos + usingNeedle.size(), helperSource);
    } else {
        msl.insert(0, helperSource + "\n");
    }
    return true;
}

// The integer-coordinate counterpart of the sampling reflections above.
// AppGL draws into a framebuffer-attached texture in Metal's row order, so
// GL texel row y of a level that a framebuffer write produced is stored in
// Metal row h - 1 - y (GLTextureImageLevel::framebufferYFlipped), and the
// draw marks every sampled binding of such a level in its mode word. The
// samples reflect their coordinate; a texel fetch addresses the row
// directly and read the mirrored one. Each read of a sampled 2D, 2D array
// or 3D texture parameter of the entry point, and of a helper function
// that receives that texture under the same name, now passes its
// coordinate through appgl_texfetch_flip_y, which reads row h - 1 - y of
// the level the call reads when the binding's mode word carries the bit of
// that level (kTextureReductionModeFetchLevelShift): the record is kept
// per level, and a texture can hold levels of both row orders, so the
// level a call names decides, not the binding. Multisample textures keep
// their own compensation (kMsFetchFlipYHelper); storage images, texel buffers,
// arrays of textures and the textures the translator adds itself are not
// rewritten, nor is a call whose coordinate is not a uint2 / uint3
// constructor expression or whose arguments are not those of a sampled
// read. A read nested in the coordinate of another read keeps its own
// rewrite and the outer one is left as it is.
const char* const kTexelFetchOrientationHelper = R"APPGL(
static inline bool appgl_texfetch_level_flipped(uint level, uint packedMode)
{
    return ((packedMode >> (16u + min(level, 12u))) & 1u) != 0u;
}

static inline uint2 appgl_texfetch_flip_y(uint2 c, uint h, uint level, uint packedMode)
{
    return appgl_texfetch_level_flipped(level, packedMode) ? uint2(c.x, (h == 0u ? 0u : h - 1u) - c.y) : c;
}

static inline uint3 appgl_texfetch_flip_y(uint3 c, uint h, uint level, uint packedMode)
{
    return appgl_texfetch_level_flipped(level, packedMode) ? uint3(c.x, (h == 0u ? 0u : h - 1u) - c.y, c.z) : c;
}
)APPGL";

bool injectTexelFetchOrientation(std::string& msl) {
    static constexpr const char* kParamName = "_appgl_TextureReductionModes";
    static constexpr const char* kHelperName = "appgl_texfetch_flip_y";
    if (msl.find(".read(") == std::string::npos ||
        msl.find(kHelperName) != std::string::npos) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::size_t paramOpen = std::string::npos;
    std::size_t depth = 0;
    for (std::size_t i = paramEnd; i-- > 0;) {
        if (msl[i] == ')') {
            ++depth;
        } else if (msl[i] == '(') {
            if (depth == 0) {
                paramOpen = i;
                break;
            }
            --depth;
        }
    }
    if (paramOpen == std::string::npos) {
        return false;
    }

    enum class FetchKind { Texture2D, Texture2DArray, Texture3D };
    struct FetchParam {
        std::string name;
        FetchKind kind = FetchKind::Texture2D;
        std::uint32_t slot = 0;
    };
    std::vector<FetchParam> params;
    for (const std::string& param : splitTopLevelCommas(
             msl.substr(paramOpen + 1, paramEnd - paramOpen - 1))) {
        const std::size_t textureAttr = param.find("[[texture(");
        std::uint32_t slot = 0;
        if (textureAttr == std::string::npos ||
            !parseUnsignedAfter(param,
                                textureAttr + std::strlen("[[texture("),
                                slot)) {
            continue;
        }
        const std::string decl = trimCopy(param.substr(0, textureAttr));
        std::size_t nameBegin = decl.size();
        while (nameBegin > 0 && isIdentifierChar(decl[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == decl.size()) {
            continue;
        }
        const std::string name = decl.substr(nameBegin);
        const std::string type = trimCopy(decl.substr(0, nameBegin));
        if (name.rfind("appgl_", 0) == 0 || name.rfind("_appgl_", 0) == 0 ||
            type.find("access::read") != std::string::npos ||
            type.find("access::write") != std::string::npos) {
            continue;
        }
        FetchParam parsed;
        parsed.name = name;
        parsed.slot = slot;
        if (type.rfind("texture2d<", 0) == 0) {
            parsed.kind = FetchKind::Texture2D;
        } else if (type.rfind("texture2d_array<", 0) == 0) {
            parsed.kind = FetchKind::Texture2DArray;
        } else if (type.rfind("texture3d<", 0) == 0) {
            parsed.kind = FetchKind::Texture3D;
        } else {
            continue;
        }
        params.push_back(std::move(parsed));
    }
    if (params.empty()) {
        return false;
    }

    struct Replacement {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string text;
    };
    std::vector<Replacement> replacements;
    for (const FetchParam& param : params) {
        const std::string needle = param.name + ".read(";
        // A read of a 2D array takes the layer before the level.
        const std::size_t levelIndex =
            param.kind == FetchKind::Texture2DArray ? 2u : 1u;
        const char* coordinateType =
            param.kind == FetchKind::Texture3D ? "uint3(" : "uint2(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 &&
                (isIdentifierChar(msl[pos - 1]) || msl[pos - 1] == '.')) {
                pos += needle.size();
                continue;
            }
            const std::size_t open = pos + needle.size() - 1;
            std::size_t close = 0;
            if (!findMatchingParen(msl, open, close)) {
                break;
            }
            const std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            if (args.size() < levelIndex || args.size() > levelIndex + 1 ||
                args[0].rfind(coordinateType, 0) != 0) {
                pos = close + 1;
                continue;
            }
            const std::string level =
                args.size() > levelIndex ? args[levelIndex] : std::string("0");
            std::string text = param.name + ".read(" + kHelperName + "(" +
                args[0] + ", " + param.name + ".get_height(uint(" + level +
                ")), uint(" + level + "), " + kParamName + "[" +
                std::to_string(param.slot) + "u])";
            for (std::size_t i = 1; i < args.size(); ++i) {
                text += ", " + args[i];
            }
            text += ")";
            replacements.push_back({pos, close + 1, std::move(text)});
            pos = close + 1;
        }
    }
    if (replacements.empty()) {
        return false;
    }
    std::sort(replacements.begin(), replacements.end(),
              [](const Replacement& a, const Replacement& b) {
                  return a.begin < b.begin;
              });
    std::string rewritten = msl;
    for (std::size_t i = replacements.size(); i-- > 0;) {
        const bool containsNext = i + 1 < replacements.size() &&
            replacements[i + 1].begin < replacements[i].end;
        if (containsNext) {
            continue;
        }
        rewritten.replace(replacements[i].begin,
                          replacements[i].end - replacements[i].begin,
                          replacements[i].text);
    }
    if (rewritten.find(std::string(kParamName) + " [[buffer(") ==
        std::string::npos) {
        std::size_t rewrittenParamEnd = 0;
        if (!findMain0ParameterEnd(rewritten, rewrittenParamEnd)) {
            return false;
        }
        const std::uint32_t bufferSlot = chooseFreeBufferSlot(
            rewritten, kTextureReductionModesPreferredBufferSlot);
        if (rewritten.find("[[buffer(" + std::to_string(bufferSlot) +
                           ")]]") != std::string::npos) {
            return false;
        }
        rewritten.insert(rewrittenParamEnd,
                         ", constant uint* " + std::string(kParamName) +
                             " [[buffer(" + std::to_string(bufferSlot) +
                             ")]]");
    }
    threadTextureReductionModesThroughHelpers(rewritten, kParamName);
    const std::string usingNeedle = "using namespace metal;\n";
    const std::size_t usingPos = rewritten.find(usingNeedle);
    if (usingPos != std::string::npos) {
        rewritten.insert(usingPos + usingNeedle.size(),
                         kTexelFetchOrientationHelper);
    } else {
        rewritten.insert(0, std::string(kTexelFetchOrientationHelper) + "\n");
    }
    msl = std::move(rewritten);
    return true;
}

// The image counterpart of the reflections above. A framebuffer write under
// the lower-left clip origin stores a level with its rows in the render
// order (texel row j at Metal row h - 1 - j), and the draw marks a fragment
// stage's image unit bound to such a level in the mode word of its texture
// slot (bit 31, as the sampled bindings' word). imageLoad, imageStore and
// the image atomics address texel (i, j) of the bound level (GL 4.6 core
// section 8.26), so each read and write of a two-dimensional, array or
// three-dimensional image parameter of the entry point, and each texel
// index of an image's atomic companion buffer, takes its coordinate through
// appgl_image_flip_y: row h - 1 - j when the word carries the bit. A call
// whose coordinate is not a constructor expression of the coordinate type
// is left as it is, as is every multisample, cube map and one-dimensional
// image and every image the translator adds itself.
const char* const kImageRowOrderHelper = R"APPGL(
static inline bool appgl_image_rows_flipped(uint packedMode)
{
    return (packedMode & 0x80000000u) != 0u;
}

static inline uint2 appgl_image_flip_y(uint2 c, uint h, uint packedMode)
{
    return appgl_image_rows_flipped(packedMode) ? uint2(c.x, (h == 0u ? 0u : h - 1u) - c.y) : c;
}

static inline uint3 appgl_image_flip_y(uint3 c, uint h, uint packedMode)
{
    return appgl_image_rows_flipped(packedMode) ? uint3(c.x, (h == 0u ? 0u : h - 1u) - c.y, c.z) : c;
}

static inline int2 appgl_image_flip_y(int2 c, uint h, uint packedMode)
{
    return appgl_image_rows_flipped(packedMode) ? int2(c.x, int(h == 0u ? 0u : h - 1u) - c.y) : c;
}

static inline int3 appgl_image_flip_y(int3 c, uint h, uint packedMode)
{
    return appgl_image_rows_flipped(packedMode) ? int3(c.x, int(h == 0u ? 0u : h - 1u) - c.y, c.z) : c;
}
)APPGL";

bool injectImageRowOrderReflection(std::string& msl) {
    static constexpr const char* kParamName = "_appgl_TextureReductionModes";
    static constexpr const char* kHelperName = "appgl_image_flip_y";
    if (msl.find("access::") == std::string::npos ||
        msl.find(kHelperName) != std::string::npos) {
        return false;
    }
    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        return false;
    }
    std::size_t paramOpen = std::string::npos;
    std::size_t depth = 0;
    for (std::size_t i = paramEnd; i-- > 0;) {
        if (msl[i] == ')') {
            ++depth;
        } else if (msl[i] == '(') {
            if (depth == 0) {
                paramOpen = i;
                break;
            }
            --depth;
        }
    }
    if (paramOpen == std::string::npos) {
        return false;
    }
    struct ImageParam {
        std::string name;
        bool threeComponent = false;   // a coordinate with a z
        bool layered = false;          // a layer argument after it
        std::uint32_t slot = 0;
    };
    std::vector<ImageParam> params;
    for (const std::string& param : splitTopLevelCommas(
             msl.substr(paramOpen + 1, paramEnd - paramOpen - 1))) {
        const std::size_t textureAttr = param.find("[[texture(");
        std::uint32_t slot = 0;
        if (textureAttr == std::string::npos ||
            !parseUnsignedAfter(param,
                                textureAttr + std::strlen("[[texture("),
                                slot)) {
            continue;
        }
        const std::string decl = trimCopy(param.substr(0, textureAttr));
        std::size_t nameBegin = decl.size();
        while (nameBegin > 0 && isIdentifierChar(decl[nameBegin - 1])) {
            --nameBegin;
        }
        if (nameBegin == decl.size()) {
            continue;
        }
        const std::string name = decl.substr(nameBegin);
        const std::string type = trimCopy(decl.substr(0, nameBegin));
        if (name.rfind("appgl_", 0) == 0 || name.rfind("_appgl_", 0) == 0 ||
            (type.find("access::read") == std::string::npos &&
             type.find("access::write") == std::string::npos)) {
            continue;
        }
        ImageParam parsed;
        parsed.name = name;
        parsed.slot = slot;
        parsed.layered = type.rfind("texture2d_array<", 0) == 0;
        parsed.threeComponent = type.rfind("texture3d<", 0) == 0;
        if (type.rfind("texture2d<", 0) != 0 && !parsed.layered &&
            !parsed.threeComponent) {
            continue;
        }
        params.push_back(std::move(parsed));
    }
    if (params.empty()) {
        return false;
    }

    struct Replacement {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string text;
    };
    std::vector<Replacement> replacements;
    auto flippedCoordinate = [&](const ImageParam& param,
                                 const std::string& coordinate) {
        return std::string(kHelperName) + "(" + coordinate + ", " +
            param.name + ".get_height(), " + kParamName + "[" +
            std::to_string(param.slot) + "u])";
    };
    auto coordinateConstructor = [](const ImageParam& param,
                                    const std::string& arg) {
        const char* const forms2[] = {"uint2(", "int2("};
        const char* const forms3[] = {"uint3(", "int3("};
        for (const char* form : param.threeComponent ? forms3 : forms2) {
            if (arg.rfind(form, 0) == 0) {
                return true;
            }
        }
        return false;
    };
    for (const ImageParam& param : params) {
        // name.read(coordinate[, layer]) and name.write(value,
        // coordinate[, layer]).
        for (const bool write : {false, true}) {
            const std::string needle =
                param.name + (write ? ".write(" : ".read(");
            const std::size_t coordinateIndex = write ? 1u : 0u;
            std::size_t pos = 0;
            while ((pos = msl.find(needle, pos)) != std::string::npos) {
                if (pos > 0 &&
                    (isIdentifierChar(msl[pos - 1]) || msl[pos - 1] == '.')) {
                    pos += needle.size();
                    continue;
                }
                const std::size_t open = pos + needle.size() - 1;
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close)) {
                    break;
                }
                std::vector<std::string> args =
                    splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
                for (std::string& arg : args) {
                    arg = trimCopy(arg);
                }
                if (args.size() <= coordinateIndex ||
                    !coordinateConstructor(param, args[coordinateIndex])) {
                    pos = close + 1;
                    continue;
                }
                args[coordinateIndex] =
                    flippedCoordinate(param, args[coordinateIndex]);
                std::string text = needle;
                for (std::size_t i = 0; i < args.size(); ++i) {
                    if (i > 0) {
                        text += ", ";
                    }
                    text += args[i];
                }
                text += ")";
                replacements.push_back({pos, close + 1, std::move(text)});
                pos = close + 1;
            }
        }
        // The texel index of an atomic's companion buffer:
        // spvImage2DAtomicCoord(coordinate, name).
        if (!param.layered && !param.threeComponent) {
            const std::string needle = "spvImage2DAtomicCoord(";
            std::size_t pos = 0;
            while ((pos = msl.find(needle, pos)) != std::string::npos) {
                if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                    pos += needle.size();
                    continue;
                }
                const std::size_t open = pos + needle.size() - 1;
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close)) {
                    break;
                }
                std::vector<std::string> args =
                    splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
                for (std::string& arg : args) {
                    arg = trimCopy(arg);
                }
                // The coordinate is the image's own (int2 or uint2).
                if (args.size() != 2u || args[1] != param.name ||
                    args[0].empty() ||
                    args[0].find("...") != std::string::npos) {
                    pos = close + 1;
                    continue;
                }
                replacements.push_back(
                    {pos, close + 1,
                     needle + flippedCoordinate(param, args[0]) + ", " +
                         args[1] + ")"});
                pos = close + 1;
            }
        }
    }
    if (replacements.empty()) {
        return false;
    }
    std::sort(replacements.begin(), replacements.end(),
              [](const Replacement& a, const Replacement& b) {
                  return a.begin < b.begin;
              });
    std::string rewritten = msl;
    for (std::size_t i = replacements.size(); i-- > 0;) {
        // A call nested in another rewritten call keeps its own rewrite and
        // the outer one is left as it is.
        const bool containsNext = i + 1 < replacements.size() &&
            replacements[i + 1].begin < replacements[i].end;
        if (containsNext) {
            continue;
        }
        rewritten.replace(replacements[i].begin,
                          replacements[i].end - replacements[i].begin,
                          replacements[i].text);
    }
    if (rewritten.find(std::string(kParamName) + " [[buffer(") ==
        std::string::npos) {
        std::size_t rewrittenParamEnd = 0;
        if (!findMain0ParameterEnd(rewritten, rewrittenParamEnd)) {
            return false;
        }
        const std::uint32_t bufferSlot = chooseFreeBufferSlot(
            rewritten, kTextureReductionModesPreferredBufferSlot);
        if (rewritten.find("[[buffer(" + std::to_string(bufferSlot) +
                           ")]]") != std::string::npos) {
            return false;
        }
        rewritten.insert(rewrittenParamEnd,
                         ", constant uint* " + std::string(kParamName) +
                             " [[buffer(" + std::to_string(bufferSlot) +
                             ")]]");
    }
    threadTextureReductionModesThroughHelpers(rewritten, kParamName);
    const std::string usingNeedle = "using namespace metal;\n";
    const std::size_t usingPos = rewritten.find(usingNeedle);
    if (usingPos != std::string::npos) {
        rewritten.insert(usingPos + usingNeedle.size(), kImageRowOrderHelper);
    } else {
        rewritten.insert(0, std::string(kImageRowOrderHelper) + "\n");
    }
    msl = std::move(rewritten);
    return true;
}

bool rewriteTextureSampleLodBiasArg(const std::string& arg,
                                     const std::string& bufferName,
                                     const std::string& implicitCorrectionName,
                                     const std::string& slot,
                                     std::string& replacement,
                                    bool* usedImplicitCorrection) {
    const std::string trimmed = trimCopy(arg);
    const bool isLevel = trimmed.rfind("level", 0) == 0;
    const bool isBias = trimmed.rfind("bias", 0) == 0;
    if (!isLevel && !isBias) {
        return false;
    }
    const char* intrinsic = isLevel ? "level" : "bias";
    const std::size_t intrinsicLen = std::strlen(intrinsic);
    if (trimmed.size() <= intrinsicLen ||
        (trimmed[intrinsicLen] != '(' &&
         !std::isspace(static_cast<unsigned char>(trimmed[intrinsicLen])))) {
        return false;
    }
    std::size_t open = intrinsicLen;
    while (open < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[open]))) {
        ++open;
    }
    if (open >= trimmed.size() || trimmed[open] != '(') {
        return false;
    }
    std::size_t close = 0;
    if (!findMatchingParen(trimmed, open, close)) {
        return false;
    }
    std::size_t tail = close + 1;
    while (tail < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[tail]))) {
        ++tail;
    }
    if (tail != trimmed.size()) {
        return false;
    }
    const std::string inner = trimCopy(trimmed.substr(open + 1, close - open - 1));
    if (inner.empty()) {
        return false;
    }
    const std::string biased =
        "((" + inner + ") + " + bufferName + "[" + slot + "])";
    if (isLevel) {
        replacement = "level(max(0.0, " + biased + "))";
    } else {
        replacement = "bias((" + biased + ") + " + implicitCorrectionName + ")";
        if (usedImplicitCorrection != nullptr) {
            *usedImplicitCorrection = true;
        }
    }
    return true;
}

bool rewriteTextureSampleGradientArg(
    const std::string& arg,
    const std::string& bufferName,
    const std::string& implicitCorrectionName,
    const std::string& slot,
    std::string& replacement) {
    const std::string trimmed = trimCopy(arg);
    const char* intrinsic = nullptr;
    // Scaling both derivatives by two to the power b raises the level of
    // detail computed from them by b (GL 4.6 section 8.14.1: the scale factor
    // grows linearly with the derivatives). For a cube map the face is chosen
    // by the coordinate alone, and the derivatives of the face coordinates
    // are linear in the derivatives of the direction (section 8.13), so the
    // rule holds for gradientcube as for gradient2d and gradient3d.
    if (trimmed.rfind("gradient2d", 0) == 0) {
        intrinsic = "gradient2d";
    } else if (trimmed.rfind("gradient3d", 0) == 0) {
        intrinsic = "gradient3d";
    } else if (trimmed.rfind("gradientcube", 0) == 0) {
        intrinsic = "gradientcube";
    } else {
        return false;
    }

    const std::size_t intrinsicLen = std::strlen(intrinsic);
    if (trimmed.size() <= intrinsicLen ||
        (trimmed[intrinsicLen] != '(' &&
         !std::isspace(static_cast<unsigned char>(trimmed[intrinsicLen])))) {
        return false;
    }
    std::size_t open = intrinsicLen;
    while (open < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[open]))) {
        ++open;
    }
    if (open >= trimmed.size() || trimmed[open] != '(') {
        return false;
    }
    std::size_t close = 0;
    if (!findMatchingParen(trimmed, open, close)) {
        return false;
    }
    std::size_t tail = close + 1;
    while (tail < trimmed.size() &&
           std::isspace(static_cast<unsigned char>(trimmed[tail]))) {
        ++tail;
    }
    if (tail != trimmed.size() ||
        trimmed.find(bufferName) != std::string::npos ||
        trimmed.find(implicitCorrectionName) != std::string::npos) {
        return false;
    }

    std::vector<std::string> derivatives = splitTopLevelCommas(
        trimmed.substr(open + 1, close - open - 1));
    if (derivatives.size() != 2u ||
        trimCopy(derivatives[0]).empty() ||
        trimCopy(derivatives[1]).empty()) {
        return false;
    }
    const std::string totalBias =
        "(" + bufferName + "[" + slot + "] + " +
        implicitCorrectionName + ")";
    const std::string derivativeScale = "exp2(" + totalBias + ")";
    replacement = std::string(intrinsic) + "((" +
        trimCopy(derivatives[0]) + ") * " + derivativeScale + ", (" +
        trimCopy(derivatives[1]) + ") * " + derivativeScale + ")";
    return true;
}

void threadTextureLodBiasParamsThroughHelpers(
    std::string& msl,
    const std::string& lodBiasesName,
    const std::string& implicitCorrectionName) {
    const std::vector<MslFunctionDefinition> functions =
        findTopLevelFunctionDefinitions(msl);
    if (functions.empty()) {
        return;
    }

    const bool hasImplicitCorrection = !implicitCorrectionName.empty();
    std::unordered_set<std::string> needsParams;
    for (const auto& fn : functions) {
        const std::string body =
            msl.substr(fn.bodyOpen + 1, fn.bodyClose - fn.bodyOpen - 1);
        if (body.find(lodBiasesName) != std::string::npos ||
            (hasImplicitCorrection &&
             body.find(implicitCorrectionName) != std::string::npos)) {
            needsParams.insert(fn.name);
        }
    }

    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& fn : functions) {
            if (needsParams.find(fn.name) != needsParams.end()) {
                continue;
            }
            for (const auto& callee : needsParams) {
                if (containsFunctionCallInRange(
                        msl, fn.bodyOpen + 1, fn.bodyClose, callee)) {
                    needsParams.insert(fn.name);
                    changed = true;
                    break;
                }
            }
        }
    }
    if (needsParams.empty()) {
        return;
    }

    struct Insertion {
        std::size_t pos = 0;
        std::string text;
    };
    std::vector<Insertion> insertions;
    std::string helperParams = "constant float* " + lodBiasesName;
    std::string callParams = ", " + lodBiasesName;
    if (hasImplicitCorrection) {
        helperParams += ", constant float& " + implicitCorrectionName;
        callParams += ", " + implicitCorrectionName;
    }

    for (const auto& fn : functions) {
        for (const auto& callee : needsParams) {
            if (callee == fn.name && callee != "main0") {
                continue;
            }
            std::size_t pos = fn.bodyOpen + 1;
            while ((pos = msl.find(callee, pos)) != std::string::npos &&
                   pos < fn.bodyClose) {
                const std::size_t afterName = pos + callee.size();
                if ((pos > 0 && isIdentifierChar(msl[pos - 1])) ||
                    (afterName < msl.size() && isIdentifierChar(msl[afterName]))) {
                    pos = afterName;
                    continue;
                }
                std::size_t open = afterName;
                while (open < fn.bodyClose &&
                       std::isspace(static_cast<unsigned char>(msl[open]))) {
                    ++open;
                }
                if (open >= fn.bodyClose || msl[open] != '(') {
                    pos = afterName;
                    continue;
                }
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close) || close > fn.bodyClose) {
                    break;
                }
                const std::string args = msl.substr(open + 1, close - open - 1);
                const bool alreadyThreaded =
                    args.find(lodBiasesName) != std::string::npos ||
                    (hasImplicitCorrection &&
                     args.find(implicitCorrectionName) != std::string::npos);
                if (!alreadyThreaded) {
                    const std::string trimmed = trimCopy(args);
                    const std::string emptyArgs =
                        lodBiasesName +
                        (hasImplicitCorrection
                             ? ", " + implicitCorrectionName
                             : std::string());
                    insertions.push_back({
                        close,
                        trimmed.empty() ? emptyArgs : callParams});
                }
                pos = close + 1;
            }
        }

        if (fn.name == "main0" ||
            needsParams.find(fn.name) == needsParams.end()) {
            continue;
        }
        const std::string params =
            msl.substr(fn.paramOpen + 1, fn.paramClose - fn.paramOpen - 1);
        const bool alreadyThreaded =
            params.find(lodBiasesName) != std::string::npos ||
            (hasImplicitCorrection &&
             params.find(implicitCorrectionName) != std::string::npos);
        if (alreadyThreaded) {
            continue;
        }
        insertions.push_back({
            fn.paramClose,
            trimCopy(params).empty() ? helperParams : ", " + helperParams});
    }

    std::sort(insertions.begin(), insertions.end(),
              [](const Insertion& a, const Insertion& b) {
                  return a.pos > b.pos;
              });
    for (const auto& insertion : insertions) {
        msl.insert(insertion.pos, insertion.text);
    }
}

// textureQueryLod (GL_ARB_texture_query_lod; GLSL 4.60 section 8.9.1)
// returns in y the level of detail lambda prime of GL 4.6 core section
// 8.14.1 equation 8.8, after the texture's TEXTURE_LOD_BIAS and before the
// TEXTURE_MIN_LOD / TEXTURE_MAX_LOD clamp, and in x the level a lookup with
// the same coordinate accesses, from that value clamped. SPIRV-Cross emits
// them as Metal's calculate_unclamped_lod and calculate_clamped_lod of the
// coordinate, which see only its derivatives, while the texture's bias
// reaches the colour lookups of this program through the bias buffer. So
// the unclamped call gains the bias, and the clamped call reads the
// coordinate scaled by two to the power of the bias: scaling the
// derivatives raises the level of detail they give by the bias before
// Metal clamps it, as a lookup's bias option does. A cube map's direction
// gives the same level at any scale, so the clamped call of a cube map
// keeps its coordinate. A call that already reads the bias is left as it
// is. Returns the number of calls rewritten.
std::size_t rewriteTextureLodQueryBias(
    std::string& msl,
    const std::vector<TextureReductionParam>& params,
    const std::string& biasName) {
    std::size_t rewritten = 0;
    for (const TextureReductionParam& param : params) {
        const std::string bias =
            biasName + "[" + std::to_string(param.slot) + "u]";
        const bool scaleCoordinate =
            param.kind == TextureReductionTextureKind::Texture2D ||
            param.kind == TextureReductionTextureKind::Texture2DArray ||
            param.kind == TextureReductionTextureKind::Texture3D;
        for (const bool clamped : {true, false}) {
            if (clamped && !scaleCoordinate) {
                continue;
            }
            const std::string call = clamped ? ".calculate_clamped_lod("
                                             : ".calculate_unclamped_lod(";
            const std::string needle = param.name + call;
            std::size_t pos = 0;
            while ((pos = msl.find(needle, pos)) != std::string::npos) {
                if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                    pos += needle.size();
                    continue;
                }
                const std::size_t open = pos + needle.size() - 1;
                std::size_t close = 0;
                if (!findMatchingParen(msl, open, close)) {
                    break;
                }
                const std::string inner = msl.substr(open + 1, close - open - 1);
                const std::vector<std::string> args = splitTopLevelCommas(inner);
                const std::string addedBias = " + " + bias + ")";
                const bool alreadyBiased =
                    inner.find(biasName) != std::string::npos ||
                    msl.compare(close + 1, addedBias.size(), addedBias) == 0;
                if (args.size() != 2u || alreadyBiased) {
                    pos = close + 1;
                    continue;
                }
                const std::string replacement = clamped
                    ? param.name + call + args[0] + ", (" + args[1] +
                          ") * exp2(" + bias + "))"
                    : "(" + param.name + call + args[0] + ", " + args[1] +
                          ")" + addedBias;
                msl.replace(pos, close + 1 - pos, replacement);
                pos += replacement.size();
                ++rewritten;
            }
        }
    }
    return rewritten;
}

// The depth textures stay out of this pass. SPIRV-Cross declares each with
// its plain texture type and casts it to its depth type with spvDepthCast()
// at its comparisons, which take the texture's bias through the comparison
// control (injectDepthCompareControl); a query of a depth texture's level of
// detail reads no bias. A depth texture is one of the module (named in
// depthResourceNames) or an entry-point texture main0's body casts, the
// entry-point receivers of that control.
bool injectTextureLodBiases(
    std::string& msl,
    bool applyImplicitLodBias,
    const std::unordered_set<std::string>& depthResourceNames) {
    static constexpr const char* kParamName = "_appgl_TextureLodBiases";
    static constexpr const char* kImplicitCorrectionName =
        "_appgl_ImplicitLodBiasCorrection";
    const bool hasReductionLodBiasReference =
        msl.find(kParamName) != std::string::npos;
    const bool hasLodQuery =
        msl.find(".calculate_clamped_lod(") != std::string::npos ||
        msl.find(".calculate_unclamped_lod(") != std::string::npos;
    if (!hasReductionLodBiasReference &&
        msl.find(".sample(") == std::string::npos && !hasLodQuery) {
        return false;
    }
    const std::string originalMsl = msl;
    std::vector<TextureReductionParam> params = textureReductionParams(msl);
    std::size_t main0ParamEnd = 0;
    std::size_t main0BodyOpen = 0;
    std::size_t main0BodyClose = 0;
    bool main0BodyFound = false;
    if (findMain0ParameterEnd(msl, main0ParamEnd)) {
        main0BodyOpen = main0ParamEnd + 1;
        while (main0BodyOpen < msl.size() &&
               std::isspace(static_cast<unsigned char>(msl[main0BodyOpen]))) {
            ++main0BodyOpen;
        }
        main0BodyFound = findMatchingBrace(msl, main0BodyOpen, main0BodyClose);
    }
    params.erase(
        std::remove_if(
            params.begin(), params.end(),
            [&](const TextureReductionParam& param) {
                if (depthResourceNames.count(param.name) != 0u) {
                    return true;
                }
                if (!main0BodyFound) {
                    return false;
                }
                const std::size_t cast =
                    msl.find("spvDepthCast(" + param.name + ")", main0BodyOpen);
                return cast != std::string::npos && cast < main0BodyClose;
            }),
        params.end());
    if (params.empty()) {
        return false;
    }
    const std::size_t lodQueryRewrites =
        hasLodQuery ? rewriteTextureLodQueryBias(msl, params, kParamName) : 0u;

    struct Replacement {
        std::size_t begin = 0;
        std::size_t end = 0;
        std::string text;
    };
    std::vector<Replacement> replacements;
    bool needsImplicitCorrection =
        msl.find(kImplicitCorrectionName) != std::string::npos;
    for (const TextureReductionParam& param : params) {
        const std::string needle = param.name + ".sample(";
        std::size_t pos = 0;
        while ((pos = msl.find(needle, pos)) != std::string::npos) {
            if (pos > 0 && isIdentifierChar(msl[pos - 1])) {
                pos += needle.size();
                continue;
            }
            const std::size_t open = pos + param.name.size() + std::strlen(".sample");
            std::size_t close = 0;
            if (!findMatchingParen(msl, open, close)) {
                pos += needle.size();
                continue;
            }
            std::vector<std::string> args =
                splitTopLevelCommas(msl.substr(open + 1, close - open - 1));
            bool changed = false;
            bool hasExplicitLodControl = false;
            bool hasRewrittenLevelOrBias = false;
            const std::string slot = std::to_string(param.slot) + "u";
            for (std::string& arg : args) {
                std::string rewritten;
                if (rewriteTextureSampleLodBiasArg(
                        arg,
                        kParamName,
                        kImplicitCorrectionName,
                        slot,
                        rewritten,
                        &needsImplicitCorrection)) {
                    arg = std::move(rewritten);
                    changed = true;
                    hasExplicitLodControl = true;
                    hasRewrittenLevelOrBias = true;
                }
            }
            for (std::string& arg : args) {
                const std::string trimmed = trimCopy(arg);
                if (trimmed.rfind("gradient", 0) != 0) {
                    continue;
                }
                hasExplicitLodControl = true;
                if (hasRewrittenLevelOrBias) {
                    continue;
                }
                std::string rewritten;
                if (rewriteTextureSampleGradientArg(
                        arg,
                        kParamName,
                        kImplicitCorrectionName,
                        slot,
                        rewritten)) {
                    arg = std::move(rewritten);
                    changed = true;
                    needsImplicitCorrection = true;
                }
            }
            const bool supportsMetalBias =
                param.kind != TextureReductionTextureKind::Texture1D &&
                param.kind != TextureReductionTextureKind::Texture1DArray;
            if (!hasExplicitLodControl &&
                applyImplicitLodBias &&
                supportsMetalBias) {
                // An array texture's layer follows the coordinate, so the
                // bias option comes after it: sample(sampler, coord, layer,
                // bias) for 2D and cube-map arrays.
                const std::size_t insertIndex =
                    param.kind == TextureReductionTextureKind::Texture1DArray ||
                    param.kind == TextureReductionTextureKind::Texture2DArray ||
                    param.kind == TextureReductionTextureKind::TextureCubeArray
                        ? 3u
                        : 2u;
                if (args.size() >= insertIndex) {
                    args.insert(
                        args.begin() + static_cast<std::ptrdiff_t>(insertIndex),
                        "bias((" + std::string(kParamName) + "[" + slot +
                            "]) + " + kImplicitCorrectionName + ")");
                    changed = true;
                    needsImplicitCorrection = true;
                }
            }
            if (changed) {
                std::string replacement = param.name + ".sample(";
                for (std::size_t i = 0; i < args.size(); ++i) {
                    if (i > 0) {
                        replacement += ", ";
                    }
                    replacement += trimCopy(args[i]);
                }
                replacement += ")";
                replacements.push_back({pos, close + 1, std::move(replacement)});
            }
            pos = close + 1;
        }
    }
    if (replacements.empty() && !hasReductionLodBiasReference &&
        lodQueryRewrites == 0u) {
        return false;
    }

    std::sort(replacements.begin(), replacements.end(),
              [](const Replacement& a, const Replacement& b) {
                  return a.begin > b.begin;
              });
    for (const Replacement& replacement : replacements) {
        msl.replace(replacement.begin,
                    replacement.end - replacement.begin,
                    replacement.text);
    }

    std::size_t paramEnd = 0;
    if (!findMain0ParameterEnd(msl, paramEnd)) {
        msl = originalMsl;
        return false;
    }
    const std::size_t mainPos = msl.find("main0(");
    const std::string mainParams =
        mainPos != std::string::npos && mainPos < paramEnd
            ? msl.substr(mainPos, paramEnd - mainPos)
            : std::string();
    const bool hasLodBiasParam =
        mainParams.find(kParamName) != std::string::npos;
    const bool hasImplicitCorrectionParam =
        mainParams.find(kImplicitCorrectionName) != std::string::npos;
    std::string param;
    if (!hasLodBiasParam) {
        const std::uint32_t bufferSlot =
            chooseFreeBufferSlot(msl, kTextureLodBiasesPreferredBufferSlot);
        param =
            ", constant float* " + std::string(kParamName) +
            " [[buffer(" + std::to_string(bufferSlot) + ")]]";
    }
    if (needsImplicitCorrection && !hasImplicitCorrectionParam) {
        std::string withLodBiasParam = msl;
        if (!param.empty()) {
            withLodBiasParam.insert(paramEnd, param);
        }
        const std::uint32_t correctionSlot =
            chooseFreeBufferSlot(withLodBiasParam,
                                 kImplicitLodBiasCorrectionPreferredBufferSlot);
        param += ", constant float& " +
            std::string(kImplicitCorrectionName) +
            " [[buffer(" + std::to_string(correctionSlot) + ")]]";
    }
    if (!param.empty()) {
        msl.insert(paramEnd, param);
    }
    threadTextureLodBiasParamsThroughHelpers(
        msl,
        kParamName,
        needsImplicitCorrection ? kImplicitCorrectionName : "");
    return true;
}

void ensureGlslangInit() {
    std::call_once(g_glslangInitFlag, []() {
        glslang::InitializeProcess();
    });
}

EShLanguage glStageToEsh(GLenum stage) {
    switch (stage) {
        case GL_VERTEX_SHADER:          return EShLangVertex;
        case GL_FRAGMENT_SHADER:        return EShLangFragment;
        case GL_GEOMETRY_SHADER:        return EShLangGeometry;
        case GL_TESS_CONTROL_SHADER:    return EShLangTessControl;
        case GL_TESS_EVALUATION_SHADER: return EShLangTessEvaluation;
        case GL_COMPUTE_SHADER:         return EShLangCompute;
        case GL_TASK_SHADER_EXT:        return EShLangTask;
        case GL_MESH_SHADER_EXT:        return EShLangMesh;
        default:                        return EShLangVertex;
    }
}

spv::ExecutionModel glStageToSpvModel(GLenum stage) {
    switch (stage) {
        case GL_VERTEX_SHADER:          return spv::ExecutionModelVertex;
        case GL_FRAGMENT_SHADER:        return spv::ExecutionModelFragment;
        case GL_GEOMETRY_SHADER:        return spv::ExecutionModelGeometry;
        case GL_TESS_CONTROL_SHADER:    return spv::ExecutionModelTessellationControl;
        case GL_TESS_EVALUATION_SHADER: return spv::ExecutionModelTessellationEvaluation;
        case GL_COMPUTE_SHADER:         return spv::ExecutionModelGLCompute;
        case GL_TASK_SHADER_EXT:        return spv::ExecutionModelTaskEXT;
        case GL_MESH_SHADER_EXT:        return spv::ExecutionModelMeshEXT;
        default:                        return spv::ExecutionModelVertex;
    }
}

GLenum spirvBaseTypeToGL(const spirv_cross::SPIRType& type) {
    using BT = spirv_cross::SPIRType::BaseType;
    if (type.basetype == BT::Float) {
        if (type.columns > 1) {
            // Matrix types — columns × vecsize (rows).
            // GL uses "matCxR" naming where C = columns, R = rows.
            if (type.columns == 2 && type.vecsize == 2) return GL_FLOAT_MAT2;
            if (type.columns == 2 && type.vecsize == 3) return GL_FLOAT_MAT2x3;
            if (type.columns == 2 && type.vecsize == 4) return GL_FLOAT_MAT2x4;
            if (type.columns == 3 && type.vecsize == 2) return GL_FLOAT_MAT3x2;
            if (type.columns == 3 && type.vecsize == 3) return GL_FLOAT_MAT3;
            if (type.columns == 3 && type.vecsize == 4) return GL_FLOAT_MAT3x4;
            if (type.columns == 4 && type.vecsize == 2) return GL_FLOAT_MAT4x2;
            if (type.columns == 4 && type.vecsize == 3) return GL_FLOAT_MAT4x3;
            if (type.columns == 4 && type.vecsize == 4) return GL_FLOAT_MAT4;
            return GL_FLOAT_MAT4;
        }
        switch (type.vecsize) {
            case 1: return GL_FLOAT;
            case 2: return GL_FLOAT_VEC2;
            case 3: return GL_FLOAT_VEC3;
            case 4: return GL_FLOAT_VEC4;
            default: return GL_FLOAT;
        }
    }
    if (type.basetype == BT::Double) {
        if (type.columns > 1) {
            // Matrix types — columns × vecsize (rows).
            // GL uses "dmatCxR" naming where C = columns, R = rows.
            if (type.columns == 2 && type.vecsize == 2) return GL_DOUBLE_MAT2;
            if (type.columns == 2 && type.vecsize == 3) return GL_DOUBLE_MAT2x3;
            if (type.columns == 2 && type.vecsize == 4) return GL_DOUBLE_MAT2x4;
            if (type.columns == 3 && type.vecsize == 2) return GL_DOUBLE_MAT3x2;
            if (type.columns == 3 && type.vecsize == 3) return GL_DOUBLE_MAT3;
            if (type.columns == 3 && type.vecsize == 4) return GL_DOUBLE_MAT3x4;
            if (type.columns == 4 && type.vecsize == 2) return GL_DOUBLE_MAT4x2;
            if (type.columns == 4 && type.vecsize == 3) return GL_DOUBLE_MAT4x3;
            if (type.columns == 4 && type.vecsize == 4) return GL_DOUBLE_MAT4;
            return GL_DOUBLE_MAT4;
        }
        switch (type.vecsize) {
            case 1: return GL_DOUBLE;
            case 2: return GL_DOUBLE_VEC2;
            case 3: return GL_DOUBLE_VEC3;
            case 4: return GL_DOUBLE_VEC4;
            default: return GL_DOUBLE;
        }
    }
    if (type.basetype == BT::Int64 || type.basetype == BT::UInt64) {
        const bool s = type.basetype == BT::Int64;
        switch (type.vecsize) {
            case 1: return s ? GL_INT64_ARB : GL_UNSIGNED_INT64_ARB;
            case 2: return s ? GL_INT64_VEC2_ARB : GL_UNSIGNED_INT64_VEC2_ARB;
            case 3: return s ? GL_INT64_VEC3_ARB : GL_UNSIGNED_INT64_VEC3_ARB;
            case 4: return s ? GL_INT64_VEC4_ARB : GL_UNSIGNED_INT64_VEC4_ARB;
            default: return s ? GL_INT64_ARB : GL_UNSIGNED_INT64_ARB;
        }
    }
    if (type.basetype == BT::Int) {
        switch (type.vecsize) {
            case 1: return GL_INT;
            case 2: return GL_INT_VEC2;
            case 3: return GL_INT_VEC3;
            case 4: return GL_INT_VEC4;
            default: return GL_INT;
        }
    }
    if (type.basetype == BT::UInt) {
        switch (type.vecsize) {
            case 1: return GL_UNSIGNED_INT;
            case 2: return GL_UNSIGNED_INT_VEC2;
            case 3: return GL_UNSIGNED_INT_VEC3;
            case 4: return GL_UNSIGNED_INT_VEC4;
            default: return GL_UNSIGNED_INT;
        }
    }
    if (type.basetype == BT::Boolean) {
        switch (type.vecsize) {
            case 1: return GL_BOOL;
            case 2: return GL_BOOL_VEC2;
            case 3: return GL_BOOL_VEC3;
            case 4: return GL_BOOL_VEC4;
            default: return GL_BOOL;
        }
    }
    if (type.basetype == BT::SampledImage || type.basetype == BT::Image) {
        return GL_SAMPLER_2D;
    }
    return GL_FLOAT;
}

bool spirvModuleDeclaresFp64(const std::uint32_t* spirv,
                             std::size_t wordCount) {
    if (spirv == nullptr || wordCount <= 5) {
        return false;
    }
    std::size_t cursor = 5;  // SPIR-V header.
    while (cursor < wordCount) {
        const std::uint32_t first = spirv[cursor];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t length = static_cast<std::uint16_t>(first >> 16u);
        if (length == 0 || cursor + length > wordCount) {
            break;
        }
        const std::uint32_t* inst = spirv + cursor;
        if (static_cast<spv::Op>(op) == spv::OpTypeFloat &&
            length >= 3 && inst[2] == 64u) {
            return true;
        }
        cursor += length;
    }
    return false;
}

// True when the module discards (OpKill or OpTerminateInvocation) and
// updates memory atomically (an atomic store, exchange or read-modify-write
// operation) and makes no compare-exchange: with the cross-compiler's
// discard checks a skipped compare-exchange leaves its result unset, and a
// loop that waits on that result might not end.
bool spirvModuleDiscardsWithAtomicUpdates(const std::uint32_t* spirv,
                                          std::size_t wordCount) {
    if (spirv == nullptr || wordCount <= 5) {
        return false;
    }
    bool discards = false;
    bool updatesAtomically = false;
    std::size_t cursor = 5;  // SPIR-V header.
    while (cursor < wordCount) {
        const std::uint32_t first = spirv[cursor];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t length = static_cast<std::uint16_t>(first >> 16u);
        if (length == 0 || cursor + length > wordCount) {
            break;
        }
        switch (static_cast<spv::Op>(op)) {
        case spv::OpKill:
        case spv::OpTerminateInvocation:
            discards = true;
            break;
        case spv::OpAtomicCompareExchange:
        case spv::OpAtomicCompareExchangeWeak:
            return false;
        case spv::OpAtomicStore:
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
        case spv::OpAtomicFlagTestAndSet:
        case spv::OpAtomicFlagClear:
        case spv::OpAtomicFMinEXT:
        case spv::OpAtomicFMaxEXT:
        case spv::OpAtomicFAddEXT:
            updatesAtomically = true;
            break;
        default:
            break;
        }
        cursor += length;
    }
    return discards && updatesAtomically;
}

// True when an image atomic of the module addresses an element of an image
// array: an OpImageTexelPointer whose image is an access chain into a
// variable whose type is an array of images (or an array of such arrays).
// Below MSL 3.1 the cross-compiler emulates the atomics of a storage image
// in a buffer per image variable, and an array of images has no such
// buffer: it refuses the stage.
bool spirvModuleHasImageArrayAtomics(const std::uint32_t* spirv,
                                     std::size_t wordCount) {
    if (spirv == nullptr || wordCount <= 5) {
        return false;
    }
    std::unordered_set<std::uint32_t> imageTypes;
    std::unordered_set<std::uint32_t> imageArrayTypes;
    std::unordered_set<std::uint32_t> imageArrayPointerTypes;
    // The variables of those types and the access chains into them.
    std::unordered_set<std::uint32_t> imageArrayPointers;
    std::size_t cursor = 5;  // SPIR-V header.
    while (cursor < wordCount) {
        const std::uint32_t first = spirv[cursor];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t length = static_cast<std::uint16_t>(first >> 16u);
        if (length == 0 || cursor + length > wordCount) {
            break;
        }
        const std::uint32_t* inst = spirv + cursor;
        switch (static_cast<spv::Op>(op)) {
        case spv::OpTypeImage:
            if (length >= 2) {
                imageTypes.insert(inst[1]);
            }
            break;
        case spv::OpTypeArray:
        case spv::OpTypeRuntimeArray:
            if (length >= 3 && (imageTypes.count(inst[2]) != 0 ||
                                imageArrayTypes.count(inst[2]) != 0)) {
                imageArrayTypes.insert(inst[1]);
            }
            break;
        case spv::OpTypePointer:
            if (length >= 4 && imageArrayTypes.count(inst[3]) != 0) {
                imageArrayPointerTypes.insert(inst[1]);
            }
            break;
        case spv::OpVariable:
            if (length >= 3 && imageArrayPointerTypes.count(inst[1]) != 0) {
                imageArrayPointers.insert(inst[2]);
            }
            break;
        case spv::OpAccessChain:
        case spv::OpInBoundsAccessChain:
            if (length >= 4 && imageArrayPointers.count(inst[3]) != 0) {
                imageArrayPointers.insert(inst[2]);
            }
            break;
        case spv::OpImageTexelPointer:
            if (length >= 4 && imageArrayPointers.count(inst[3]) != 0) {
                return true;
            }
            break;
        default:
            break;
        }
        cursor += length;
    }
    return false;
}

bool spirvTypeUsesFp64(spirv_cross::Compiler& compiler,
                       const spirv_cross::SPIRType& type,
                       std::unordered_set<std::uint32_t>& visiting) {
    if (type.basetype == spirv_cross::SPIRType::Double) {
        return true;
    }
    if (type.self != 0 && !visiting.insert(type.self).second) {
        return false;
    }
    if ((type.basetype == spirv_cross::SPIRType::Image ||
         type.basetype == spirv_cross::SPIRType::SampledImage) &&
        type.image.type != 0) {
        if (spirvTypeUsesFp64(compiler, compiler.get_type(type.image.type),
                              visiting)) {
            return true;
        }
    }
    for (std::uint32_t memberTypeId : type.member_types) {
        if (spirvTypeUsesFp64(compiler, compiler.get_type(memberTypeId),
                              visiting)) {
            return true;
        }
    }
    return false;
}

bool spirvTypeUsesFp64(spirv_cross::Compiler& compiler,
                       const spirv_cross::SPIRType& type) {
    std::unordered_set<std::uint32_t> visiting;
    return spirvTypeUsesFp64(compiler, type, visiting);
}

bool resourcesUseFragmentShadingRateBuiltins(
        const spirv_cross::ShaderResources& resources) {
    auto contains = [](const auto& builtins) {
        for (const auto& builtin : builtins) {
            if (builtin.builtin == spv::BuiltInShadingRateKHR ||
                builtin.builtin == spv::BuiltInPrimitiveShadingRateKHR) {
                return true;
            }
        }
        return false;
    };
    return contains(resources.builtin_inputs) ||
           contains(resources.builtin_outputs);
}

bool resourcesUseMultiviewBuiltins(
        const spirv_cross::ShaderResources& resources) {
    auto contains = [](const auto& builtins) {
        for (const auto& builtin : builtins) {
            if (builtin.builtin == spv::BuiltInViewIndex) {
                return true;
            }
        }
        return false;
    };
    return contains(resources.builtin_inputs) ||
           contains(resources.builtin_outputs);
}

bool resourcesUse1DImages(spirv_cross::Compiler& compiler,
                          const spirv_cross::ShaderResources& resources) {
    auto contains1DImage = [&](const auto& images) {
        for (const auto& image : images) {
            const auto& type = compiler.get_type(image.type_id);
            if ((type.basetype == spirv_cross::SPIRType::Image ||
                 type.basetype == spirv_cross::SPIRType::SampledImage) &&
                type.image.dim == spv::Dim1D) {
                return true;
            }
        }
        return false;
    };
    return contains1DImage(resources.sampled_images) ||
           contains1DImage(resources.separate_images) ||
           contains1DImage(resources.storage_images);
}

bool isDefaultUniformBlockResource(spirv_cross::Compiler& compiler,
                                   const spirv_cross::Resource& resource) {
    const auto& blockType = compiler.get_type(resource.base_type_id);
    const std::string typeName = compiler.get_name(blockType.self);
    return resource.name == "_DefaultUniforms" || typeName == "_DefaultUniforms";
}

// GL_ARB_bindless_texture: a descriptor table of the lookups a module makes
// through sampler or image values (the front end's lowering): an unsized
// array of combined image samplers or of storage images in descriptor set 7,
// named appgl_bt_<form>. Such a table is bound by the draw, not by a texture
// unit or an image unit.
bool isBindlessDescriptorTable(spirv_cross::Compiler& compiler,
                               const spirv_cross::Resource& resource) {
    if (compiler.get_decoration(resource.id, spv::DecorationDescriptorSet) != 7u) {
        return false;
    }
    const std::string name =
        !resource.name.empty() ? resource.name : compiler.get_name(resource.id);
    if (name.rfind("appgl_bt_", 0) != 0) {
        return false;
    }
    const auto& type = compiler.get_type(resource.type_id);
    return type.array.size() == 1 && type.array[0] == 0;
}

// A buffer argument the translator gives a table first (a number past every
// Metal slot), replaced by a free slot once the function's text is final.
constexpr std::uint32_t kBindlessTableSentinelSlot = 1000u;

// Gives each table argument of `msl` at a sentinel slot the lowest buffer slot
// no other argument declares: from 0 in a fragment function, from 17 in a
// vertex function (slots 0 to 15 hold the vertex buffers, which the text does
// not declare, and 16 the default uniform block). False, with the reason, when
// the slots run out.
bool assignBindlessTableBufferSlots(std::string& msl,
                                    const std::vector<std::uint32_t>& sentinels,
                                    bool vertexStage,
                                    std::string* reason) {
    bool used[kMaxMetalBufferSlot + 1u] = {};
    static constexpr const char* kBufferAttr = "[[buffer(";
    const std::size_t kBufferAttrLen = std::strlen(kBufferAttr);
    std::size_t pos = 0;
    while ((pos = msl.find(kBufferAttr, pos)) != std::string::npos) {
        std::size_t cursor = pos + kBufferAttrLen;
        std::uint32_t slot = 0;
        bool haveDigit = false;
        while (cursor < msl.size() &&
               std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
            haveDigit = true;
            slot = slot * 10u + static_cast<std::uint32_t>(msl[cursor] - '0');
            ++cursor;
        }
        if (haveDigit && slot <= kMaxMetalBufferSlot) {
            used[slot] = true;
        }
        pos = cursor;
    }
    const std::uint32_t first = vertexStage ? 17u : 0u;
    std::size_t needed = 0;
    for (std::uint32_t sentinel : sentinels) {
        const std::string attr = "[[buffer(" + std::to_string(sentinel) + ")]]";
        if (msl.find(attr) == std::string::npos) {
            continue;  // a table the function does not take
        }
        ++needed;
        std::uint32_t chosen = kMaxMetalBufferSlot + 1u;
        for (std::uint32_t slot = first; slot <= kMaxMetalBufferSlot; ++slot) {
            if (!used[slot]) {
                chosen = slot;
                break;
            }
        }
        if (chosen > kMaxMetalBufferSlot) {
            if (reason != nullptr) {
                *reason = "the descriptor tables of the stage's lookups through "
                          "sampler and image values need " +
                          std::to_string(sentinels.size()) +
                          " buffer slots; the stage's other buffers leave " +
                          std::to_string(needed - 1) + " free";
            }
            return false;
        }
        used[chosen] = true;
        const std::string replacement = "[[buffer(" + std::to_string(chosen) + ")]]";
        std::size_t at = 0;
        while ((at = msl.find(attr, at)) != std::string::npos) {
            msl.replace(at, attr.size(), replacement);
            at += replacement.size();
        }
    }
    return true;
}

// Clone glslang's default TBuiltInResource and overwrite the limits
// that the CTS KHR-GL46.limits tests cross-check between
// glGetIntegerv(GL_MAX_*) on the CPU side and the GLSL built-in
// constants (gl_MaxVertexAttribs, gl_MaxDrawBuffers, …) that glslang
// materialises inside compiled shaders. Without matching values the
// tests flag the mismatch and fail.
//
// Values must match GLCapabilities.mm's `integerLimits_` table. Kept
// in lockstep manually — the per-category tests will surface any drift.
static TBuiltInResource makeAppGLBuiltInResources() {
    TBuiltInResource r = *GetDefaultResources();
    // GL_MAX_TEXTURE_COORDS as GLCapabilities advertises it; glslang's
    // default is 32. The compatibility rewrite bridges gl_TexCoord through
    // an array of this many slots, so a redeclaration or an array sized by
    // gl_MaxTextureCoords lines up with it.
    r.maxTextureCoords = 8;
    // GL_MAX_TEXTURE_UNITS as GLCapabilities advertises it, the
    // fixed-function texture units; glslang's default is 32. The built-in
    // constant gl_MaxTextureUnits reports that limit, and gl_TextureEnvColor
    // is declared with that many elements, so an index computed from the
    // constant stays inside the array the compatibility rewrite declares.
    r.maxTextureUnits = 2;
    // Vertex stage.
    r.maxVertexAttribs = 32;
    r.maxVertexUniformComponents = 4096;
    r.maxVertexUniformVectors = 1024;        // components / 4
    // Per-stage texture-image-unit limits must match
    // GLCapabilities.mm's GL_MAX_*_TEXTURE_IMAGE_UNITS values. Graphics
    // stages advertise 48; compute intentionally stays at 16 because
    // the direct Metal compute sampler path is limited to that range.
    // CTS cross-checks the GLSL gl_Max*TextureImageUnits constants
    // against the GL-advertised values, so both tables must agree.
    r.maxVertexTextureImageUnits = 48;
    r.maxVertexOutputComponents = 128;
    r.maxVertexOutputVectors = 32;
    // Lockstep with GLCapabilities.mm (8 buffers / 20 counters).
    r.maxVertexAtomicCounters = 20;
    r.maxVertexAtomicCounterBuffers = 8;
    r.maxVertexImageUniforms = 16;
    // Fragment stage. The default-block space is the value the glGet
    // table reads (ShaderTranslator.h, kMaxFragmentUniformComponents).
    r.maxFragmentUniformComponents = kMaxFragmentUniformComponents;
    r.maxFragmentUniformVectors = kMaxFragmentUniformComponents / 4;
    r.maxFragmentInputComponents = 128;
    r.maxFragmentInputVectors = 32;
    r.maxFragmentAtomicCounters = 20;
    r.maxFragmentAtomicCounterBuffers = 8;
    r.maxFragmentImageUniforms = 16;
    // Combined / pipeline.
    r.maxTextureImageUnits = 48;            // per-stage fragment tex units
    r.maxCombinedTextureImageUnits = 144;
    r.maxDrawBuffers = 8;
    r.maxVaryingComponents = 124;
    r.maxVaryingVectors = 31;
    r.maxImageUnits = 16;
    // maxSamples and maxImageSamples follow the device: see
    // appglBuiltInResources below.
    r.maxCombinedImageUniforms = 48;
    r.maxCombinedImageUnitsAndFragmentOutputs = 48;
    r.maxCombinedShaderOutputResources = 48;
    // Atomic counters. CTS gl4cLimitsTests.cpp:236 insists on at least
    // 4 bindings; we advertise 8 binding points and keep the CPU-emulated
    // GS path aligned with CTS' four-counter workload.
    r.maxAtomicCounterBindings = 8;
    r.maxAtomicCounterBufferSize = 256;
    // Lockstep with GLCapabilities.mm (4 buffers / 8 counters in each
    // tessellation stage).
    r.maxTessControlAtomicCounters = 8;
    r.maxTessControlAtomicCounterBuffers = 4;
    r.maxTessEvaluationAtomicCounters = 8;
    r.maxTessEvaluationAtomicCounterBuffers = 4;
    r.maxGeometryAtomicCounters = 4;
    r.maxGeometryAtomicCounterBuffers = 4;
    r.maxCombinedAtomicCounters = 24;
    r.maxCombinedAtomicCounterBuffers = 8;
    // Image uniforms per tess / geometry.
    r.maxTessControlImageUniforms = 16;
    r.maxTessEvaluationImageUniforms = 16;
    r.maxGeometryImageUniforms = 16;
    // Per-stage tess / geometry texture image units (match GL advert
    // per 4245d6b).
    r.maxTessControlTextureImageUnits = 48;
    r.maxTessEvaluationTextureImageUnits = 48;
    r.maxGeometryTextureImageUnits = 48;
    // Per-stage input / output components of the tessellation and
    // geometry stages, as GLCapabilities.mm advertises them (glslang's
    // defaults agree, except for the geometry stage's inputs, which take
    // the value the glGet table reads: kMaxGeometryInputComponents). The
    // front end also derives each stage's location limit from them: a
    // quarter of the component count.
    r.maxTessControlInputComponents = 128;
    r.maxTessControlOutputComponents = 128;
    r.maxTessEvaluationInputComponents = 128;
    r.maxTessEvaluationOutputComponents = 128;
    r.maxGeometryInputComponents = kMaxGeometryInputComponents;
    r.maxGeometryOutputComponents = 128;
    // Compute stage.
    r.maxComputeAtomicCounterBuffers = 8;
    r.maxComputeAtomicCounters = 8;
    r.maxComputeImageUniforms = 16;
    r.maxComputeTextureImageUnits = 16;
    // Clip / cull distances (GL 4.6 Table 23.53 — minimums 8/8, combined 8).
    // CTS `clip_distance.coverage` compiles a VS that writes
    // `gl_MaxClipDistances` to a transform-feedback output and
    // compares the value against `glGetIntegerv(GL_MAX_CLIP_DISTANCES)`.
    // The GLSL built-in constant is materialized by glslang from
    // `resources.maxClipDistances` — although glslang's default is 8,
    // we set it explicitly here to keep both caps in lockstep and
    // guard against any later default change in the vendored glslang.
    r.maxClipDistances = 8;
    r.maxCullDistances = 8;
    r.maxCombinedClipAndCullDistances = 8;
    r.maxTransformFeedbackInterleavedComponents = 128;
    // GL_EXT_mesh_shader: max_vertices, max_primitives and the local size of
    // task and mesh shaders are checked against these, in lockstep with the
    // GL limits GLCapabilities.mm reports (MAX_MESH_OUTPUT_VERTICES_EXT,
    // MAX_MESH_OUTPUT_PRIMITIVES_EXT, MAX_{TASK,MESH}_WORK_GROUP_SIZE_EXT).
    r.maxMeshOutputVerticesEXT = 256;
    r.maxMeshOutputPrimitivesEXT = 256;
    r.maxMeshWorkGroupSizeX_EXT = 128;
    r.maxMeshWorkGroupSizeY_EXT = 128;
    r.maxMeshWorkGroupSizeZ_EXT = 128;
    r.maxTaskWorkGroupSizeX_EXT = 128;
    r.maxTaskWorkGroupSizeY_EXT = 128;
    r.maxTaskWorkGroupSizeZ_EXT = 128;
    return r;
}

// The sample counts GLCapabilities published (setShaderBuiltInSampleLimits).
// Both start at 4, the value the table above carried for them before they
// followed the device.
std::atomic<int> publishedMaxSamples{4};
std::atomic<int> publishedMaxImageSamples{4};

// The built-in resources of one compile: the fixed table above with the two
// published sample counts, read at every compile, so that no compile keeps
// values from before a context published its device's limits. The front end
// declares gl_MaxSamples and gl_MaxImageSamples with them; it also bounds a
// constant index into gl_SampleMask by (maxSamples + 31) / 32, which is 1 for
// every count up to 32.
TBuiltInResource appglBuiltInResources() {
    static const TBuiltInResource base = makeAppGLBuiltInResources();
    TBuiltInResource r = base;
    r.maxSamples = publishedMaxSamples.load();
    r.maxImageSamples = publishedMaxImageSamples.load();
    return r;
}

// R1.0-b item #13 — the `sample` auxiliary storage qualifier gate.
//
// The fragment preamble below enables
// `GL_OES_shader_multisample_interpolation`, an OpenGL ES extension, in
// ES-profile fragment shaders only. In the front end it turns the token
// `sample` into the SAMPLE keyword at any version (glslang Scan.cpp,
// `case SAMPLE`); its other use admits interpolateAtCentroid, Sample and
// Offset in an ES 3.10 source (Initialize.cpp). A desktop-profile source
// does not get it: desktop GLSL has the keyword from 4.00, or below 4.00
// with GL_ARB_gpu_shader5 or GL_NV_gpu_shader5, which the scanner reads
// from the source's own directives. Injected into a desktop source, the
// extension let a 1.30 fragment shader that enables neither use the
// `sample` qualifier. The classification below therefore decides for ES
// sources only.
//
// Desktop GLSL reserves `sample` only from 4.00 (Scan.cpp's
// `es30ReservedFromGLSL(400)` hands back an ordinary identifier below
// that), so a pre-400 shader may legally name a variable `sample` — and
// piglit's ARB_texture_multisample shaders do exactly that
// (`uniform int sample;` … `texelFetch(tex, coord, sample)`). With the
// extension force-enabled those sources die at
// "syntax error, unexpected SAMPLE, expecting COMMA or SEMICOLON".
//
// Classify every bare `sample` token in the COMMENT-STRIPPED source:
//   qualifier position  — the next non-space character can start an
//                         identifier (`sample in`, `sample out`,
//                         `sample vec4`, `sample centroid`)
//   identifier position — anything else (`sample;`, `sample)`,
//                         `sample =`, `sample,`)
// Drop the extension only when the source uses `sample` as a plain
// identifier and NEVER as a qualifier. Such a source cannot compile with
// the extension on, and every source that might need the keyword keeps
// it — so the gate cannot take a currently-passing shader away.
// Comments are stripped first because a prose `sample` decides nothing
// and would otherwise vote in either direction by accident.
std::string stripGlslCommentsForScan(std::string_view source) {
    std::string out;
    out.reserve(source.size());
    enum class State { Code, LineComment, BlockComment };
    State state = State::Code;
    for (std::size_t i = 0; i < source.size(); ++i) {
        const char c = source[i];
        const char n = (i + 1 < source.size()) ? source[i + 1] : '\0';
        switch (state) {
        case State::Code:
            if (c == '/' && n == '/') {
                state = State::LineComment;
                out.push_back(' ');
                ++i;
            } else if (c == '/' && n == '*') {
                state = State::BlockComment;
                out.push_back(' ');
                ++i;
            } else {
                out.push_back(c);
            }
            break;
        case State::LineComment:
            // Keep newlines so nothing downstream sees lines merge.
            if (c == '\n') {
                state = State::Code;
                out.push_back(c);
            }
            break;
        case State::BlockComment:
            if (c == '*' && n == '/') {
                state = State::Code;
                out.push_back(' ');
                ++i;
            } else if (c == '\n') {
                out.push_back(c);
            }
            break;
        }
    }
    return out;
}

struct SampleTokenUsage {
    bool asQualifier = false;
    bool asIdentifier = false;
};

SampleTokenUsage classifySampleTokenUsage(std::string_view source) {
    SampleTokenUsage usage;
    static constexpr std::string_view kToken = "sample";
    const auto isIdentifierChar = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
    };
    std::size_t pos = 0;
    while (true) {
        const std::size_t found = source.find(kToken, pos);
        if (found == std::string_view::npos) {
            break;
        }
        const std::size_t end = found + kToken.size();
        // `sampler2DMS`, `sample_coord`, `GL_ARB_sample_shading` and
        // `numSamples` are not the token `sample`.
        const bool leftOk =
            (found == 0) || !isIdentifierChar(source[found - 1]);
        const bool rightOk =
            (end >= source.size()) || !isIdentifierChar(source[end]);
        if (!leftOk || !rightOk) {
            pos = found + 1;
            continue;
        }
        std::size_t next = end;
        while (next < source.size() &&
               std::isspace(static_cast<unsigned char>(source[next]))) {
            ++next;
        }
        const bool startsIdentifier =
            next < source.size() &&
            (std::isalpha(static_cast<unsigned char>(source[next])) != 0 ||
             source[next] == '_');
        if (startsIdentifier) {
            usage.asQualifier = true;
        } else {
            usage.asIdentifier = true;
        }
        pos = end;
    }
    return usage;
}

bool fragmentPreambleMaySampleQualify(std::string_view source) {
    // Cheap reject: the overwhelming majority of fragment shaders never
    // mention the token at all, and those keep the historical preamble.
    if (source.find("sample") == std::string_view::npos) {
        return true;
    }
    const std::string scanned = stripGlslCommentsForScan(source);
    const SampleTokenUsage usage = classifySampleTokenUsage(scanned);
    return !(usage.asIdentifier && !usage.asQualifier);
}

// ── Geometry-stage layout scanning (FR1) ───────────────────────────────
// See the block comment on `GeometryStageLayoutPresence` in
// ShaderTranslator.h for why this exists.

bool glslIdentifierBoundary(char c) {
    return !(std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_');
}

// True when `token` occupies [pos, pos+len) as a whole GLSL identifier.
bool glslTokenAt(const std::string& text, std::size_t pos, std::string_view token) {
    if (pos >= text.size() || pos + token.size() > text.size()) {
        return false;
    }
    if (text.compare(pos, token.size(), token) != 0) {
        return false;
    }
    if (pos > 0 && !glslIdentifierBoundary(text[pos - 1])) {
        return false;
    }
    const std::size_t after = pos + token.size();
    if (after < text.size() && !glslIdentifierBoundary(text[after])) {
        return false;
    }
    return true;
}

// Offset just past the leading `#version` / `#extension` / `#pragma` /
// comment / blank-line preamble. A `layout(...)` statement inserted here is
// legal GLSL; inserting it immediately after `#version` would push any
// following `#extension` line past a non-preprocessor token.
//
// Deliberately a local copy of `shaderPreambleInsertOffset`
// (src/context/GLContext.mm:43981): that one is internal to the GLContext
// translation unit and this file must not depend on it.
std::size_t glslPreambleInsertOffset(const std::string& source) {
    std::size_t insertAt = 0;
    auto directiveAt = [&](std::size_t p, const char* directive) {
        const std::size_t len = std::strlen(directive);
        return p + len <= source.size() && source.compare(p, len, directive) == 0;
    };

    std::size_t lineStart = 0;
    bool blockComment = false;
    while (lineStart < source.size()) {
        const std::size_t eol = source.find('\n', lineStart);
        const std::size_t lineEnd =
            (eol == std::string::npos) ? source.size() : eol;
        std::size_t p = lineStart;
        while (p < lineEnd &&
               (source[p] == ' ' || source[p] == '\t' || source[p] == '\r')) {
            ++p;
        }

        const bool blank = p >= lineEnd;
        const bool lineComment =
            p + 1 < lineEnd && source[p] == '/' && source[p + 1] == '/';
        const bool blockCommentStart =
            p + 1 < lineEnd && source[p] == '/' && source[p + 1] == '*';
        const bool header =
            directiveAt(p, "#version") ||
            directiveAt(p, "#extension") ||
            directiveAt(p, "#pragma");
        if (!blockComment && !blank && !lineComment && !blockCommentStart && !header) {
            break;
        }
        if (blockComment || blockCommentStart) {
            const std::size_t close =
                source.find("*/", p + (blockCommentStart ? 2 : 0));
            blockComment = (close == std::string::npos || close > lineEnd);
        }
        insertAt = (eol == std::string::npos) ? source.size() : eol + 1;
        if (eol == std::string::npos) {
            return insertAt;
        }
        lineStart = insertAt;
    }
    return insertAt;
}

}  // namespace

bool supplyVertexShadingRateForFragment(std::string& vertexMSL,
                                        const std::string& fragmentMSL) {
    static constexpr const char* kRateName = "spv_ShadingRateEXT";
    const std::size_t inStruct = fragmentMSL.find("struct main0_in");
    const std::size_t inBody = inStruct == std::string::npos
        ? std::string::npos
        : fragmentMSL.find('{', inStruct);
    const std::size_t inEnd = inBody == std::string::npos
        ? std::string::npos
        : fragmentMSL.find("};", inBody);
    const std::size_t input = inBody == std::string::npos
        ? std::string::npos
        : fragmentMSL.find("spv_ShadingRateEXT [[shading_rate]]", inBody);
    if (inEnd == std::string::npos || input == std::string::npos ||
        input > inEnd) {
        return false;
    }
    if (vertexMSL.find(kRateName) != std::string::npos ||
        vertexMSL.find("main0_out out = {};") == std::string::npos) {
        return false;
    }
    const std::size_t outStruct = vertexMSL.find("struct main0_out");
    const std::size_t outBody = outStruct == std::string::npos
        ? std::string::npos
        : vertexMSL.find('{', outStruct);
    const std::size_t outEnd = outBody == std::string::npos
        ? std::string::npos
        : vertexMSL.find("};", outBody);
    if (outEnd == std::string::npos) {
        return false;
    }
    std::string supplied = vertexMSL;
    supplied.insert(outEnd, "    uint spv_ShadingRateEXT [[primitive_shading_rate]];\n");
    if (!injectPrimitiveFragmentShadingRateCombiner(supplied)) {
        return false;
    }
    vertexMSL = std::move(supplied);
    return true;
}

// GL_NV_shader_atomic_int64: the buffer slot at which a translated stage
// declares the lock table of its 64-bit atomics (`device uint*
// spvAtomic64Locks [[buffer(N)]]`), or kMaxMetalBufferSlot + 1 when it
// declares none.
std::uint32_t atomic64LockTableBufferSlot(const std::string& msl) {
    static constexpr char kDecl[] = "spvAtomic64Locks [[buffer(";
    const std::size_t at = msl.find(kDecl);
    if (at == std::string::npos) {
        return kMaxMetalBufferSlot + 1u;
    }
    std::size_t cursor = at + sizeof(kDecl) - 1u;
    std::uint32_t slot = 0;
    bool haveDigit = false;
    while (cursor < msl.size() &&
           std::isdigit(static_cast<unsigned char>(msl[cursor])) &&
           slot <= kMaxMetalBufferSlot) {
        haveDigit = true;
        slot = slot * 10u + static_cast<std::uint32_t>(msl[cursor] - '0');
        ++cursor;
    }
    return haveDigit && slot <= kMaxMetalBufferSlot ? slot : kMaxMetalBufferSlot + 1u;
}

// True when a SPIR-V module declares the Int64Atomics capability, which an
// atomic memory function on a 64-bit integer needs.
bool spirvModuleHasInt64Atomics(const std::uint32_t* spirv,
                                std::size_t wordCount) {
    if (spirv == nullptr || wordCount <= 5) {
        return false;
    }
    std::size_t cursor = 5;  // SPIR-V header.
    while (cursor < wordCount) {
        const std::uint32_t first = spirv[cursor];
        const std::uint16_t op = static_cast<std::uint16_t>(first & 0xffffu);
        const std::uint16_t length = static_cast<std::uint16_t>(first >> 16u);
        if (length == 0 || cursor + length > wordCount) {
            break;
        }
        if (static_cast<spv::Op>(op) == spv::OpCapability && length >= 2 &&
            spirv[cursor + 1] == static_cast<std::uint32_t>(spv::CapabilityInt64Atomics)) {
            return true;
        }
        cursor += length;
    }
    return false;
}

namespace {

// GL_NV_shader_atomic_int64: the lock table is declared at the slot the
// translator gave the cross-compiler; when another argument of the final text
// declares that slot too, the table takes a slot the text leaves free. False
// when no slot is free.
bool relocateAtomic64LockTable(std::string& msl) {
    const std::uint32_t slot = atomic64LockTableBufferSlot(msl);
    if (slot > kMaxMetalBufferSlot) {
        return msl.find("spvAtomic64Locks [[buffer(") == std::string::npos;
    }
    const std::string own =
        "spvAtomic64Locks [[buffer(" + std::to_string(slot) + ")]]";
    const std::size_t ownAt = msl.find(own);
    if (ownAt == std::string::npos) {
        return false;
    }
    std::string others = msl;
    others.replace(ownAt, own.size(), "spvAtomic64Locks");
    const std::uint32_t freeSlot = chooseFreeBufferSlot(others, slot);
    if (others.find("[[buffer(" + std::to_string(freeSlot) + ")") != std::string::npos) {
        return false;
    }
    if (freeSlot != slot) {
        msl.replace(ownAt, own.size(),
                    "spvAtomic64Locks [[buffer(" + std::to_string(freeSlot) + ")]]");
    }
    return true;
}

}  // namespace

namespace {

// F74 vertex-attribute budget helpers (see finalizeVertexAttributeBudget).
std::uint32_t appglVertexPullCapacity() {
    // Test-only: APPGL_VERTEX_PULL_FORCE_CAPACITY=N (1..31) lowers the budget
    // so ordinary programs exercise the remap and pull paths.
    const char* value = std::getenv("APPGL_VERTEX_PULL_FORCE_CAPACITY");
    if (value == nullptr || *value == '\0') {
        return 31u;
    }
    const long parsed = std::strtol(value, nullptr, 10);
    if (parsed < 1 || parsed > 31) {
        return 31u;
    }
    return static_cast<std::uint32_t>(parsed);
}

// Pull slots come from [17..27] minus 22 (texture-buffer sizes) and 24
// (image atomics / multiview view mask) and minus every slot the MSL already
// declares. Slots 0..15 hold vertex buffers (bound without an MSL declaration)
// and 16 holds the default uniforms.
bool chooseVertexPullBufferSlots(const std::string& msl,
                                 std::size_t need,
                                 std::uint8_t* out) {
    bool used[kMaxMetalBufferSlot + 1u] = {};
    static constexpr const char* kBufferAttr = "[[buffer(";
    const std::size_t kBufferAttrLen = std::strlen(kBufferAttr);
    std::size_t pos = 0;
    while ((pos = msl.find(kBufferAttr, pos)) != std::string::npos) {
        std::size_t cursor = pos + kBufferAttrLen;
        std::uint32_t slot = 0;
        bool haveDigit = false;
        while (cursor < msl.size() &&
               std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
            haveDigit = true;
            slot = slot * 10u + static_cast<std::uint32_t>(msl[cursor] - '0');
            ++cursor;
        }
        if (haveDigit && slot <= kMaxMetalBufferSlot) {
            used[slot] = true;
        }
        pos = cursor;
    }
    std::size_t found = 0;
    for (int slot = 27; slot >= 17 && found < need; --slot) {
        if (slot == 22 || slot == 24 || used[slot]) {
            continue;
        }
        out[found++] = static_cast<std::uint8_t>(slot);
    }
    return found == need;
}

struct VertexStageInField {
    std::size_t lineStart = 0;
    std::size_t lineEnd = 0;
    std::size_t numberStart = 0;
    std::size_t numberEnd = 0;
    std::string typeName;
    std::string name;
    bool plainName = true;
    std::uint32_t index = 0;
};

int vertexPullComponentCount(const std::string& typeName, char& scalar) {
    static const struct {
        const char* name;
        char scalar;
        int components;
    } kTable[] = {
        {"float", 'f', 1}, {"float2", 'f', 2}, {"float3", 'f', 3}, {"float4", 'f', 4},
        {"int", 'i', 1},   {"int2", 'i', 2},   {"int3", 'i', 3},   {"int4", 'i', 4},
        {"uint", 'u', 1},  {"uint2", 'u', 2},  {"uint3", 'u', 3},  {"uint4", 'u', 4},
    };
    for (const auto& entry : kTable) {
        if (typeName == entry.name) {
            scalar = entry.scalar;
            return entry.components;
        }
    }
    return 0;
}

std::string main0BuiltinParameterName(const std::string& msl,
                                      std::size_t paramStart,
                                      std::size_t paramEnd,
                                      const char* attribute) {
    const std::size_t at = msl.find(attribute, paramStart);
    if (at == std::string::npos || at >= paramEnd) {
        return {};
    }
    std::size_t nameEnd = at;
    while (nameEnd > paramStart &&
           std::isspace(static_cast<unsigned char>(msl[nameEnd - 1]))) {
        --nameEnd;
    }
    std::size_t nameStart = nameEnd;
    while (nameStart > paramStart && isIdentifierChar(msl[nameStart - 1])) {
        --nameStart;
    }
    return msl.substr(nameStart, nameEnd - nameStart);
}

std::size_t findMatchingCloseBrace(const std::string& text, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < text.size(); ++i) {
        if (text[i] == '{') {
            ++depth;
        } else if (text[i] == '}') {
            if (--depth == 0) {
                return i;
            }
        }
    }
    return std::string::npos;
}

// Replaces `in.<field>` (both boundaries checked: not preceded by an
// identifier character or '.', not followed by an identifier character) in
// [begin, end) and returns the new end.
std::size_t rewriteStageInFieldAccess(std::string& text,
                                      std::size_t begin,
                                      std::size_t end,
                                      const std::string& field,
                                      const std::string& replacement,
                                      bool& remaining) {
    const std::string needle = "in." + field;
    std::size_t pos = begin;
    remaining = false;
    while ((pos = text.find(needle, pos)) != std::string::npos && pos < end) {
        const std::size_t after = pos + needle.size();
        const bool leftOk = pos == 0 ||
            (!isIdentifierChar(text[pos - 1]) && text[pos - 1] != '.');
        const bool rightOk = after >= text.size() || !isIdentifierChar(text[after]);
        if (!leftOk || !rightOk) {
            pos = after;
            continue;
        }
        if (replacement.empty()) {
            remaining = true;
            return end;
        }
        text.replace(pos, needle.size(), replacement);
        end = end + replacement.size() - needle.size();
        pos += replacement.size();
    }
    return end;
}

std::string vertexPullHelperMsl(bool needUint, bool needInt, bool needFloat) {
    std::string helpers = R"APPGLVP(
// ---- appgl vertex pull (F74): vertex inputs past Metal's 31 attribute slots ----
struct appgl_vpull_desc { uint byte_offset; uint stride; uint step; uint divisor; uint kind; uint components; uint component_bytes; uint reserved; };
static inline uint appgl_vpull_index(appgl_vpull_desc d, uint vid, uint iid, uint base_instance)
{
    if (d.step == 2u) return 0u;
    if (d.step == 1u) return base_instance + (iid - base_instance) / max(d.divisor, 1u);
    return vid;
}
static inline uint appgl_vpull_word(constant uchar* src, uint o, uint n)
{
    uint v = 0u;
    for (uint k = 0u; k < n; ++k) v |= uint(src[o + k]) << (8u * k);
    return v;
}
)APPGLVP";
    if (needInt || needFloat) {
        helpers += R"APPGLVP(static inline int appgl_vpull_sext(uint w, uint n)
{
    if (n >= 4u) return int(w);
    uint m = 1u << (8u * n - 1u);
    return int((w ^ m) - m);
}
)APPGLVP";
    }
    if (needUint) {
        helpers += R"APPGLVP(static inline uint4 appgl_vpull_uint4(constant uchar* src, appgl_vpull_desc d, uint vid, uint iid, uint bi)
{
    uint4 r = uint4(0u, 0u, 0u, 1u);
    uint base = appgl_vpull_index(d, vid, iid, bi) * d.stride + d.byte_offset;
    for (uint c = 0u; c < min(d.components, 4u); ++c) r[c] = appgl_vpull_word(src, base + c * d.component_bytes, d.component_bytes);
    return r;
}
)APPGLVP";
    }
    if (needInt) {
        helpers += R"APPGLVP(static inline int4 appgl_vpull_int4(constant uchar* src, appgl_vpull_desc d, uint vid, uint iid, uint bi)
{
    int4 r = int4(0, 0, 0, 1);
    uint base = appgl_vpull_index(d, vid, iid, bi) * d.stride + d.byte_offset;
    for (uint c = 0u; c < min(d.components, 4u); ++c) {
        uint w = appgl_vpull_word(src, base + c * d.component_bytes, d.component_bytes);
        r[c] = (d.kind == 5u || d.kind == 3u) ? appgl_vpull_sext(w, d.component_bytes) : int(w);
    }
    return r;
}
)APPGLVP";
    }
    if (needFloat) {
        helpers += R"APPGLVP(static inline float4 appgl_vpull_float4(constant uchar* src, appgl_vpull_desc d, uint vid, uint iid, uint bi)
{
    float4 r = float4(0.0f, 0.0f, 0.0f, 1.0f);
    uint base = appgl_vpull_index(d, vid, iid, bi) * d.stride + d.byte_offset;
    uint cb = d.component_bytes;
    for (uint c = 0u; c < min(d.components, 4u); ++c) {
        uint w = appgl_vpull_word(src, base + c * cb, cb);
        float v;
        if (d.kind == 0u) v = as_type<float>(w);
        else if (d.kind == 1u) v = float(as_type<half>(uint16_t(w)));
        else if (d.kind == 2u) v = float(w) / (cb == 1u ? 255.0f : (cb == 2u ? 65535.0f : 4294967295.0f));
        else if (d.kind == 3u) v = max(float(appgl_vpull_sext(w, cb)) / (cb == 1u ? 127.0f : (cb == 2u ? 32767.0f : 2147483647.0f)), -1.0f);
        else if (d.kind == 5u) v = float(appgl_vpull_sext(w, cb));
        else v = float(w);
        r[c] = v;
    }
    return r;
}
)APPGLVP";
    }
    helpers += R"APPGLVP(// ---- end appgl vertex pull ----
)APPGLVP";
    return helpers;
}

}  // namespace

bool finalizeVertexAttributeBudget(std::string& msl,
                                   ShaderReflection& reflection,
                                   std::string* diagnostic) {
    auto refuse = [&](const char* reason) {
        if (diagnostic != nullptr) {
            *diagnostic = reason;
        }
        return false;
    };
    static const std::uint32_t capacity = appglVertexPullCapacity();

    const std::size_t structPos = msl.find("struct main0_in");
    if (structPos == std::string::npos) {
        return false;
    }
    const std::size_t structOpen = msl.find('{', structPos);
    if (structOpen == std::string::npos) {
        return false;
    }
    const std::size_t structClose = msl.find("};", structOpen);
    if (structClose == std::string::npos) {
        return false;
    }

    std::vector<VertexStageInField> fields;
    bool parseFailed = false;
    std::size_t lineStart = structOpen + 1;
    while (lineStart < structClose) {
        std::size_t lineEnd = msl.find('\n', lineStart);
        if (lineEnd == std::string::npos || lineEnd > structClose) {
            lineEnd = structClose;
        }
        const std::size_t attrPos = msl.find("[[attribute(", lineStart);
        if (attrPos != std::string::npos && attrPos < lineEnd) {
            VertexStageInField field;
            field.lineStart = lineStart;
            field.lineEnd = lineEnd;
            std::size_t cursor = lineStart;
            while (cursor < attrPos &&
                   std::isspace(static_cast<unsigned char>(msl[cursor]))) {
                ++cursor;
            }
            std::size_t typeEnd = cursor;
            while (typeEnd < attrPos && isIdentifierChar(msl[typeEnd])) {
                ++typeEnd;
            }
            field.typeName = msl.substr(cursor, typeEnd - cursor);
            std::size_t nameStart = typeEnd;
            while (nameStart < attrPos &&
                   std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                ++nameStart;
            }
            std::size_t nameEnd = nameStart;
            while (nameEnd < attrPos && isIdentifierChar(msl[nameEnd])) {
                ++nameEnd;
            }
            field.name = msl.substr(nameStart, nameEnd - nameStart);
            std::size_t rest = nameEnd;
            while (rest < attrPos &&
                   std::isspace(static_cast<unsigned char>(msl[rest]))) {
                ++rest;
            }
            field.plainName = rest == attrPos;
            field.numberStart = attrPos + std::strlen("[[attribute(");
            field.numberEnd = field.numberStart;
            std::uint32_t index = 0;
            while (field.numberEnd < lineEnd &&
                   std::isdigit(static_cast<unsigned char>(msl[field.numberEnd]))) {
                index = index * 10u +
                    static_cast<std::uint32_t>(msl[field.numberEnd] - '0');
                ++field.numberEnd;
            }
            field.index = index;
            if (field.name.empty() || field.typeName.empty() ||
                field.numberEnd == field.numberStart) {
                parseFailed = true;
            } else {
                fields.push_back(std::move(field));
            }
        }
        lineStart = lineEnd + 1;
    }

    // Gate: nothing at or past the capacity -> untouched, no diagnostic.
    bool anyOverCapacity = false;
    for (const auto& field : fields) {
        if (field.index >= capacity) {
            anyOverCapacity = true;
        }
    }
    if (!anyOverCapacity) {
        return false;
    }
    if (parseFailed) {
        return refuse("parse");
    }

    // Join: every field names exactly one reflected input by location.
    const std::size_t fieldCount = fields.size();
    std::vector<std::size_t> fieldInput(fieldCount, 0);
    std::vector<bool> inputMatched(reflection.vertexInputs.size(), false);
    for (std::size_t i = 0; i < fieldCount; ++i) {
        std::size_t matches = 0;
        for (std::size_t j = 0; j < reflection.vertexInputs.size(); ++j) {
            if (reflection.vertexInputs[j].location == fields[i].index) {
                fieldInput[i] = j;
                ++matches;
            }
        }
        if (matches != 1 || inputMatched[fieldInput[i]]) {
            return refuse("join");
        }
        inputMatched[fieldInput[i]] = true;
    }

    std::vector<std::size_t> order(fieldCount);
    for (std::size_t i = 0; i < fieldCount; ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return fields[a].index < fields[b].index;
    });
    for (std::size_t k = 1; k < fieldCount; ++k) {
        if (fields[order[k]].index == fields[order[k - 1]].index) {
            return refuse("duplicate");
        }
    }

    const std::size_t pullCount = fieldCount > capacity ? fieldCount - capacity : 0u;
    if (pullCount > kMaxVertexPulls) {
        return refuse("too-many-pulls");
    }
    std::vector<bool> pulled(fieldCount, false);
    for (std::size_t k = 0; k < pullCount; ++k) {
        pulled[order[fieldCount - 1 - k]] = true;
    }
    std::uint8_t slots[kMaxVertexPulls + 1u] = {};
    bool needUint = false;
    bool needInt = false;
    bool needFloat = false;
    if (pullCount > 0) {
        if (msl.find("spvViewMask") != std::string::npos) {
            return refuse("multiview");
        }
        for (std::size_t i = 0; i < fieldCount; ++i) {
            if (!pulled[i]) {
                continue;
            }
            char scalar = 'f';
            if (!fields[i].plainName ||
                vertexPullComponentCount(fields[i].typeName, scalar) == 0) {
                return refuse("pull-type");
            }
            needUint = needUint || scalar == 'u';
            needInt = needInt || scalar == 'i';
            needFloat = needFloat || scalar == 'f';
        }
        if (!chooseVertexPullBufferSlots(msl, pullCount + 1u, slots)) {
            return refuse("pull-slots");
        }
    }

    // Holes: slots below the capacity not used by a staying field, and not
    // claimed by an inactive reflected input (the descriptor still writes it).
    std::vector<bool> taken(capacity, false);
    for (std::size_t i = 0; i < fieldCount; ++i) {
        if (!pulled[i] && fields[i].index < capacity) {
            taken[fields[i].index] = true;
        }
    }
    for (std::size_t j = 0; j < reflection.vertexInputs.size(); ++j) {
        if (!inputMatched[j] && reflection.vertexInputs[j].location < capacity) {
            taken[reflection.vertexInputs[j].location] = true;
        }
    }
    std::vector<std::uint32_t> holes;
    for (std::uint32_t slot = 0; slot < capacity; ++slot) {
        if (!taken[slot]) {
            holes.push_back(slot);
        }
    }
    const std::uint32_t kUnassigned = 0xFFFFFFFFu;
    std::vector<std::uint32_t> newIndex(fieldCount, kUnassigned);
    std::size_t holeCursor = 0;
    for (std::size_t i : order) {
        if (pulled[i] || fields[i].index < capacity) {
            continue;
        }
        if (holeCursor >= holes.size()) {
            return refuse("holes");
        }
        newIndex[i] = holes[holeCursor++];
    }

    std::string out = msl;
    for (std::size_t r = fieldCount; r-- > 0;) {
        const auto& field = fields[r];
        if (pulled[r]) {
            const std::size_t eraseEnd =
                (field.lineEnd < out.size() && out[field.lineEnd] == '\n')
                    ? field.lineEnd + 1u : field.lineEnd;
            out.erase(field.lineStart, eraseEnd - field.lineStart);
        } else if (newIndex[r] != kUnassigned) {
            out.replace(field.numberStart, field.numberEnd - field.numberStart,
                        std::to_string(newIndex[r]));
        }
    }

    ShaderReflection updated = reflection;
    std::vector<std::uint8_t> ordinal(fieldCount, 0);
    if (pullCount > 0) {
        const std::string anchor = "using namespace metal;\n";
        const std::size_t anchorPos = out.find(anchor);
        if (anchorPos == std::string::npos) {
            return refuse("anchor");
        }
        out.insert(anchorPos + anchor.size(),
                   vertexPullHelperMsl(needUint, needInt, needFloat));

        std::size_t paramEnd = 0;
        if (!findMain0ParameterEnd(out, paramEnd)) {
            return refuse("main0");
        }
        const std::size_t mainPos = out.rfind("main0(", paramEnd);
        if (mainPos == std::string::npos) {
            return refuse("main0");
        }
        const std::size_t paramStart = mainPos + std::strlen("main0(");
        std::string vertexId = main0BuiltinParameterName(out, paramStart, paramEnd, "[[vertex_id]]");
        std::string instanceId = main0BuiltinParameterName(out, paramStart, paramEnd, "[[instance_id]]");
        std::string baseInstance = main0BuiltinParameterName(out, paramStart, paramEnd, "[[base_instance]]");
        std::string extra;
        if (vertexId.empty()) {
            vertexId = "appgl_vp_vid";
            extra += ", uint appgl_vp_vid [[vertex_id]]";
        }
        if (instanceId.empty()) {
            instanceId = "appgl_vp_iid";
            extra += ", uint appgl_vp_iid [[instance_id]]";
        }
        if (baseInstance.empty()) {
            baseInstance = "appgl_vp_base_instance";
            extra += ", uint appgl_vp_base_instance [[base_instance]]";
        }
        std::uint8_t nextOrdinal = 0;
        for (std::size_t i : order) {
            if (!pulled[i]) {
                continue;
            }
            ordinal[i] = nextOrdinal;
            extra += ", constant uchar* appgl_vp_src" + std::to_string(nextOrdinal) +
                " [[buffer(" + std::to_string(slots[nextOrdinal]) + ")]]";
            ++nextOrdinal;
        }
        const std::uint8_t descSlot = slots[pullCount];
        extra += ", constant appgl_vpull_desc* appgl_vp_desc [[buffer(" +
            std::to_string(descSlot) + ")]]";
        out.insert(paramEnd, extra);

        const std::size_t bodyOpen = out.find('{', paramEnd + extra.size());
        if (bodyOpen == std::string::npos) {
            return refuse("body");
        }
        std::string decode;
        for (std::size_t i : order) {
            if (!pulled[i]) {
                continue;
            }
            char scalar = 'f';
            const int components = vertexPullComponentCount(fields[i].typeName, scalar);
            const char* decoder = scalar == 'u' ? "appgl_vpull_uint4"
                : (scalar == 'i' ? "appgl_vpull_int4" : "appgl_vpull_float4");
            const char* swizzle = components == 1 ? ".x"
                : (components == 2 ? ".xy" : (components == 3 ? ".xyz" : ""));
            const std::string k = std::to_string(ordinal[i]);
            decode += "\n    " + fields[i].typeName + " appgl_vp_" + fields[i].name +
                " = " + decoder + "(appgl_vp_src" + k + ", appgl_vp_desc[" + k + "], " +
                vertexId + ", " + instanceId + ", " + baseInstance + ")" + swizzle + ";";
        }
        out.insert(bodyOpen + 1, decode);
        std::size_t bodyClose = findMatchingCloseBrace(out, bodyOpen);
        if (bodyClose == std::string::npos) {
            return refuse("body");
        }
        const std::size_t scanFrom = bodyOpen + 1 + decode.size();
        bool remaining = false;
        for (std::size_t i : order) {
            if (!pulled[i]) {
                continue;
            }
            bodyClose = rewriteStageInFieldAccess(out, scanFrom, bodyClose, fields[i].name,
                                                  "appgl_vp_" + fields[i].name, remaining);
            (void)rewriteStageInFieldAccess(out, 0, out.size(), fields[i].name, std::string(),
                                            remaining);
            if (remaining) {
                return refuse("residual-access");
            }
        }
        updated.vertexPullCount = static_cast<std::uint8_t>(pullCount);
        updated.vertexPullDescSlot = descSlot;
        for (std::size_t k = 0; k < pullCount; ++k) {
            updated.vertexPullSourceSlots[k] = slots[k];
        }
    }

    for (std::size_t i = 0; i < fieldCount; ++i) {
        auto& input = updated.vertexInputs[fieldInput[i]];
        if (pulled[i]) {
            input.attributeIndex = kVertexAttributeIndexPulled;
            input.pullOrdinal = ordinal[i];
        } else if (newIndex[i] != kUnassigned) {
            input.attributeIndex = newIndex[i];
        }
    }
    for (std::size_t j = 0; j < updated.vertexInputs.size(); ++j) {
        if (!inputMatched[j] && updated.vertexInputs[j].location >= capacity) {
            updated.vertexInputs[j].attributeIndex = kVertexAttributeIndexInactive;
        }
    }
    msl.swap(out);
    reflection = std::move(updated);
    return true;
}


namespace {

// One `layout(...) [layout(...)…] <direction>` run, i.e. the layout-qualifier
// part of a single GLSL declaration.
struct GlslLayoutDeclaration {
    std::vector<std::string> groups;  // each group's comma list, verbatim
    std::string merged;               // groups joined with ','
    bool directionIn = false;         // the run is followed by `in`
    bool directionOut = false;        // …by `out`
};

// Walks every layout-qualifier run in comment-stripped `clean`.
//
// ARB_shading_language_420pack: "More than one layout qualifier may appear in
// a single declaration" — `layout(lines) layout(invocations=4) in;` is ONE
// declaration whose direction keyword sits after the LAST group, so the run
// must be collected before the keyword is read.
template <typename Fn>
void forEachGlslLayoutDeclaration(const std::string& clean, Fn visit) {
    auto skipWs = [&](std::size_t& p) {
        while (p < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[p])) != 0) {
            ++p;
        }
    };
    std::size_t pos = 0;
    while (pos < clean.size()) {
        const std::size_t lp = clean.find("layout", pos);
        if (lp == std::string::npos) {
            break;
        }
        if (!glslTokenAt(clean, lp, "layout")) {
            pos = lp + 1;
            continue;
        }
        GlslLayoutDeclaration decl;
        std::size_t cursor = lp;
        while (true) {
            std::size_t open = cursor + 6;
            skipWs(open);
            if (open >= clean.size() || clean[open] != '(') {
                break;
            }
            int depth = 0;
            std::size_t close = std::string::npos;
            for (std::size_t i = open; i < clean.size(); ++i) {
                if (clean[i] == '(') {
                    ++depth;
                } else if (clean[i] == ')') {
                    if (--depth == 0) { close = i; break; }
                }
            }
            if (close == std::string::npos) {
                break;
            }
            decl.groups.push_back(clean.substr(open + 1, close - open - 1));
            cursor = close + 1;
            std::size_t next = cursor;
            skipWs(next);
            cursor = next;
            if (glslTokenAt(clean, next, "layout")) {
                continue;
            }
            break;
        }
        if (decl.groups.empty()) {
            pos = lp + 6;
            continue;
        }
        for (const std::string& g : decl.groups) {
            if (!decl.merged.empty()) {
                decl.merged += ',';
            }
            decl.merged += g;
        }
        decl.directionIn = glslTokenAt(clean, cursor, "in");
        decl.directionOut = glslTokenAt(clean, cursor, "out");
        visit(decl);
        pos = (cursor > lp) ? cursor : (lp + 6);
    }
}

// Names of the comma-separated items of a layout-qualifier list, lowercased.
// GLSL 1.50 §4.3.8: "identifiers are not case sensitive, unless explicitly
// noted otherwise" — `layout(maX_VERTices = 50)` means max_vertices. Only the
// name half (left of `=`, or the whole item) is taken, so a value such as
// `layout(location = MAX_VERTICES)` cannot masquerade as the qualifier.
std::vector<std::string> glslQualifierNames(const std::string& list) {
    std::vector<std::string> names;
    std::size_t item = 0;
    int depth = 0;
    for (std::size_t i = 0; i <= list.size(); ++i) {
        const bool end = (i == list.size());
        if (!end) {
            if (list[i] == '(') { ++depth; continue; }
            if (list[i] == ')') { --depth; continue; }
            if (list[i] != ',' || depth != 0) { continue; }
        }
        std::string name = list.substr(item, i - item);
        item = i + 1;
        const std::size_t eq = name.find('=');
        if (eq != std::string::npos) {
            name.resize(eq);
        }
        std::size_t b = 0;
        while (b < name.size() &&
               std::isspace(static_cast<unsigned char>(name[b])) != 0) {
            ++b;
        }
        std::size_t e = name.size();
        while (e > b && std::isspace(static_cast<unsigned char>(name[e - 1])) != 0) {
            --e;
        }
        name = name.substr(b, e - b);
        if (name.empty()) {
            continue;
        }
        for (char& c : name) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        names.push_back(std::move(name));
    }
    return names;
}

bool glslQualifierListHasName(const std::string& list, std::string_view qualifier) {
    for (const std::string& n : glslQualifierNames(list)) {
        if (n == qualifier) {
            return true;
        }
    }
    return false;
}

}  // namespace

// The presence scanners below are text-blind: a layout qualifier spelled
// through a preprocessor macro — `layout(INPUT_LAYOUT) in;` — reads as
// absent, the injector then synthesises a default, and glslang reports a
// genuine conflict against the user's real declaration one line further
// down ("cannot change previously set input primitive"). Expand the
// preprocessor FIRST, with glslang's own preprocessor so object macros,
// function macros and #if arithmetic all resolve exactly as the real
// compile resolves them, and make the presence decision on that text.
// Injection, when still warranted, goes into the ORIGINAL source.
// Both scans expand with the compile's macros, and with its default version
// for a source without #version (appglLayoutScanPreprocess below): a scan
// that resolved a conditional otherwise than the compile would find
// declarations the compile never sees, or miss ones it sees.
namespace {
std::string appglLayoutScanPreprocess(std::string_view source, EShLanguage eshStage);
}  // namespace

std::string preprocessSourceForLayoutScan(std::string_view source) {
    // A source of any stage is expanded as a vertex shader, which the front
    // end accepts at every version (the front end's stage macro, such as
    // GL_FRAGMENT_SHADER, is then a vertex shader's); the geometry entry
    // point below keeps its name for its callers.
    return appglLayoutScanPreprocess(source, EShLangVertex);
}

std::string preprocessGeometrySourceForLayoutScan(std::string_view source) {
    return appglLayoutScanPreprocess(source, EShLangGeometry);
}

GeometryStageLayoutPresence scanGeometryStageLayouts(std::string_view source) {
    const std::string clean = stripGlslCommentsForScan(source);
    GeometryStageLayoutPresence found;
    forEachGlslLayoutDeclaration(clean, [&](const GlslLayoutDeclaration& d) {
        // The direction keyword disambiguates `layout(points) in;` (an input
        // primitive) from `layout(points) out;` (an output one).
        if (d.directionIn) {
            if (glslQualifierListHasName(d.merged, "points") ||
                glslQualifierListHasName(d.merged, "lines") ||
                glslQualifierListHasName(d.merged, "lines_adjacency") ||
                glslQualifierListHasName(d.merged, "triangles") ||
                glslQualifierListHasName(d.merged, "triangles_adjacency")) {
                found.inputPrimitive = true;
            }
        } else if (d.directionOut) {
            if (glslQualifierListHasName(d.merged, "points")) {
                found.outputPrimitive = true;
                found.outputPrimitiveKind = GL_POINTS;
            } else if (glslQualifierListHasName(d.merged, "line_strip")) {
                found.outputPrimitive = true;
                found.outputPrimitiveKind = GL_LINE_STRIP;
            } else if (glslQualifierListHasName(d.merged, "triangle_strip")) {
                found.outputPrimitive = true;
                found.outputPrimitiveKind = GL_TRIANGLE_STRIP;
            }
            if (glslQualifierListHasName(d.merged, "max_vertices")) {
                found.maxVertices = true;
            }
        }
    });
    return found;
}


namespace {

// ── Geometry input-array sizing (FR2) ──────────────────────────────────
//
// GLSL 1.50 §4.3.8.1: a geometry shader's per-vertex input arrays are sized
// by the input primitive — points 1, lines 2, triangles 3,
// lines_adjacency 4, triangles_adjacency 6 — and "it is a compile-time
// error if a size is declared that is inconsistent with the input
// primitive".  The synthesised `layout(...) in;` therefore may NOT be a
// constant: a unit declaring `in vec4 v[2];` and no layout is legal GLSL,
// and injecting `layout(triangles) in;` turns it into a compile error.
// That is the whole of the 8-row regression in
// docs/WAVE1-20260824/MEASUREMENT-VERDICT.md §3.

// One global `in` declaration's OUTERMOST array subscript.
struct GeometryInputArray {
    std::string name;
    // >0  declared size, e.g. `in vec4 v[2];`
    //  0  declared unsized, `in vec4 v[];`
    // -1  not an array, or a size this scanner cannot evaluate (a const-int
    //     expression such as `in vec4 v[N];`) — deliberately UNKNOWN rather
    //     than guessed.
    int extent = -1;
};

// GLSL basic type keywords that may carry an array-type subscript of their
// own (`in vec4[3] v[2];`, GLSL 4.20+).  The per-vertex dimension belongs to
// the VARIABLE, so a subscript attached to one of these is skipped.
bool glslIsBasicTypeKeyword(const std::string& id) {
    static const std::set<std::string> kTypes = {
        "float", "double", "int", "uint", "bool",
        "vec2", "vec3", "vec4", "dvec2", "dvec3", "dvec4",
        "ivec2", "ivec3", "ivec4", "uvec2", "uvec3", "uvec4",
        "bvec2", "bvec3", "bvec4",
        "mat2", "mat3", "mat4",
        "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4",
        "mat4x2", "mat4x3", "mat4x4",
        "dmat2", "dmat3", "dmat4",
        "dmat2x2", "dmat2x3", "dmat2x4", "dmat3x2", "dmat3x3", "dmat3x4",
        "dmat4x2", "dmat4x3", "dmat4x4",
    };
    return kTypes.count(id) != 0;
}

// Collect the outermost array subscript of every GLOBAL `in` declaration in
// comment-stripped `clean`.  Handles plain variables (`in vec4 v[2][4];`) and
// interface-block instance arrays (`in blk { … } inst[2][4];`).
//
// The OUTERMOST subscript is the per-vertex one.  Piglit's own
// tests/spec/arb_arrays_of_arrays/compiler/gs-input-sizing-inconsistent-valid.geom
// states the rule: declaring two geometry inputs with different array sizes
// "only causes a compile error when the outer most dimension differs".
//
// `in` inside a function body (brace depth > 0) or a parameter list (paren
// depth > 0) is a parameter qualifier, not a storage qualifier, and is skipped.
std::vector<GeometryInputArray> scanGeometryInputArrays(const std::string& clean) {
    std::vector<GeometryInputArray> out;
    const std::size_t n = clean.size();
    std::size_t i = 0;
    int braceDepth = 0;
    int parenDepth = 0;
    while (i < n) {
        const char c = clean[i];
        if (c == '{') { ++braceDepth; ++i; continue; }
        if (c == '}') { --braceDepth; ++i; continue; }
        if (c == '(') { ++parenDepth; ++i; continue; }
        if (c == ')') { --parenDepth; ++i; continue; }
        if (std::isalpha(static_cast<unsigned char>(c)) == 0 && c != '_') {
            ++i;
            continue;
        }
        std::size_t idEnd = i;
        while (idEnd < n && !glslIdentifierBoundary(clean[idEnd])) { ++idEnd; }
        const bool isIn = (idEnd - i == 2) && clean.compare(i, 2, "in") == 0;
        if (!isIn || braceDepth != 0 || parenDepth != 0) {
            i = idEnd;
            continue;
        }
        // Walk to the terminating `;`.  An interface-block body resets the
        // tail, so only the text AFTER `}` is searched for the instance name.
        std::size_t j = idEnd;
        std::size_t tailStart = idEnd;
        while (j < n && clean[j] != ';') {
            if (clean[j] == '{') {
                int d = 0;
                while (j < n) {
                    if (clean[j] == '{') { ++d; }
                    else if (clean[j] == '}') { --d; if (d == 0) { ++j; break; } }
                    ++j;
                }
                tailStart = j;
                continue;
            }
            ++j;
        }
        const std::string tail = clean.substr(tailStart, j - tailStart);

        // First `identifier [` in the tail whose identifier is not a basic
        // type keyword: that identifier is the declared variable.
        std::size_t t = 0;
        while (t < tail.size()) {
            if (std::isalpha(static_cast<unsigned char>(tail[t])) == 0 && tail[t] != '_') {
                ++t;
                continue;
            }
            std::size_t e = t;
            while (e < tail.size() && !glslIdentifierBoundary(tail[e])) { ++e; }
            const std::string id = tail.substr(t, e - t);
            std::size_t b = e;
            while (b < tail.size() &&
                   std::isspace(static_cast<unsigned char>(tail[b])) != 0) { ++b; }
            if (b < tail.size() && tail[b] == '[' && !glslIsBasicTypeKeyword(id)) {
                std::size_t close = tail.find(']', b);
                GeometryInputArray arr;
                arr.name = id;
                if (close != std::string::npos) {
                    std::string inner = tail.substr(b + 1, close - b - 1);
                    std::string trimmed;
                    for (char ch : inner) {
                        if (std::isspace(static_cast<unsigned char>(ch)) == 0) {
                            trimmed.push_back(ch);
                        }
                    }
                    if (trimmed.empty()) {
                        arr.extent = 0;            // `[]`
                    } else {
                        bool digits = true;
                        for (char ch : trimmed) {
                            if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
                                digits = false;
                                break;
                            }
                        }
                        // A non-literal extent (`in vec4 v[N];`) is left
                        // UNKNOWN on purpose; see the fallback in
                        // `chooseGeometryInputPrimitive`.
                        arr.extent = digits ? std::atoi(trimmed.c_str()) : -1;
                    }
                }
                out.push_back(std::move(arr));
                break;
            }
            t = e;
        }
        i = (j < n) ? j + 1 : n;
    }
    return out;
}

// True when the unit calls `.length()` on an input array it declared unsized.
//
// GLSL 1.50 §4.3.8.1's own worked example marks
//   in vec4 Color1[];    // size unknown
//   …Color1.length()…    // illegal, length() unknown
// as a COMPILE-TIME ERROR, and piglit
// tests/spec/glsl-1.50/compiler/gs-input-sizing-length-after-other-size.geom
// (`expect_result: fail`) tests exactly it.  Synthesising ANY input primitive
// at the top of the source gives Color1 a size and makes the call legal — so
// the injection would convert a correct reject into a false accept.  We
// decline to synthesise an input primitive for such a unit instead.
bool geometryUnitQueriesLengthOfUnsizedInput(
    const std::string& clean,
    const std::vector<GeometryInputArray>& arrays)
{
    for (const GeometryInputArray& a : arrays) {
        if (a.extent != 0 || a.name.empty()) {
            continue;
        }
        std::size_t p = 0;
        while ((p = clean.find(a.name, p)) != std::string::npos) {
            if (!glslTokenAt(clean, p, a.name)) { p += 1; continue; }
            std::size_t q = p + a.name.size();
            while (q < clean.size() &&
                   std::isspace(static_cast<unsigned char>(clean[q])) != 0) { ++q; }
            if (q < clean.size() && clean[q] == '.') {
                ++q;
                while (q < clean.size() &&
                       std::isspace(static_cast<unsigned char>(clean[q])) != 0) { ++q; }
                if (glslTokenAt(clean, q, "length")) {
                    return true;
                }
            }
            p = q;
        }
    }
    return false;
}

// ── Unsized geometry input arrays (FR3) ────────────────────────────────
//
// An input array declared `in vec4 v[];` carries no size of its own: GLSL
// 1.50 §4.3.8.1 sizes it from the input primitive, which for a unit that
// declares none may live in ANOTHER compilation unit of the same program.
// There is no local truth to read.  What the unit does state is the largest
// constant index it applies to that array, and any synthesised primitive
// MUST be able to hold it or a legal unit is rejected — that is the second
// half of the 8-row regression (the four
// `spec@glsl-1.50@linker@intrastage-unsized-interface-array*` rows, which
// index `i[3]` and `i[4]` through an unsized array).
struct GeometryInputIndexScan {
    int maxConstant = -1;   // largest integer-literal index seen, -1 for none
    bool dynamic = false;   // at least one index is not an integer literal
};

// Largest constant subscript applied to `name`, and whether any subscript is
// non-constant.  The declaration's own `[]` is empty and contributes nothing.
GeometryInputIndexScan scanGeometryInputIndices(const std::string& clean,
                                                const std::string& name) {
    GeometryInputIndexScan scan;
    if (name.empty()) {
        return scan;
    }
    std::size_t p = 0;
    while ((p = clean.find(name, p)) != std::string::npos) {
        if (!glslTokenAt(clean, p, name)) {
            p += 1;
            continue;
        }
        std::size_t q = p + name.size();
        while (q < clean.size() &&
               std::isspace(static_cast<unsigned char>(clean[q])) != 0) { ++q; }
        if (q >= clean.size() || clean[q] != '[') {
            p = q;
            continue;
        }
        int depth = 0;
        std::size_t close = std::string::npos;
        for (std::size_t i = q; i < clean.size(); ++i) {
            if (clean[i] == '[') { ++depth; }
            else if (clean[i] == ']') { if (--depth == 0) { close = i; break; } }
        }
        if (close == std::string::npos) {
            break;
        }
        std::string inner;
        for (std::size_t i = q + 1; i < close; ++i) {
            if (std::isspace(static_cast<unsigned char>(clean[i])) == 0) {
                inner.push_back(clean[i]);
            }
        }
        if (!inner.empty()) {
            bool digits = true;
            for (char ch : inner) {
                if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
                    digits = false;
                    break;
                }
            }
            if (digits) {
                const int v = std::atoi(inner.c_str());
                if (v > scan.maxConstant) { scan.maxConstant = v; }
            } else {
                scan.dynamic = true;
            }
        }
        p = close + 1;
    }
    return scan;
}

// GLSL 1.50 §4.3.8.1 Table: input primitive -> per-vertex array size.
const char* glslInputPrimitiveForVertexCount(int vertices) {
    switch (vertices) {
        case 1: return "points";
        case 2: return "lines";
        case 3: return "triangles";
        case 4: return "lines_adjacency";
        case 6: return "triangles_adjacency";
        default: return nullptr;
    }
}

}  // namespace

GeometryInputPrimitiveChoice chooseGeometryInputPrimitive(std::string_view source) {
    const std::string clean = stripGlslCommentsForScan(source);
    const std::vector<GeometryInputArray> arrays = scanGeometryInputArrays(clean);

    GeometryInputPrimitiveChoice choice;

    if (geometryUnitQueriesLengthOfUnsizedInput(clean, arrays)) {
        choice.decline = true;
        choice.reason = "length() on an unsized input array";
        return choice;
    }

    int declared = 0;
    for (const GeometryInputArray& a : arrays) {
        if (a.extent > declared) {
            declared = a.extent;
        }
    }
    if (declared > 0) {
        // A DECLARED size is not a preference, it is the shader's own
        // statement of the primitive.  Map it exactly.
        const char* primitive = glslInputPrimitiveForVertexCount(declared);
        if (primitive == nullptr) {
            // e.g. `in vec4 v[5];` — no input primitive has 5 vertices, so
            // the unit is ill-formed however we complete it.  Decline and
            // let glslang report it.
            choice.decline = true;
            choice.reason = "declared input array size matches no input primitive";
            return choice;
        }
        choice.primitive = primitive;
        choice.reason = "declared input array size";
        return choice;
    }

    // FR3: no DECLARED size, so look at what the unit statically indexes
    // through its unsized input arrays.
    //
    // Any admissible primitive is equally correct here — the real size comes
    // from another compilation unit, and this copy exists only to get past
    // glslang's single-stage link.  So deviate from the historic `triangles`
    // ONLY when `triangles` cannot hold the unit's own constant indexing;
    // otherwise every shader that compiles today keeps byte-identical SPIR-V.
    int required = 0;
    bool anyConstant = false;
    bool anyDynamic = false;
    for (const GeometryInputArray& a : arrays) {
        if (a.extent != 0) {
            continue;
        }
        const GeometryInputIndexScan scan = scanGeometryInputIndices(clean, a.name);
        if (scan.dynamic) {
            anyDynamic = true;
        }
        if (scan.maxConstant >= 0) {
            anyConstant = true;
            if (scan.maxConstant + 1 > required) {
                required = scan.maxConstant + 1;
            }
        }
    }
    // A dynamic subscript bounds nothing.  Note this is an EXPLICIT fallback,
    // not an accident: a non-constant index into an unsized input array is
    // itself illegal GLSL (the array has no size to bound it), so glslang
    // will report the unit either way; we simply do not let it change the
    // primitive we synthesise.
    if (anyConstant && required > 3) {
        for (int candidate : {4, 6}) {
            if (candidate >= required) {
                choice.primitive = glslInputPrimitiveForVertexCount(candidate);
                choice.reason = "smallest input primitive holding the largest "
                                "constant index of an unsized input array";
                return choice;
            }
        }
        // Larger than triangles_adjacency: no input primitive can hold it.
        choice.decline = true;
        choice.reason = "constant index into an unsized input array exceeds "
                        "every input primitive";
        return choice;
    }

    // `triangles` is the default this code has always synthesised; keep it.
    choice.primitive = "triangles";
    choice.reason = anyDynamic
        ? "default (unsized input array indexed dynamically)"
        : "default (no sized input array declared)";
    return choice;
}

std::string injectMissingGeometryStageLayoutsForGlslang(std::string_view source) {
    const std::string expanded = preprocessGeometrySourceForLayoutScan(source);
    const std::string_view scanView =
        expanded.empty() ? source : std::string_view(expanded);
    const GeometryStageLayoutPresence found = scanGeometryStageLayouts(scanView);
    if (found.complete()) {
        return std::string(source);
    }

    // FR2 marker: APPGL-FR2-GS-PRIM.  The input primitive is inferred from
    // the shader, never hardcoded.  `decline` means we could not name one
    // that is certainly correct, in which case NOTHING is synthesised and
    // glslang reports the unit exactly as it would have before FR1.
    const GeometryInputPrimitiveChoice inputChoice =
        found.inputPrimitive ? GeometryInputPrimitiveChoice{}
                             : chooseGeometryInputPrimitive(scanView);
    std::string injected;
    if (!found.inputPrimitive && !inputChoice.decline) {
        injected += "layout(";
        injected += inputChoice.primitive;
        injected += ") in;\n";
    }
    // `layout(points, max_vertices = 1) out;` when BOTH output items are
    // missing reproduces byte-for-byte what the superseded
    // `injectDefaultGeometryOutputLayoutForGlslang` emitted, so every shader
    // that already took that path keeps its existing SPIR-V.
    //
    // The half-declared cases are completed too. Four negative tests in
    // `arb_shading_language_420pack` / `arb_enhanced_layouts` used to pass
    // only because glslang rejected them on the missing `max_vertices`
    // rather than on the rule they test; `validateLayoutQualifierDeclarationForm`
    // below now enforces that rule directly, so they stay green on their
    // own merits.
    if (!found.outputPrimitive && !found.maxVertices) {
        injected += "layout(points, max_vertices = 1) out;\n";
    } else if (!found.outputPrimitive) {
        injected += "layout(points) out;\n";
    } else if (!found.maxVertices) {
        injected += "layout(max_vertices = 1) out;\n";
    }
    if (injected.empty()) {
        return std::string(source);
    }

    std::string out(source);
    out.insert(glslPreambleInsertOffset(out), injected);
    if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
        std::fprintf(stderr,
            "[APPGL-FR1-GS-LAYOUT][APPGL-FR2-GS-PRIM prim=%s why=%s] "
            "injected in=%d out=%d max_vertices=%d: %s",
            inputChoice.decline ? "<declined>" : inputChoice.primitive,
            inputChoice.reason,
            found.inputPrimitive ? 0 : 1,
            found.outputPrimitive ? 0 : 1,
            found.maxVertices ? 0 : 1,
            injected.c_str());
    }
    return out;
}


namespace {

// The `#version` directive of a comment-stripped source: its number (110,
// GLSL's own default, when absent) and whether it names the `es` profile.
// The two are read together on purpose -- they must describe the SAME
// directive, and the number alone is meaningless without the profile
// because ESSL and desktop GLSL number independently (`310 es` is not
// "below 420").
struct GlslSourceVersion {
    int number = 110;
    bool es = false;
};

GlslSourceVersion glslSourceVersion(const std::string& clean) {
    std::size_t p = 0;
    while ((p = clean.find("#version", p)) != std::string::npos) {
        std::size_t q = p + 8;
        while (q < clean.size() && (clean[q] == ' ' || clean[q] == '\t')) {
            ++q;
        }
        int value = 0;
        bool any = false;
        while (q < clean.size() && std::isdigit(static_cast<unsigned char>(clean[q])) != 0) {
            value = value * 10 + (clean[q] - '0');
            ++q;
            any = true;
        }
        if (any) {
            GlslSourceVersion out;
            out.number = value;
            while (q < clean.size() && (clean[q] == ' ' || clean[q] == '\t')) {
                ++q;
            }
            // The optional profile token is `core`, `compatibility` or `es`.
            const bool wholeToken =
                q + 2 >= clean.size() ||
                (std::isalnum(static_cast<unsigned char>(clean[q + 2])) == 0 &&
                 clean[q + 2] != '_');
            out.es = q + 2 <= clean.size() &&
                     clean.compare(q, 2, "es") == 0 && wholeToken;
            return out;
        }
        p += 8;
    }
    return {};
}

// True when `#extension <name> : enable|require|warn` appears (or the
// blanket `#extension all : enable|require`).
bool glslSourceEnablesExtension(const std::string& clean, std::string_view name) {
    std::size_t p = 0;
    while ((p = clean.find("#extension", p)) != std::string::npos) {
        std::size_t q = p + 10;
        while (q < clean.size() && (clean[q] == ' ' || clean[q] == '\t')) {
            ++q;
        }
        const std::size_t nameStart = q;
        while (q < clean.size() &&
               (std::isalnum(static_cast<unsigned char>(clean[q])) != 0 || clean[q] == '_')) {
            ++q;
        }
        const std::string got = clean.substr(nameStart, q - nameStart);
        while (q < clean.size() && (clean[q] == ' ' || clean[q] == '\t')) {
            ++q;
        }
        if (q < clean.size() && clean[q] == ':') {
            ++q;
            while (q < clean.size() && (clean[q] == ' ' || clean[q] == '\t')) {
                ++q;
            }
            const bool on = clean.compare(q, 6, "enable") == 0 ||
                            clean.compare(q, 7, "require") == 0 ||
                            clean.compare(q, 4, "warn") == 0;
            if (on && (got == name || got == "all")) {
                return true;
            }
        }
        p += 10;
    }
    return false;
}

// The uniform / shader-storage BLOCK layout-qualifier-names, i.e. the ones
// whose repetition the spec DEFINES rather than forbids.
//
// The GLSL 4.30 spec Sec. 4.4 -- the version the CTS shader below declares --
// carries only the ARB_shading_language_420pack sentence ("More than one
// layout qualifier may appear in a single declaration. If the same
// layout-qualifier-name occurs in multiple layout qualifiers for the same
// declaration, the last one overrides the former ones."), and says of the
// id-list that "[g]enerally, they can be listed in any order. Order-dependent
// meanings exist only if explicitly called out below."  Sec. 4.4.5 ("Uniform
// and Shader Storage Block Layout Qualifiers") is exactly such a call-out and
// it defines each of these six names as an OVERRIDE, one of them naming its
// own repetition outright: "The std140 and std430 qualifiers override only
// the packed, shared, std140, and std430 qualifiers; other qualifiers are
// inherited."  That sentence is unchanged from GLSL 4.30 through 4.60, and
// ESSL 3.10's Sec. 4.4.4 carries it verbatim.
//
// So `layout(std430, column_major, std140, std430, row_major, packed, shared)
// buffer;` is a legal sequence of overrides, not a repetition error -- which
// is why the CTS uses it as DELIBERATE positive syntax, in both of the only
// two CTS source files that repeat a layout-qualifier-name at all (a scan of
// all 2,101 sources under specs/VK-GL-CTS; both repeat `std430` and nothing
// else repeats anywhere):
//
//   external/openglcts/modules/gl/gl4cShaderStorageBufferObjectTests.cpp
//     :1089, :1194 -- `#version 430 core` (kGLSLVer at :76) --
//     KHR-GL46.shader_storage_buffer_object.basic-syntax{,SSO}
//   external/openglcts/modules/common/glcShaderStorageBufferObjectTests.cpp
//     :915, :1025, :1132 -- `#version 310 es` (kGLSLVer at :75) --
//     KHR-GL46.es_31_compatibility.shader_storage_buffer_object.
//     basic-syntax{-vs,-cs,SSO}
//
// Rejecting it failed exactly those five KHR-GL46 cases.
//
// Keying on the NAME alone is sufficient: Sec. 4.4.5 allows these six only on
// uniform / shader-storage interfaces ("Layout qualifiers can be used for
// uniform and shader storage blocks, but not for non-block uniform
// declarations"), so no other declaration form can reach this exemption with
// a name in this set.  The four `*-no-420-pack.geom` /
// `*-no-enhanced-layouts.geom` negative tests repeat `stream`, which is not
// in the set and still rejects.
bool isBlockLayoutOverrideQualifier(const std::string& name) {
    return name == "shared" || name == "packed" || name == "std140" ||
           name == "std430" || name == "row_major" || name == "column_major";
}

// binding and offset may also repeat inside one layout qualifier below
// GLSL 4.40, as in `layout(binding = 7, offset = 8, offset = 0) uniform
// atomic_uint c;`. Such a source is accepted with the meaning GLSL 4.40
// and GL_ARB_enhanced_layouts give a repeated name (GLSL 4.60 section
// 4.4: "the last occurrence overrides the former occurrence(s)"): the
// front end keeps the last value, and so do the runtime's text readers of
// these qualifiers (parseLayoutIntegerQualifier and
// parseExplicitOpaqueBindings). Every other name keeps the once-only
// rule below that bar.
bool isRepeatableBindingOrOffsetQualifier(const std::string& name) {
    return name == "binding" || name == "offset";
}

}  // namespace

int glslDeclaredSourceVersion(std::string_view source)
{
    return glslSourceVersion(stripGlslCommentsForScan(source)).number;
}

LayoutQualifierFormResult validateLayoutQualifierDeclarationForm(
    std::string_view source)
{
    const std::string clean = stripGlslCommentsForScan(source);
    const GlslSourceVersion version = glslSourceVersion(clean);

    // ESSL: neither rule below exists in that language, so neither may be
    // applied to it.
    //
    // The OpenGL ES Shading Language 3.10 spec's Sec. 4.4 ("Layout
    // Qualifiers") carries no equivalent of desktop GLSL's "more than one
    // layout qualifier may appear in a single declaration" sentence and no
    // once-only rule at all; it says only that layout-qualifier-ids
    // "[g]enerally ... can be listed in any order. Order-dependent meanings
    // exist only if explicitly called out below." Sec. 4.4.4 ("Uniform and
    // Shader Storage Block Layout Qualifiers") is exactly such a call-out,
    // and it defines the repeated-name case rather than forbidding it: a
    // global `layout(layout-qualifier-id-list) buffer;` has "the previous
    // default qualification ... first inherited and then overridden as per
    // the override rules listed below for each qualifier listed in the
    // declaration", one of which reads "The std140 and std430 qualifiers
    // override only the packed, shared, std140 and std430 qualifiers".
    //
    // `GL_ARB_shading_language_420pack` and `GL_ARB_enhanced_layouts` are
    // desktop-only extensions that no ES shader can enable, and an ESSL
    // `310` is not comparable with the desktop `420` / `440` bars below.
    // glslang encodes the same split everywhere it raises these bars: each
    // 420pack requirement is `~EEsProfile, 420`
    // (third_party/glslang/glslang/MachineIndependent/ParseHelper.cpp:998,
    // 1104, 4331, 7135, 9602 -- and :4314 spells the predicate out as
    // `!isEsProfile() && (version >= 420 || extensionTurnedOn(
    // E_GL_ARB_shading_language_420pack))`), while an enhanced_layouts
    // feature that does reach ES gets its own separate, far lower bar
    // (`EEsProfile, 300`, ParseHelper.cpp:10460).
    //
    // Measured cost of the missing predicate: the desktop bars applied to
    // an ES source rejected `layout(std430, column_major, std140, std430,
    // row_major, packed, shared) buffer;` -- the CTS's deliberate
    // POSITIVE-syntax shader at `#version 310 es`
    // (specs/VK-GL-CTS/external/openglcts/modules/common/
    // glcShaderStorageBufferObjectTests.cpp:915, 1025, 1132) -- and failed
    // five KHR-GL46 `shader_storage_buffer_object.basic-syntax*` cases.
    if (version.es) {
        return {};
    }

    const bool allow420pack =
        version.number >= 420 ||
        glslSourceEnablesExtension(clean, "GL_ARB_shading_language_420pack");
    const bool allowEnhancedLayouts =
        version.number >= 440 ||
        glslSourceEnablesExtension(clean, "GL_ARB_enhanced_layouts");
    if (allow420pack && allowEnhancedLayouts) {
        return {};
    }

    LayoutQualifierFormResult result;
    forEachGlslLayoutDeclaration(clean, [&](const GlslLayoutDeclaration& d) {
        if (!result.ok) {
            return;
        }
        if (!allow420pack && d.groups.size() > 1) {
            result.ok = false;
            result.error =
                "ERROR: 0:0: '' : more than one layout qualifier in a single "
                "declaration requires GL_ARB_shading_language_420pack or "
                "GLSL 4.20\n";
            return;
        }
        if (allowEnhancedLayouts) {
            return;
        }
        for (const std::string& group : d.groups) {
            std::vector<std::string> names = glslQualifierNames(group);
            std::sort(names.begin(), names.end());
            for (std::size_t i = 1; i < names.size(); ++i) {
                if (names[i] != names[i - 1]) {
                    continue;
                }
                if (isBlockLayoutOverrideQualifier(names[i])) {
                    continue;
                }
                if (isRepeatableBindingOrOffsetQualifier(names[i])) {
                    continue;
                }
                result.ok = false;
                result.error =
                    "ERROR: 0:0: '" + names[i] +
                    "' : the same layout-qualifier-name may appear only "
                    "once in a layout qualifier without "
                    "GL_ARB_enhanced_layouts or GLSL 4.40\n";
                return;
            }
        }
    });
    return result;
}

namespace {

// Names AppGL's own glslang preamble injects (appglGlslangPreamble below).
// Exported so the unadvertised-extension derivation can exempt them, for two
// reasons. glslang would otherwise refuse its own preamble. And the same
// names are implemented but not yet advertised, while CTS requires them by
// name in shaders it compiles on every GL 4.6 driver (pipeline statistics,
// frag-coord conventions, sample variables, multisample interpolation), so a
// user directive for them stays honoured until they are advertised; the
// Piglit rows that measure their refusal retire when that happens.
const std::vector<std::string>& appglPreambleInjectedExtensions() {
    static const std::vector<std::string> names = {
        "GL_ARB_shader_atomic_counters",
        "GL_ARB_shader_atomic_counter_ops",
        "GL_ARB_shading_language_420pack",
        "GL_ARB_shader_storage_buffer_object",
        "GL_ARB_separate_shader_objects",
        "GL_ARB_sample_shading",
        "GL_OES_sample_variables",
        "GL_OES_shader_multisample_interpolation",
    };
    return names;
}

// Extensions glslang REGISTERS (so a directive naming one is honoured and the
// derivation below counts it as known) but whose macro its own preamble never
// #defines when it generates SPIR-V, unlike the other desktop extensions it
// registers. A GL driver defines the macro for every extension it advertises
// (most extension specifications add "#define <name> 1" to the shading
// language), so the advertised names in this gap get their `#define` from
// AppGL's preamble. The gap is Versions.cpp extensionBehavior minus
// getPreamble's desktop block; only its advertised names matter, and each of
// them is listed here or, when the front end declares its features only from
// a later version, in the list below.
const std::vector<std::string>& appglGlslangKnownWithoutMacro() {
    static const std::vector<std::string> names = {
        "GL_ARB_shader_atomic_counter_ops",
        // Registered, and given its macro only for a target that is not SPIR-V; advertised while the launch flag
        // requests it (extensions::bindlessTextureRequested), which the front end then honours.
        "GL_ARB_bindless_texture",
        // #include and the named-string tree. The extension's own text adds no
        // #define; the name is defined as every other advertised name is.
        "GL_ARB_shading_language_include",
        // The level-of-detail lookups of the shadow sampler types.
        "GL_EXT_texture_shadow_lod",
    };
    return names;
}

// Names of the same gap whose shading-language features the front end
// declares only from a later version: the macro is defined for a desktop
// source declared at that version or later, while the name is advertised, so
// that a shader testing it never takes a branch the front end cannot compile.
struct AppGLMacroFromVersion {
    const char* name;
    int firstVersion;
};
const std::vector<AppGLMacroFromVersion>& appglGlslangKnownWithoutMacroFromVersion() {
    static const std::vector<AppGLMacroFromVersion> names = {
        // gl_Layer and gl_ViewportIndex of the vertex and tessellation
        // evaluation stages, declared from GLSL 4.10 (the extension requires
        // OpenGL 4.1).
        {"GL_ARB_shader_viewport_layer_array", 410},
    };
    return names;
}

// The runtime's view of extension support, derived once from the resolved
// GL_EXTENSIONS string and glslang's registered extension table (a generated
// header). The two tables could not see each other: glslang accepted
// `#extension X : require` for extensions AppGL never advertised and rejected
// directives for extensions AppGL supports but glslang does not know.
struct AppGLExtensionSets {
    std::vector<std::string> unadvertised;       // known to glslang, not advertised
    std::vector<std::string> advertisedUnknown;  // advertised, unknown to glslang
    std::string preambleDirectives;              // #undef / #define lines
    // #define lines for a source declared at the version or later
    std::vector<std::pair<int, std::string>> directivesFromVersion;
};

// Extensions AppGL implements but does not yet advertise. A user directive
// naming one is honoured and its macro stays defined: the conformance suite,
// and applications written for conformant 4.6 drivers, require these by name
// in shaders they compile wherever the extension is advertised. Refusing them
// was measured against the suite and regressed 73 cases (cull distance 33,
// image bindings 16, image size 12, image load/store 11, texture size
// promotion 1); Piglit likewise, where 43 multisample texel-fetch rows
// require fragment_coord_conventions in a shader the test compiles on any
// GL 3.2 driver. Each advertisement removes its entry, and the Piglit rows
// that measure refusal of a name listed here retire when it is advertised.
const std::vector<std::string>& appglImplementedUnadvertisedExtensions() {
    static const std::vector<std::string> names = {
        // ARB_shading_language_include's #include machinery in the front end:
        // enabling the ARB name implicitly enables the cpp-style line
        // directive (Versions.cpp), and the include prologue emits a
        // filename-based #line that requires it. Refusing the name breaks
        // every #include; it is never advertised to GL clients.
        "GL_GOOGLE_cpp_style_line_directive",
        "GL_GOOGLE_include_directive",
    };
    return names;
}

const AppGLExtensionSets& appglExtensionSets() {
    static const AppGLExtensionSets sets = [] {
        AppGLExtensionSets s;
        std::set<std::string> advertised;
        const std::size_t count = extensions::ExtensionRegistry::extensionCount();
        for (std::size_t i = 0; i < count; ++i) {
            if (const char* name = extensions::ExtensionRegistry::extensionAt(i)) {
                advertised.insert(name);
            }
        }
        // GL_KHR_shader_subgroup reaches shaders through one shading-language
        // name per supported feature; those names are supported exactly while
        // the GL name is advertised.
        if (advertised.count("GL_KHR_shader_subgroup") != 0) {
            for (const auto& feature : extensions::kSubgroupFeatures) {
                advertised.insert(feature.shadingLanguageExtension);
            }
        }
        const std::set<std::string> known(std::begin(kGlslangKnownExtensions),
                                          std::end(kGlslangKnownExtensions));
        std::set<std::string> exempt(appglPreambleInjectedExtensions().begin(),
                                     appglPreambleInjectedExtensions().end());
        exempt.insert(appglImplementedUnadvertisedExtensions().begin(),
                      appglImplementedUnadvertisedExtensions().end());
        // Extensions behind an advertising gate exist in the runtime by
        // construction; while a gate is off the extension is implemented but
        // unadvertised, and its directives are honoured for the same reason.
        // A name advertised by default whose gate is switched off is not:
        // it is absent from the shading language as from the extension
        // string (absentFromShadersWhileOff).
        for (const extensions::ExtensionAdvertisingState& gate :
             extensions::extensionAdvertisingSnapshot()) {
            if (gate.extensionName != nullptr && !gate.resolution.enabled &&
                !gate.absentFromShadersWhileOff) {
                exempt.insert(gate.extensionName);
            }
        }
        // While the task and mesh stages are requested at launch their
        // shaders, and the fragment shaders that read per-primitive inputs,
        // enable GL_EXT_mesh_shader before the name is advertised; the two
        // shader types are created only under the same switch.
        if (extensions::meshShaderStagesRequested()) {
            exempt.insert("GL_EXT_mesh_shader");
        }
        for (const std::string& name : known) {
            if (advertised.count(name) == 0 && exempt.count(name) == 0) {
                s.unadvertised.push_back(name);
                // glslang's own preamble #defines every extension macro it
                // knows; an unsupported extension's macro must be absent.
                s.preambleDirectives += "#undef " + name + "\n";
            }
        }
        for (const std::string& name : advertised) {
            if (known.count(name) == 0) {
                s.advertisedUnknown.push_back(name);
                s.preambleDirectives += "#define " + name + " 1\n";
            }
        }
        // Known to glslang, macro absent from its preamble: define it when
        // advertised, exactly as for the unknown names above. Unadvertised
        // (gate off) leaves it undefined, which is what the negated-require
        // preprocessor rows measure.
        for (const std::string& name : appglGlslangKnownWithoutMacro()) {
            if (advertised.count(name) != 0) {
                s.preambleDirectives += "#define " + name + " 1\n";
            }
        }
        for (const AppGLMacroFromVersion& entry : appglGlslangKnownWithoutMacroFromVersion()) {
            if (advertised.count(entry.name) != 0) {
                s.directivesFromVersion.emplace_back(entry.firstVersion,
                                                     std::string("#define ") + entry.name + " 1\n");
            }
        }
        return s;
    }();
    return sets;
}

// The one preamble every glslang path uses: the single-stage compile, the
// same-stage multi-unit link and both linked-pair paths (validation and
// compilation). Two copies of this logic once drifted, leaving two paths
// disagreeing about which macros were defined; a path that set no preamble
// at all refused sources the per-stage compile accepted.
// An ES-profile source is compiled through the ES compatibility extensions,
// whose extension surface GL_EXTENSIONS does not describe: the OES names such
// a source may require (image atomics, sample variables) are implemented
// behind ARB_ES3_1_compatibility. glslang's own table answers for it, but for
// the names of reading the framebuffer (kEsFramebufferFetchExtensions).
bool appglSourceIsEsProfile(std::string_view source) {
    std::size_t pos = 0;
    while (pos < source.size()) {
        std::size_t eol = source.find('\n', pos);
        if (eol == std::string_view::npos) eol = source.size();
        std::string_view line = source.substr(pos, eol - pos);
        std::size_t i = line.find_first_not_of(" \t\r");
        if (i != std::string_view::npos && line[i] == '#') {
            std::size_t k = line.find_first_not_of(" \t", i + 1);
            if (k != std::string_view::npos && line.substr(k, 7) == "version") {
                std::size_t d = line.find_first_not_of(" \t", k + 7);
                while (d != std::string_view::npos && d < line.size() && line[d] >= '0' && line[d] <= '9') ++d;
                std::size_t p = (d == std::string_view::npos) ? d : line.find_first_not_of(" \t", d);
                return p != std::string_view::npos && line.substr(p, 2) == "es" &&
                       (p + 2 == line.size() || line[p + 2] == ' ' || line[p + 2] == '\t' ||
                        line[p + 2] == '\r' || line[p + 2] == '/');
            }
        }
        pos = eol + 1;
    }
    return false;
}

// The front end registers the names of reading the framebuffer in a
// fragment shader for ES-profile sources too, but its ES preamble defines
// none of their macros. For an ES-profile source each of them the extension
// list holds gets its macro here (OpenGL ES Shading Language 3.20 section
// 3.4: the macro "is always defined in an implementation that supports the
// extension"); each it does not hold is refused there as in desktop GLSL
// (appglEsUnadvertisedExtensions below).
constexpr const char* kEsFramebufferFetchExtensions[] = {
    "GL_EXT_shader_framebuffer_fetch",
    "GL_EXT_shader_framebuffer_fetch_non_coherent",
    "GL_ARM_shader_framebuffer_fetch_depth_stencil",
};

const std::string& appglEsPreambleDirectives() {
    static const std::string directives = [] {
        std::string defines;
        for (const char* name : kEsFramebufferFetchExtensions) {
            if (extensions::ExtensionRegistry::isExtensionActive(name)) {
                defines += std::string("#define ") + name + " 1\n";
            }
        }
        return defines;
    }();
    return directives;
}

std::string appglGlslangPreamble(std::string_view source, EShLanguage eshStage) {
    const bool usesAtomicCounters =
        source.find("atomic_uint") != std::string_view::npos ||
        source.find("atomicCounter") != std::string_view::npos;
    const bool usesShaderStorageBuffers =
        source.find("shader_storage_buffer_object") != std::string_view::npos ||
        source.find(" buffer ") != std::string_view::npos ||
        source.find(") buffer") != std::string_view::npos ||
        source.find("\nbuffer ") != std::string_view::npos;
    // GL_ARB_compute_shader adds GLSL 4.20's atomic memory functions for
    // `shared` variables (its section 8.11 addition), but glslang keys the
    // eight atomic* built-ins on GL_ARB_shader_storage_buffer_object
    // alone below 4.30 (Initialize.cpp). A 4.20 kernel with only shared
    // atomics therefore fails with "required extension not requested".
    // Every desktop compute stage gets the SSBO enable: it is advertised,
    // its macro is already defined, and at 4.30+ the directive is inert.
    const bool desktopComputeStage =
        eshStage == EShLangCompute && !appglSourceIsEsProfile(source);
    const bool redeclaresPerVertexBlock =
        source.find("gl_PerVertex") != std::string_view::npos &&
        source.find('{') != std::string_view::npos;

    std::string preamble = appglSourceIsEsProfile(source)
        ? appglEsPreambleDirectives()
        : appglExtensionSets().preambleDirectives;
    if (!appglExtensionSets().directivesFromVersion.empty() && !appglSourceIsEsProfile(source)) {
        const int declaredVersion = glslDeclaredSourceVersion(source);
        for (const auto& [firstVersion, directive] : appglExtensionSets().directivesFromVersion) {
            if (declaredVersion >= firstVersion) {
                preamble += directive;
            }
        }
    }
    if (usesAtomicCounters) {
        // glslang's Vulkan path gates the GL 4.2/4.6 atomic-counter built-ins
        // more strictly than desktop GL drivers. CTS supplies #version 420/450
        // shaders without explicit extension lines; inject the desktop-GL
        // extensions as a preamble so atomic_uint and atomicCounter* parse.
        preamble += "#extension GL_ARB_shader_atomic_counters : enable\n";
        preamble += "#extension GL_ARB_shader_atomic_counter_ops : enable\n";
    }
    if (usesAtomicCounters || usesShaderStorageBuffers || desktopComputeStage) {
        preamble += "#extension GL_ARB_shading_language_420pack : enable\n";
        preamble += "#extension GL_ARB_shader_storage_buffer_object : enable\n";
    }
    if (redeclaresPerVertexBlock) {
        // Glslang gates built-in block redeclaration at GLSL 4.10 or
        // ARB_separate_shader_objects. Desktop GL 4.x CTS shaders often
        // redeclare gl_PerVertex in #version 400/420 sources, so enable
        // the GL extension for the glslang-visible frontend only.
        preamble += "#extension GL_ARB_separate_shader_objects : enable\n";
    }
    if (eshStage == EShLangFragment) {
        // The sample-variables built-ins are version-gated below 450 without
        // an explicit directive; real GL drivers accept them anyway. The third
        // directive is split out because it -- and only it -- reclassifies the
        // token `sample` as a keyword (see fragmentPreambleMaySampleQualify).
        // It is an OpenGL ES extension and goes to an ES-profile source
        // only: desktop GLSL has the keyword from 4.00, or below 4.00 with
        // GL_ARB_gpu_shader5 or GL_NV_gpu_shader5 enabled by the source.
        preamble += "#extension GL_ARB_sample_shading : enable\n";
        preamble += "#extension GL_OES_sample_variables : enable\n";
        const bool esSource = appglSourceIsEsProfile(source);
        if (esSource && fragmentPreambleMaySampleQualify(source)) {
            preamble += "#extension GL_OES_shader_multisample_interpolation : enable\n";
        } else if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
            std::fprintf(stderr, esSource
                ? "[glslang-preamble] `sample` used as an identifier; "
                  "GL_OES_shader_multisample_interpolation withheld\n"
                : "[glslang-preamble] desktop source; "
                  "GL_OES_shader_multisample_interpolation withheld\n");
        }
    }
    return preamble;
}

// The names of reading the framebuffer (kEsFramebufferFetchExtensions) the
// extension list does not hold (the depth and stencil read's name while its
// flag is off) are refused for an ES-profile source as in desktop GLSL.
const std::vector<std::string>& appglEsUnadvertisedExtensions() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> unlisted;
        for (const char* name : kEsFramebufferFetchExtensions) {
            if (!extensions::ExtensionRegistry::isExtensionActive(name)) {
                unlisted.push_back(name);
            }
        }
        return unlisted;
    }();
    return names;
}

void appglApplyExtensionSets(glslang::TShader& shader, std::string_view source) {
    if (appglSourceIsEsProfile(source)) {
        // glslang's table answers for ES-profile sources, but for the names
        // above.
        shader.setAppGLUnadvertisedExtensions(appglEsUnadvertisedExtensions());
        return;
    }
    const AppGLExtensionSets& sets = appglExtensionSets();
    shader.setAppGLUnadvertisedExtensions(sets.unadvertised);
    shader.setAppGLAdvertisedUnknownExtensions(sets.advertisedUnknown);
}

// The version glCompileShader's compile gives a source that declares none
// (the default version it passes to compileGLSL).
constexpr int kCompileDefaultGlslVersion = 330;

// A layout scan's expansion, with the compile's macros. The compile runs
// the front end for SPIR-V under the relaxed Vulkan rules (compileGLSL
// below); a scan runs it with GLSL's own rules and no target, under which a
// source keeps the versions and directives a scan reads. The front end's own
// macros differ between the two in two names, and the scan's preamble undoes
// that difference first: GL_ARB_bindless_texture, defined only without a
// SPIR-V target, is removed (the runtime's preamble defines it again while
// the name is advertised), and VULKAN is defined as the compile's client
// defines it, to the dialect version compileGLSL gives the input. The
// compile's own preamble follows.
std::string appglLayoutScanPreprocess(std::string_view source, EShLanguage eshStage) {
    ensureGlslangInit();
    glslang::TShader shader(eshStage);
    const char* sourcePtr = source.data();
    int sourceLen = static_cast<int>(source.size());
    shader.setStringsWithLengths(&sourcePtr, &sourceLen, 1);
    const std::string preamble = "#undef GL_ARB_bindless_texture\n#define VULKAN " +
                                 std::to_string(static_cast<int>(glslang::EShTargetVulkan_1_0)) + "\n" +
                                 appglGlslangPreamble(source, eshStage);
    shader.setPreamble(preamble.c_str());
    const TBuiltInResource appglResources = appglBuiltInResources();
    std::string expanded;
    glslang::TShader::ForbidIncluder includer;
    if (!shader.preprocess(&appglResources, kCompileDefaultGlslVersion, ENoProfile,
                           /*forceDefaultVersionAndProfile=*/false,
                           /*forwardCompatible=*/false, EShMsgDefault,
                           &expanded, includer)) {
        return {};
    }
    return expanded;
}

// The GL type of one element of a leaf the front end kept an initial value
// for (the uniform types of GL 4.6 core section 7.3.1.1 that a constant
// can initialize); 0 for a type the uniform interface does not list.
GLenum uniformInitialValueType(const glslang::TIntermediate::TAppGLUniformInitialValue& leaf) {
    const int size = leaf.vectorSize;
    auto vectorOf = [&](GLenum scalar, GLenum vec2, GLenum vec3, GLenum vec4) -> GLenum {
        switch (size) {
            case 1: return scalar;
            case 2: return vec2;
            case 3: return vec3;
            case 4: return vec4;
            default: return 0;
        }
    };
    static const GLenum kFloatMatrices[3][3] = {
        {GL_FLOAT_MAT2, GL_FLOAT_MAT2x3, GL_FLOAT_MAT2x4},
        {GL_FLOAT_MAT3x2, GL_FLOAT_MAT3, GL_FLOAT_MAT3x4},
        {GL_FLOAT_MAT4x2, GL_FLOAT_MAT4x3, GL_FLOAT_MAT4}};
    static const GLenum kDoubleMatrices[3][3] = {
        {GL_DOUBLE_MAT2, GL_DOUBLE_MAT2x3, GL_DOUBLE_MAT2x4},
        {GL_DOUBLE_MAT3x2, GL_DOUBLE_MAT3, GL_DOUBLE_MAT3x4},
        {GL_DOUBLE_MAT4x2, GL_DOUBLE_MAT4x3, GL_DOUBLE_MAT4}};
    // matNxM: N columns of M rows.
    auto matrixOf = [&](const GLenum (&matrices)[3][3]) -> GLenum {
        const int cols = leaf.matrixCols;
        const int rows = leaf.matrixRows;
        return (cols >= 2 && cols <= 4 && rows >= 2 && rows <= 4) ? matrices[cols - 2][rows - 2] : 0;
    };
    switch (leaf.basicType) {
        case glslang::EbtFloat:
            return leaf.matrixCols > 0 ? matrixOf(kFloatMatrices)
                                       : vectorOf(GL_FLOAT, GL_FLOAT_VEC2, GL_FLOAT_VEC3, GL_FLOAT_VEC4);
        case glslang::EbtDouble:
            return leaf.matrixCols > 0 ? matrixOf(kDoubleMatrices)
                                       : vectorOf(GL_DOUBLE, GL_DOUBLE_VEC2, GL_DOUBLE_VEC3, GL_DOUBLE_VEC4);
        case glslang::EbtInt:
            return vectorOf(GL_INT, GL_INT_VEC2, GL_INT_VEC3, GL_INT_VEC4);
        case glslang::EbtUint:
            return vectorOf(GL_UNSIGNED_INT, GL_UNSIGNED_INT_VEC2, GL_UNSIGNED_INT_VEC3, GL_UNSIGNED_INT_VEC4);
        case glslang::EbtBool:
            return vectorOf(GL_BOOL, GL_BOOL_VEC2, GL_BOOL_VEC3, GL_BOOL_VEC4);
        case glslang::EbtInt64:
            return vectorOf(GL_INT64_ARB, GL_INT64_VEC2_ARB, GL_INT64_VEC3_ARB, GL_INT64_VEC4_ARB);
        case glslang::EbtUint64:
            return vectorOf(GL_UNSIGNED_INT64_ARB, GL_UNSIGNED_INT64_VEC2_ARB, GL_UNSIGNED_INT64_VEC3_ARB,
                            GL_UNSIGNED_INT64_VEC4_ARB);
        default:
            return 0;
    }
}

// The initial values the front end kept for the unit's uniforms
// (TIntermediate::getAppGLUniformInitialValues), with their GL types.
void collectUniformInitialValues(const glslang::TIntermediate& intermediate,
                                 std::vector<UniformInitialValue>& out) {
    out.clear();
    for (const auto& leaf : intermediate.getAppGLUniformInitialValues()) {
        const GLenum type = uniformInitialValueType(leaf);
        if (type == 0) {
            continue;
        }
        UniformInitialValue value;
        value.name = leaf.name;
        value.type = type;
        value.elements = leaf.elements;
        value.bits.assign(leaf.bits.begin(), leaf.bits.end());
        out.push_back(std::move(value));
    }
}

}  // namespace

namespace {

// ARB_shading_language_include path form: "/"-separated tokens; "." and ".."
// are resolved so that "/shader/./include/../pa th" names "/shader/pa th".
std::string canonicalIncludePath(const std::string& raw) {
    std::vector<std::string> tokens;
    std::string token;
    auto flush = [&]() {
        if (token.empty() || token == ".") {
        } else if (token == "..") {
            if (!tokens.empty()) tokens.pop_back();
        } else {
            tokens.push_back(token);
        }
        token.clear();
    };
    for (char c : raw) {
        if (c == '/') flush(); else token.push_back(c);
    }
    flush();
    std::string out;
    for (const auto& t : tokens) { out.push_back('/'); out += t; }
    return out.empty() ? std::string("/") : out;
}

std::string includeDirectoryOf(const std::string& canonicalPath) {
    const std::size_t slash = canonicalPath.rfind('/');
    return slash == std::string::npos || slash == 0 ? std::string() : canonicalPath.substr(0, slash);
}

class AppGLIncluder final : public glslang::TShader::Includer {
public:
    AppGLIncluder(const appgl::ShaderIncludeResolver* resolver,
                  const std::vector<std::string>& searchPaths)
        : resolver_(resolver), searchPaths_(searchPaths) {}

    // <path>: absolute, else each search point in order.
    IncludeResult* includeSystem(const char* headerName, const char*, size_t depth) override {
        return resolve(headerName, std::string(), depth);
    }
    // "path": absolute, else the including string's location first when that
    // string was itself included (the top-level source has none), then the
    // search points in order.
    IncludeResult* includeLocal(const char* headerName, const char* includerName, size_t depth) override {
        const std::string includer = includerName != nullptr ? includerName : "";
        return resolve(headerName, includer.empty() ? std::string() : includeDirectoryOf(includer), depth);
    }
    void releaseInclude(IncludeResult* result) override {
        if (result != nullptr) {
            delete static_cast<std::string*>(result->userData);
            delete result;
        }
    }

private:
    IncludeResult* resolve(const char* headerName, const std::string& firstDirectory, size_t depth) {
        if (resolver_ == nullptr || headerName == nullptr || depth > 64) return nullptr;
        const std::string header(headerName);
        auto tryPath = [&](const std::string& candidate) -> IncludeResult* {
            const std::string canonical = canonicalIncludePath(candidate);
            std::string text;
            if (!resolver_->lookupNamedString(canonical, text)) return nullptr;
            auto* owned = new std::string(std::move(text));
            return new IncludeResult(canonical, owned->data(), owned->size(), owned);
        };
        if (!header.empty() && header[0] == '/') return tryPath(header);
        if (!firstDirectory.empty()) {
            if (IncludeResult* r = tryPath(firstDirectory + "/" + header)) return r;
        }
        for (const auto& searchPath : searchPaths_) {
            if (IncludeResult* r = tryPath(searchPath + "/" + header)) return r;
        }
        return nullptr;
    }

    const appgl::ShaderIncludeResolver* resolver_;
    const std::vector<std::string>& searchPaths_;
};

}  // namespace

void setShaderBuiltInSampleLimits(int maxSamples, int maxImageSamples) {
    publishedMaxSamples.store(maxSamples);
    publishedMaxImageSamples.store(maxImageSamples);
}

void ShaderTranslator::setIncludeEnvironment(const ShaderIncludeResolver* resolver,
                                             std::vector<std::string> searchPaths) {
    includeResolver_ = resolver;
    includeSearchPaths_ = std::move(searchPaths);
}

std::vector<std::uint32_t> ShaderTranslator::compileGLSL(std::string_view source, GLenum stage, int version, std::string* log,
                                                        int sourceVersion,
                                                        std::vector<UniformInitialValue>* initialValues) const {
    ensureGlslangInit();
    if (initialValues != nullptr) {
        initialValues->clear();
    }

    EShLanguage eshStage = glStageToEsh(stage);
    glslang::TShader shader(eshStage);

    const char* sourcePtr = source.data();
    int sourceLen = static_cast<int>(source.size());
    shader.setStringsWithLengths(&sourcePtr, &sourceLen, 1);

    const bool usesShaderStorageBuffers =
        source.find("shader_storage_buffer_object") != std::string_view::npos ||
        source.find(" buffer ") != std::string_view::npos ||
        source.find(") buffer") != std::string_view::npos ||
        source.find("\nbuffer ") != std::string_view::npos;
    const bool redeclaresPerVertexBlock =
        source.find("gl_PerVertex") != std::string_view::npos &&
        source.find('{') != std::string_view::npos;

    // Sprint 9 Phase 3 (CKPT103): glslang's strict version-based gating of
    // ARB_sample_shading + OES_sample_variables built-ins (gl_NumSamples,
    // gl_SampleID, gl_SamplePosition, gl_SampleMaskIn, gl_SampleMask)
    // makes them undeclared at GLSL versions < 450 (core) without an
    // explicit `#extension` directive. CTS sample_variables.* and
    // shader_multisample_interpolation.render.* tests use #version 440
    // without the extension declaration — real GL drivers accept this
    // (the spec-strict behavior is unhelpful in practice). Inject the
    // extension declarations as a preamble so the symbol table populates
    // for these built-ins. Preamble runs after #version directive
    // processing, so version-dependent gating already saw the user's
    // #version pick.
    //
    // R1.0-b item #13: the third directive is split out because it — and
    // only it — reclassifies the token `sample` as a keyword at every
    // version (glslang Scan.cpp `case SAMPLE`). See
    // fragmentPreambleMaySampleQualify above.
    const std::string preamble = appglGlslangPreamble(source, eshStage);
    if (!preamble.empty()) {
        shader.setPreamble(preamble.c_str());
        if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
            std::fprintf(stderr, "[glslang-preamble] stage=%d preamble set: %zu bytes\n",
                static_cast<int>(eshStage), preamble.size());
        }
    }
    appglApplyExtensionSets(shader, source);

    // Target Vulkan SPIR-V with relaxed rules so glslang accepts bare
    // uniforms from OpenGL GLSL. Bare uniforms are wrapped into a single
    // global uniform block (UBO) that SPIRV-Cross maps to a Metal buffer.
    shader.setEnvInput(glslang::EShSourceGlsl, eshStage, glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    // GL_EXT_mesh_shader's task and mesh stages compile to SPIR-V 1.4: the
    // front end requires it for them, and the SPIR-V-to-MSL translator takes
    // such a stage's interface from the 1.4 entry point (from a 1.0 module it
    // gives a task stage an output structure that Metal refuses for an object
    // function). Every other stage stays at SPIR-V 1.0.
    const bool meshPipelineStage =
        eshStage == EShLangTask || eshStage == EShLangMesh;
    shader.setEnvTarget(glslang::EShTargetSpv,
                        meshPipelineStage ? glslang::EShTargetSpv_1_4
                                          : glslang::EShTargetSpv_1_0);
    shader.setEnvInputVulkanRulesRelaxed();
    if (sourceVersion != 0) {
        shader.setSourceVersion(sourceVersion);
    }
    shader.setAutoMapLocations(true);
    shader.setAutoMapBindings(true);
    shader.setGlobalUniformBlockName("_DefaultUniforms");
    shader.setGlobalUniformSet(0);
    shader.setGlobalUniformBinding(0);

    // AppGL built-in-resource overrides: match the CPU-side caps
    // reported by GLCapabilities.mm so CTS limits tests (which
    // compare GLSL gl_Max* constants against glGetIntegerv) pass.
    const TBuiltInResource appglResources = appglBuiltInResources();
    EShMessages messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

    AppGLIncluder includer(includeResolver_, includeSearchPaths_);
    if (!shader.parse(&appglResources, version, false, messages, includer)) {
        if (log != nullptr) {
            *log = shader.getInfoLog();
        }
        if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
            std::fprintf(stderr, "[glslang-parse-fail] stage=%d log=%s\n",
                static_cast<int>(eshStage), shader.getInfoLog());
        }
        return {};
    }

    // The relaxed rules move a uniform into the default uniform block, which
    // holds no value; the front end keeps the folded value of its initializer
    // for the caller. Taken after the parse: a unit whose stage another unit
    // completes at link time (no entry point here) has its values too.
    if (initialValues != nullptr) {
        collectUniformInitialValues(*shader.getIntermediate(), *initialValues);
    }

    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages)) {
        if (log != nullptr) {
            *log = program.getInfoLog();
        }
        if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
            std::fprintf(stderr, "[glslang-link-fail] stage=%d log=%s\n",
                static_cast<int>(eshStage), program.getInfoLog());
        }
        return {};
    }

    std::vector<unsigned int> spirv;
    glslang::SpvOptions spvOptions;
    spvOptions.disableOptimizer = false;
    spvOptions.optimizeSize = true;
    glslang::GlslangToSpv(*program.getIntermediate(eshStage), spirv, &spvOptions);

    if (spirv.empty()) {
        if (log != nullptr) {
            *log = "SPIR-V generation produced empty output.";
        }
        return {};
    }

    if (log != nullptr) {
        *log = "ok";
    }

    return std::vector<std::uint32_t>(spirv.begin(), spirv.end());
}

std::vector<std::uint32_t> ShaderTranslator::compileGLSLStageProgram(
    const std::vector<std::string>& sources, GLenum stage, int version,
    std::string* log, int sourceVersion) const {
    if (sources.empty()) {
        if (log != nullptr) {
            *log = "no GLSL sources supplied";
        }
        return {};
    }

    ensureGlslangInit();

    const EShLanguage eshStage = glStageToEsh(stage);
    std::vector<const char*> sourcePtrs(sources.size());
    std::vector<int> sourceLens(sources.size());
    std::vector<std::string> preambles(sources.size());
    std::vector<std::unique_ptr<glslang::TShader>> shaders;
    shaders.reserve(sources.size());

    auto makePreamble = [&](std::string_view source) {
        return appglGlslangPreamble(source, eshStage);
    };

    for (std::size_t i = 0; i < sources.size(); ++i) {
        sourcePtrs[i] = sources[i].data();
        sourceLens[i] = static_cast<int>(sources[i].size());
        preambles[i] = makePreamble(sources[i]);

        auto shader = std::make_unique<glslang::TShader>(eshStage);
        shader->setStringsWithLengths(&sourcePtrs[i], &sourceLens[i], 1);
        if (!preambles[i].empty()) {
            shader->setPreamble(preambles[i].c_str());
        }
        shader->setEnvInput(glslang::EShSourceGlsl, eshStage,
                            glslang::EShClientVulkan,
                            glslang::EShTargetVulkan_1_0);
        shader->setEnvClient(glslang::EShClientVulkan,
                             glslang::EShTargetVulkan_1_0);
        // GL_EXT_mesh_shader: several task or mesh units of one stage link
        // at SPIR-V 1.4, the version their own compile uses.
        shader->setEnvTarget(glslang::EShTargetSpv,
                             eshStage == EShLangTask || eshStage == EShLangMesh
                                 ? glslang::EShTargetSpv_1_4
                                 : glslang::EShTargetSpv_1_0);
        shader->setEnvInputVulkanRulesRelaxed();
        if (sourceVersion != 0) {
            shader->setSourceVersion(sourceVersion);
        }
        appglApplyExtensionSets(*shader, std::string_view(sourcePtrs[i], static_cast<std::size_t>(sourceLens[i])));
        shader->setAutoMapLocations(true);
        shader->setAutoMapBindings(true);
        shader->setGlobalUniformBlockName("_DefaultUniforms");
        shader->setGlobalUniformSet(0);
        shader->setGlobalUniformBinding(0);
        shaders.push_back(std::move(shader));
    }

    const TBuiltInResource appglResources = appglBuiltInResources();
    const TBuiltInResource* resources = &appglResources;
    const EShMessages messages =
        static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

    glslang::TProgram program;
    AppGLIncluder includer(includeResolver_, includeSearchPaths_);
    for (std::size_t i = 0; i < shaders.size(); ++i) {
        if (!shaders[i]->parse(resources, version, false, messages, includer)) {
            if (log != nullptr) {
                *log = std::string("source ") + std::to_string(i) +
                    " parse: " + shaders[i]->getInfoLog();
            }
            return {};
        }
        program.addShader(shaders[i].get());
    }

    if (!program.link(messages)) {
        if (log != nullptr) {
            *log = std::string("link: ") + program.getInfoLog();
        }
        return {};
    }

    glslang::SpvOptions spvOptions;
    spvOptions.disableOptimizer = false;
    spvOptions.optimizeSize = true;

    std::vector<unsigned int> spirv;
    glslang::GlslangToSpv(*program.getIntermediate(eshStage), spirv,
                          &spvOptions);
    if (spirv.empty()) {
        if (log != nullptr) {
            *log = "GlslangToSpv produced empty output";
        }
        return {};
    }

    if (log != nullptr) {
        *log = "ok";
    }
    return std::vector<std::uint32_t>(spirv.begin(), spirv.end());
}

bool ShaderTranslator::validateGLSLStagePair(
    std::string_view producerSource, GLenum producerStage,
    std::string_view consumerSource, GLenum consumerStage,
    int version, std::string* log, int producerSourceVersion,
    int consumerSourceVersion) const {
    ensureGlslangInit();

    const EShLanguage producerLanguage = glStageToEsh(producerStage);
    const EShLanguage consumerLanguage = glStageToEsh(consumerStage);
    glslang::TShader producerShader(producerLanguage);
    glslang::TShader consumerShader(consumerLanguage);

    // Both shaders are configured exactly as `compileGLSLStagePair`
    // configures its halves, so the front end applies the same dialect,
    // target and default-block settings the per-stage compile saw. The
    // string pointers handed to glslang are dereferenced at parse() time
    // and therefore live in this frame.
    const char* producerSourcePtr = producerSource.data();
    const int producerSourceLen = static_cast<int>(producerSource.size());
    const char* consumerSourcePtr = consumerSource.data();
    const int consumerSourceLen = static_cast<int>(consumerSource.size());

    producerShader.setStringsWithLengths(
        &producerSourcePtr, &producerSourceLen, 1);
    // The same preamble and extension sets the per-stage compile applied,
    // or a source that parsed there fails here. The preamble strings are
    // dereferenced at parse() time and live in this frame.
    const std::string producerPreamble =
        appglGlslangPreamble(producerSource, producerLanguage);
    if (!producerPreamble.empty()) {
        producerShader.setPreamble(producerPreamble.c_str());
    }
    appglApplyExtensionSets(producerShader, producerSource);
    producerShader.setEnvInput(glslang::EShSourceGlsl, producerLanguage,
                               glslang::EShClientVulkan,
                               glslang::EShTargetVulkan_1_0);
    producerShader.setEnvClient(
        glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    producerShader.setEnvTarget(
        glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    producerShader.setEnvInputVulkanRulesRelaxed();
    if (producerSourceVersion != 0) {
        producerShader.setSourceVersion(producerSourceVersion);
    }
    producerShader.setAutoMapLocations(true);
    producerShader.setAutoMapBindings(true);
    producerShader.setGlobalUniformBlockName("_DefaultUniforms");
    producerShader.setGlobalUniformSet(0);
    producerShader.setGlobalUniformBinding(0);
    consumerShader.setStringsWithLengths(
        &consumerSourcePtr, &consumerSourceLen, 1);
    const std::string consumerPreamble =
        appglGlslangPreamble(consumerSource, consumerLanguage);
    if (!consumerPreamble.empty()) {
        consumerShader.setPreamble(consumerPreamble.c_str());
    }
    appglApplyExtensionSets(consumerShader, consumerSource);
    consumerShader.setEnvInput(glslang::EShSourceGlsl, consumerLanguage,
                               glslang::EShClientVulkan,
                               glslang::EShTargetVulkan_1_0);
    consumerShader.setEnvClient(
        glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
    consumerShader.setEnvTarget(
        glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
    consumerShader.setEnvInputVulkanRulesRelaxed();
    if (consumerSourceVersion != 0) {
        consumerShader.setSourceVersion(consumerSourceVersion);
    }
    consumerShader.setAutoMapLocations(true);
    consumerShader.setAutoMapBindings(true);
    consumerShader.setGlobalUniformBlockName("_DefaultUniforms");
    consumerShader.setGlobalUniformSet(0);
    consumerShader.setGlobalUniformBinding(0);
    const TBuiltInResource appglResources = appglBuiltInResources();
    const EShMessages messages =
        static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

    AppGLIncluder includer(includeResolver_, includeSearchPaths_);
    if (!producerShader.parse(&appglResources, version, false, messages,
                              includer)) {
        if (log != nullptr) {
            *log = std::string("producer parse: ") +
                   producerShader.getInfoLog();
        }
        return false;
    }
    if (!consumerShader.parse(&appglResources, version, false, messages,
                              includer)) {
        if (log != nullptr) {
            *log = std::string("consumer parse: ") +
                   consumerShader.getInfoLog();
        }
        return false;
    }

    glslang::TProgram program;
    program.addShader(&producerShader);
    program.addShader(&consumerShader);
    if (!program.link(messages)) {
        if (log != nullptr) {
            *log = std::string("link: ") + program.getInfoLog();
        }
        return false;
    }
    if (log != nullptr) {
        log->clear();
    }
    return true;
}

LinkedStagePairSpirv ShaderTranslator::compileGLSLStagePair(
    std::string_view producerSource, GLenum producerStage,
    std::string_view fragmentSource, int version, std::string* log,
    int producerSourceVersion, int fragmentSourceVersion) const {
    return compileGLSLStagePair(
        std::vector<std::string>{std::string(producerSource)}, producerStage,
        fragmentSource, version, log, producerSourceVersion,
        fragmentSourceVersion);
}

LinkedStagePairSpirv ShaderTranslator::compileGLSLStagePair(
    const std::vector<std::string>& producerSources, GLenum producerStage,
    std::string_view fragmentSource, int version, std::string* log,
    int sourceVersion, int fragmentSourceVersion) const {
    return compileGLSLStagePair(
        producerSources, producerStage,
        std::vector<std::string>{std::string(fragmentSource)}, version, log,
        sourceVersion, fragmentSourceVersion);
}

namespace {

// GLSL 4.60 sections 4.4.1 and 4.4.2: the linker assigns a location to each
// input and output declared without one, beside the ones the shader placed
// ("A program will fail to link if explicit location assignments leave the
// linker unable to find space for other variables without explicit
// assignments"). GL 4.6 section 7.4.1: an output and the next stage's input
// that both lack a location qualifier match by name.
//
// The front end's automatic numbering, run by mapIO, gives the variables
// without a location the values 0, 1, 2, ... of one counter per stage and
// direction, in declaration order, and does not look at the placed ones. An
// unplaced variable could therefore take the location of a placed one, and
// Metal refuses a function with two stage inputs, two stage outputs or two
// vertex attributes at one location, which drops every draw that uses it.
// The helpers below give those variables their locations before mapIO runs;
// mapIO leaves a variable that has a location alone.

// One user input or output of a stage, as the front end lists it.
struct StageInterfaceVariable {
    std::string name;
    long long order = 0;    // symbol id: the order of declaration
    int size = 1;           // locations it takes
    bool located = false;   // a location qualifier on the variable itself
    int location = -1;      // that location
    bool placed = false;    // located, or a block whose members carry one
    std::vector<std::pair<int, int>> spans;  // placed: (first, count)
};

// The user inputs (or outputs) of one stage: not built in, not a block of
// built-ins, not decorated through GL_EXT_spirv_intrinsics.
class StageInterfaceCollector final : public glslang::TIntermTraverser {
public:
    StageInterfaceCollector(glslang::TStorageQualifier storage,
                            EShLanguage stage)
        : glslang::TIntermTraverser(true, false, false, false, true),
          storage_(storage), stage_(stage) {}

    void visitSymbol(glslang::TIntermSymbol* symbol) override {
        const glslang::TType& type = symbol->getType();
        const glslang::TQualifier& qualifier = type.getQualifier();
        if (qualifier.storage != storage_ || type.isBuiltIn() ||
            qualifier.hasSpirvDecorate()) {
            return;
        }
        if (type.isStruct() &&
            (type.getStruct()->empty() ||
             (*type.getStruct())[0].type->isBuiltIn())) {
            return;
        }
        const std::string name(symbol->getName().c_str());
        if (name.compare(0, 3, "gl_") == 0) {
            return;
        }
        const auto known = index_.find(name);
        if (known != index_.end()) {
            StageInterfaceVariable& seen = variables[known->second];
            seen.order = std::min(seen.order, symbol->getId());
            return;
        }
        StageInterfaceVariable variable;
        variable.name = name;
        variable.order = symbol->getId();
        // GL_EXT_mesh_shader: a mesh shader's outputs are arrays of one entry
        // per vertex or per primitive, and each takes the locations of one
        // entry.
        if (stage_ == EShLangMesh && qualifier.isArrayedIo(stage_) &&
            type.isArray()) {
            const glslang::TType entry(type, 0);
            variable.size = std::max(
                1, glslang::TIntermediate::computeTypeLocationSize(entry, stage_));
        } else {
            variable.size = std::max(
                1, glslang::TIntermediate::computeTypeLocationSize(type, stage_));
        }
        variable.located = qualifier.hasLocation();
        variable.placed = variable.located;
        if (variable.located) {
            variable.location = static_cast<int>(qualifier.layoutLocation);
        }
        if (type.getBasicType() == glslang::EbtBlock && !type.isArray()) {
            // A block's members take consecutive locations from the
            // block's own location; a member with a location of its own
            // starts a new run (GLSL 4.60 section 4.4.1). A block without
            // a location whose members carry one is placed as well.
            int next = variable.location;
            for (const glslang::TTypeLoc& member : *type.getStruct()) {
                const glslang::TQualifier& memberQualifier =
                    member.type->getQualifier();
                if (memberQualifier.hasLocation()) {
                    next = static_cast<int>(memberQualifier.layoutLocation);
                    variable.placed = true;
                }
                const int memberSize = std::max(
                    1, glslang::TIntermediate::computeTypeLocationSize(
                           *member.type, stage_));
                if (next >= 0) {
                    variable.spans.emplace_back(next, memberSize);
                    next += memberSize;
                }
            }
        } else if (variable.located) {
            variable.spans.emplace_back(variable.location, variable.size);
        }
        index_.emplace(name, variables.size());
        variables.push_back(std::move(variable));
    }

    std::vector<StageInterfaceVariable> variables;

private:
    glslang::TStorageQualifier storage_;
    EShLanguage stage_;
    std::unordered_map<std::string, std::size_t> index_;
};

// Writes the table's location into every node of each listed variable of
// one storage class. A node that already has a location is left.
class StageInterfaceLocationWriter final : public glslang::TIntermTraverser {
public:
    StageInterfaceLocationWriter(
        glslang::TStorageQualifier storage,
        const std::unordered_map<std::string, int>& locations)
        : glslang::TIntermTraverser(true, false, false, false, true),
          storage_(storage), locations_(locations) {}

    void visitSymbol(glslang::TIntermSymbol* symbol) override {
        glslang::TQualifier& qualifier =
            symbol->getWritableType().getQualifier();
        if (qualifier.storage != storage_ || qualifier.hasLocation()) {
            return;
        }
        const auto found =
            locations_.find(std::string(symbol->getName().c_str()));
        if (found != locations_.end()) {
            qualifier.layoutLocation =
                static_cast<unsigned int>(found->second);
        }
    }

private:
    glslang::TStorageQualifier storage_;
    const std::unordered_map<std::string, int>& locations_;
};

// The lowest first location at or above `from` whose `count` locations are
// all free in `taken`.
int firstFreeLocations(const std::set<int>& taken, int from, int count) {
    int first = std::max(0, from);
    for (;;) {
        int clear = 0;
        while (clear < count && taken.count(first + clear) == 0) {
            ++clear;
        }
        if (clear == count) {
            return first;
        }
        first += clear + 1;
    }
}

void takeLocations(std::set<int>& taken, int first, int count) {
    for (int k = 0; k < count; ++k) {
        taken.insert(first + k);
    }
}

bool locationsFitQualifier(const std::unordered_map<std::string, int>& locations,
                           const std::vector<StageInterfaceVariable>& variables) {
    for (const StageInterfaceVariable& variable : variables) {
        const auto found = locations.find(variable.name);
        if (found != locations.end() &&
            (found->second < 0 ||
             found->second + variable.size >
                 static_cast<int>(glslang::TQualifier::layoutLocationEnd))) {
            return false;
        }
    }
    return true;
}

// One interface of the program: the outputs of the stage that feeds the
// fragment stage, and the fragment inputs. The front end numbers every
// variable without a location qualifier from a counter per side, in
// declaration order; after mapIO a fragment input takes the location of
// the output of its name (the re-pinning below).
//
// Here, in declaration order, an output without a location takes its
// counter value moved up past every location a placed output occupies or
// one already given out; when a fragment input without a location has its
// name, the location must be free among the fragment inputs as well, and
// the input takes it. A fragment input of another name takes its counter
// value moved up the same way among the fragment inputs. A block whose
// members carry the locations keeps its counter value, which its members
// override. A fragment input named like a located output takes that
// output's location, as the re-pinning gives it.
//
// When every location equals the one the front end and the re-pinning give,
// nothing is written, so a program without such an overlap translates
// exactly as before.
void assignUnplacedStageInterfaceLocations(glslang::TIntermediate* producer,
                                           EShLanguage producerStage,
                                           glslang::TIntermediate* fragment) {
    if (producer == nullptr || fragment == nullptr ||
        producer->getTreeRoot() == nullptr ||
        fragment->getTreeRoot() == nullptr) {
        return;
    }
    StageInterfaceCollector outputs(glslang::EvqVaryingOut, producerStage);
    StageInterfaceCollector inputs(glslang::EvqVaryingIn, EShLangFragment);
    producer->getTreeRoot()->traverse(&outputs);
    fragment->getTreeRoot()->traverse(&inputs);
    const auto byOrder = [](const StageInterfaceVariable& a,
                            const StageInterfaceVariable& b) {
        return a.order < b.order;
    };
    std::sort(outputs.variables.begin(), outputs.variables.end(), byOrder);
    std::sort(inputs.variables.begin(), inputs.variables.end(), byOrder);

    std::set<int> outputTaken;
    std::set<int> inputTaken;
    std::unordered_map<std::string, const StageInterfaceVariable*> outputByName;
    std::unordered_map<std::string, const StageInterfaceVariable*>
        unplacedInputByName;
    for (const StageInterfaceVariable& output : outputs.variables) {
        outputByName.emplace(output.name, &output);
        for (const auto& span : output.spans) {
            takeLocations(outputTaken, span.first, span.second);
        }
    }
    for (const StageInterfaceVariable& input : inputs.variables) {
        if (!input.placed) {
            unplacedInputByName.emplace(input.name, &input);
        }
        for (const auto& span : input.spans) {
            takeLocations(inputTaken, span.first, span.second);
        }
    }

    std::unordered_map<std::string, int> outputLocations;
    std::unordered_map<std::string, int> inputLocations;
    std::unordered_map<std::string, int> frontEndOutputLocations;
    bool differs = false;
    int counter = 0;
    int next = 0;
    for (const StageInterfaceVariable& output : outputs.variables) {
        if (output.located) {
            continue;
        }
        const int frontEnd = counter;
        counter += output.size;
        frontEndOutputLocations.emplace(output.name, frontEnd);
        if (output.placed) {
            outputLocations.emplace(output.name, frontEnd);
            continue;
        }
        const auto twin = unplacedInputByName.find(output.name);
        int first = std::max(frontEnd, next);
        for (;;) {
            first = firstFreeLocations(outputTaken, first, output.size);
            if (twin == unplacedInputByName.end()) {
                break;
            }
            const int inputFirst =
                firstFreeLocations(inputTaken, first, twin->second->size);
            if (inputFirst == first) {
                break;
            }
            first = inputFirst;
        }
        takeLocations(outputTaken, first, output.size);
        outputLocations.emplace(output.name, first);
        if (twin != unplacedInputByName.end()) {
            takeLocations(inputTaken, first, twin->second->size);
            inputLocations.emplace(output.name, first);
        }
        differs = differs || first != frontEnd;
        next = first + output.size;
    }
    counter = 0;
    next = 0;
    for (const StageInterfaceVariable& input : inputs.variables) {
        if (input.located) {
            continue;
        }
        const int frontEnd = counter;
        counter += input.size;
        const auto output = outputByName.find(input.name);
        if (output != outputByName.end()) {
            const StageInterfaceVariable& source = *output->second;
            const auto given = outputLocations.find(input.name);
            const auto frontEndGiven = frontEndOutputLocations.find(input.name);
            if (!input.placed && !source.placed &&
                given != outputLocations.end() &&
                frontEndGiven != frontEndOutputLocations.end()) {
                // Took its output's location above; the front end gave it
                // the output's counter value.
                differs = differs || given->second != frontEndGiven->second;
                continue;
            }
            if (!source.located &&
                frontEndGiven == frontEndOutputLocations.end()) {
                return;
            }
            const int sourceLocation = source.located
                ? source.location
                : frontEndGiven->second;
            if (!input.placed) {
                takeLocations(inputTaken, sourceLocation, input.size);
            }
            inputLocations.emplace(input.name, sourceLocation);
            continue;
        }
        if (input.placed) {
            inputLocations.emplace(input.name, frontEnd);
            continue;
        }
        const int first = firstFreeLocations(
            inputTaken, std::max(frontEnd, next), input.size);
        takeLocations(inputTaken, first, input.size);
        inputLocations.emplace(input.name, first);
        differs = differs || first != frontEnd;
        next = first + input.size;
    }
    if (!differs ||
        !locationsFitQualifier(outputLocations, outputs.variables) ||
        !locationsFitQualifier(inputLocations, inputs.variables)) {
        return;
    }
    StageInterfaceLocationWriter outputWriter(glslang::EvqVaryingOut,
                                              outputLocations);
    StageInterfaceLocationWriter inputWriter(glslang::EvqVaryingIn,
                                             inputLocations);
    producer->getTreeRoot()->traverse(&outputWriter);
    fragment->getTreeRoot()->traverse(&inputWriter);
}

}  // namespace

namespace {

// The inputs of a vertex stage, the generic vertex attributes. GL 4.6
// section 11.1.1 binds an attribute without a location automatically, and
// the program's attribute table decides which generic attribute feeds each
// input (the vertex fetch looks the input up by name), so only the attribute
// numbers inside the translated vertex function are chosen here. In
// declaration order, an input without a location takes the front end's
// counter value, moved up past the locations the placed inputs take.
// Nothing is written when every number equals the front end's.
void assignUnplacedVertexInputLocations(glslang::TIntermediate* vertex) {
    if (vertex == nullptr || vertex->getTreeRoot() == nullptr) {
        return;
    }
    StageInterfaceCollector inputs(glslang::EvqVaryingIn, EShLangVertex);
    vertex->getTreeRoot()->traverse(&inputs);
    std::sort(inputs.variables.begin(), inputs.variables.end(),
              [](const StageInterfaceVariable& a,
                 const StageInterfaceVariable& b) {
                  return a.order < b.order;
              });
    std::set<int> taken;
    for (const StageInterfaceVariable& input : inputs.variables) {
        for (const auto& span : input.spans) {
            takeLocations(taken, span.first, span.second);
        }
    }
    std::unordered_map<std::string, int> locations;
    bool differs = false;
    int counter = 0;
    int next = 0;
    for (const StageInterfaceVariable& input : inputs.variables) {
        if (input.located) {
            continue;
        }
        const int frontEnd = counter;
        counter += input.size;
        const int first = firstFreeLocations(
            taken, std::max(frontEnd, next), input.size);
        takeLocations(taken, first, input.size);
        locations.emplace(input.name, first);
        differs = differs || first != frontEnd;
        next = first + input.size;
    }
    if (!differs || !locationsFitQualifier(locations, inputs.variables)) {
        return;
    }
    StageInterfaceLocationWriter writer(glslang::EvqVaryingIn, locations);
    vertex->getTreeRoot()->traverse(&writer);
}

// The names of the user inputs (or outputs) of one stage that carry a location
// qualifier on every node that names them: the variables the source placed,
// read before the link numbers the others. The cross-stage check of the link
// gives an unplaced output the location of the input of its name on its linker
// node only; such an output is not counted.
class PlacedInterfaceNameCollector final : public glslang::TIntermTraverser {
public:
    explicit PlacedInterfaceNameCollector(glslang::TStorageQualifier storage)
        : glslang::TIntermTraverser(true, false, false, false, true),
          storage_(storage) {}

    void visitSymbol(glslang::TIntermSymbol* symbol) override {
        const glslang::TQualifier& qualifier = symbol->getType().getQualifier();
        if (qualifier.storage != storage_) {
            return;
        }
        const std::string name(symbol->getName().c_str());
        auto found = placed_.find(name);
        if (found == placed_.end()) {
            placed_.emplace(name, qualifier.hasLocation());
        } else if (!qualifier.hasLocation()) {
            found->second = false;
        }
    }

    std::unordered_set<std::string> names() const {
        std::unordered_set<std::string> result;
        for (const auto& entry : placed_) {
            if (entry.second) {
                result.insert(entry.first);
            }
        }
        return result;
    }

private:
    glslang::TStorageQualifier storage_;
    std::unordered_map<std::string, bool> placed_;
};

// GL 4.6 section 7.4.1: an output and the next stage's input that both carry
// a location qualifier match by location, whatever their names. The names a
// producer places on an output and the fragment stage places on an input,
// both: those inputs keep their own locations through the re-pinning below.
std::unordered_set<std::string> namesPlacedByBothStages(
    glslang::TIntermediate* producer, glslang::TIntermediate* fragment) {
    std::unordered_set<std::string> both;
    if (producer == nullptr || fragment == nullptr ||
        producer->getTreeRoot() == nullptr ||
        fragment->getTreeRoot() == nullptr) {
        return both;
    }
    PlacedInterfaceNameCollector outputs(glslang::EvqVaryingOut);
    PlacedInterfaceNameCollector inputs(glslang::EvqVaryingIn);
    producer->getTreeRoot()->traverse(&outputs);
    fragment->getTreeRoot()->traverse(&inputs);
    const std::unordered_set<std::string> placedOutputs = outputs.names();
    for (const std::string& name : inputs.names()) {
        if (placedOutputs.count(name) != 0) {
            both.insert(name);
        }
    }
    return both;
}

}  // namespace

LinkedStagePairSpirv ShaderTranslator::compileGLSLStagePair(
    const std::vector<std::string>& producerSources, GLenum producerStage,
    const std::vector<std::string>& fragmentSources, int version,
    std::string* log, int sourceVersion, int fragmentSourceVersion) const {
    LinkedStagePairSpirv result;
    if (producerSources.empty()) {
        if (log != nullptr) {
            *log = "no producer sources supplied";
        }
        return result;
    }
    if (fragmentSources.empty()) {
        if (log != nullptr) {
            *log = "no fragment sources supplied";
        }
        return result;
    }
    ensureGlslangInit();

    const EShLanguage producerLanguage = glStageToEsh(producerStage);
    // GL_EXT_mesh_shader: the mesh shader is the last stage before the
    // fragment stage of a mesh pipeline and pairs with it the same way.
    if (producerLanguage != EShLangVertex &&
        producerLanguage != EShLangTessEvaluation &&
        producerLanguage != EShLangGeometry &&
        producerLanguage != EShLangMesh) {
        if (log != nullptr) {
            *log = "producer stage must be vertex, tess-evaluation, or geometry";
        }
        return result;
    }
    std::vector<std::unique_ptr<glslang::TShader>> producerShaders;
    producerShaders.reserve(producerSources.size());
    std::vector<std::unique_ptr<glslang::TShader>> fragmentShaders;
    fragmentShaders.reserve(fragmentSources.size());

    // Configure both shaders identically to the per-stage `compileGLSL`
    // path so glslang sees the same dialect / target / global-uniform
    // settings for both halves of the program. The only thing different
    // about this path is that both shaders are eventually attached to the
    // SAME `glslang::TProgram` so the cross-stage interface matcher can
    // see vertex outputs and fragment inputs together.
    //
    // Critical: glslang::TShader::setStringsWithLengths stores the
    // POINTERS we pass in (not the strings) and dereferences them at
    // parse() time. The `sourcePtr` / `sourceLen` locals must therefore
    // outlive the parse() call below — keeping them in this function's
    // stack frame rather than a nested helper lambda is required. (An
    // earlier draft used a configureShader lambda; glslang then read
    // dangling stack memory after the lambda returned, yielding parse
    // errors like `'Ä' : unexpected token` and link errors like
    // `Missing entry point`.)
    std::vector<const char*> producerSourcePtrs(producerSources.size());
    std::vector<int> producerSourceLens(producerSources.size());
    // The same preamble and extension sets the per-stage compile applied,
    // or a source that parsed there fails here. The preamble strings are
    // dereferenced at parse() time and live in this frame.
    std::vector<std::string> producerPreambles(producerSources.size());
    std::vector<const char*> fsSourcePtrs(fragmentSources.size());
    std::vector<int> fsSourceLens(fragmentSources.size());
    std::vector<std::string> fsPreambles(fragmentSources.size());
    for (std::size_t unit = 0; unit < fragmentSources.size(); ++unit) {
        fsSourcePtrs[unit] = fragmentSources[unit].data();
        fsSourceLens[unit] = static_cast<int>(fragmentSources[unit].size());
        fsPreambles[unit] =
            appglGlslangPreamble(fragmentSources[unit], EShLangFragment);
    }

    for (std::size_t unit = 0; unit < producerSources.size(); ++unit) {
        producerSourcePtrs[unit] = producerSources[unit].data();
        producerSourceLens[unit] = static_cast<int>(producerSources[unit].size());
        producerPreambles[unit] =
            appglGlslangPreamble(producerSources[unit], producerLanguage);
        auto producerShader = std::make_unique<glslang::TShader>(producerLanguage);
        producerShader->setStringsWithLengths(
            &producerSourcePtrs[unit], &producerSourceLens[unit], 1);
        if (!producerPreambles[unit].empty()) {
            producerShader->setPreamble(producerPreambles[unit].c_str());
        }
        appglApplyExtensionSets(*producerShader, producerSources[unit]);
        producerShader->setEnvInput(glslang::EShSourceGlsl, producerLanguage,
                             glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
        producerShader->setEnvClient(
            glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
        // GL_EXT_mesh_shader: a mesh shader compiles to SPIR-V 1.4 here as in
        // its own compile (the front end requires that version for the
        // stage); the fragment shader of the pair stays at SPIR-V 1.0.
        producerShader->setEnvTarget(
            glslang::EShTargetSpv, producerLanguage == EShLangMesh
                                       ? glslang::EShTargetSpv_1_4
                                       : glslang::EShTargetSpv_1_0);
        producerShader->setEnvInputVulkanRulesRelaxed();
        if (sourceVersion != 0) {
            producerShader->setSourceVersion(sourceVersion);
        }
        producerShader->setAutoMapLocations(true);
        producerShader->setAutoMapBindings(true);
        producerShader->setGlobalUniformBlockName("_DefaultUniforms");
        producerShader->setGlobalUniformSet(0);
        producerShader->setGlobalUniformBinding(0);
        producerShaders.push_back(std::move(producerShader));
    }
    for (std::size_t unit = 0; unit < fragmentSources.size(); ++unit) {
        auto fsShader = std::make_unique<glslang::TShader>(EShLangFragment);
        fsShader->setStringsWithLengths(
            &fsSourcePtrs[unit], &fsSourceLens[unit], 1);
        if (!fsPreambles[unit].empty()) {
            fsShader->setPreamble(fsPreambles[unit].c_str());
        }
        appglApplyExtensionSets(*fsShader, fragmentSources[unit]);
        fsShader->setEnvInput(glslang::EShSourceGlsl, EShLangFragment,
                              glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
        fsShader->setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_0);
        fsShader->setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);
        fsShader->setEnvInputVulkanRulesRelaxed();
        if (fragmentSourceVersion != 0) {
            fsShader->setSourceVersion(fragmentSourceVersion);
        }
        fsShader->setAutoMapLocations(true);
        fsShader->setAutoMapBindings(true);
        fsShader->setGlobalUniformBlockName("_DefaultUniforms");
        fsShader->setGlobalUniformSet(0);
        fsShader->setGlobalUniformBinding(0);
        fragmentShaders.push_back(std::move(fsShader));
    }
    // AppGL built-in-resource overrides: match the CPU-side caps
    // reported by GLCapabilities.mm so CTS limits tests (which
    // compare GLSL gl_Max* constants against glGetIntegerv) pass.
    const TBuiltInResource appglResources = appglBuiltInResources();
    const TBuiltInResource* resources = &appglResources;
    EShMessages messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

    AppGLIncluder includer(includeResolver_, includeSearchPaths_);
    for (std::size_t unit = 0; unit < producerShaders.size(); ++unit) {
        if (!producerShaders[unit]->parse(resources, version, false, messages,
                                          includer)) {
            if (log != nullptr) {
                *log = std::string("producer parse (unit ") +
                       std::to_string(unit) + "): " +
                       producerShaders[unit]->getInfoLog();
            }
            return result;
        }
    }
    for (std::size_t unit = 0; unit < fragmentShaders.size(); ++unit) {
        if (!fragmentShaders[unit]->parse(resources, version, false, messages,
                                          includer)) {
            if (log != nullptr) {
                *log = (fragmentShaders.size() == 1
                            ? std::string("fragment parse: ")
                            : std::string("fragment parse (unit ") +
                                  std::to_string(unit) + "): ") +
                       fragmentShaders[unit]->getInfoLog();
            }
            return result;
        }
    }

    glslang::TProgram program;
    for (auto& producerShader : producerShaders) {
        program.addShader(producerShader.get());
    }
    for (auto& fragmentShader : fragmentShaders) {
        program.addShader(fragmentShader.get());
    }

    if (!program.link(messages)) {
        const std::string linkLog = std::string("link: ") + program.getInfoLog();
        if (log != nullptr) {
            *log = linkLog;
        }
        result.linkLog = linkLog;  // CKPT79: propagate so caller can decide fail-vs-fallback
        return result;
    }

    // An output and a fragment input of one name that the sources both place
    // match by location, not by name (GL 4.6 section 7.4.1): taken now, while
    // only the placed variables carry a location, and left alone by the
    // re-pinning below.
    const std::unordered_set<std::string> placedByBothStages =
        namesPlacedByBothStages(program.getIntermediate(producerLanguage),
                                program.getIntermediate(EShLangFragment));

    // The vertex inputs declared without a location take theirs first too,
    // so that none of them shares an attribute number with a placed one.
    if (producerLanguage == EShLangVertex) {
        assignUnplacedVertexInputLocations(
            program.getIntermediate(EShLangVertex));
    }
    // The producing stage's outputs and the fragment inputs declared
    // without a location take theirs first, so that none of them shares a
    // location with a placed variable of its interface. The cross-stage IO
    // mapping then numbers the inputs and outputs that still have none,
    // each stage on its own, and assigns the resource bindings.
    assignUnplacedStageInterfaceLocations(
        program.getIntermediate(producerLanguage), producerLanguage,
        program.getIntermediate(EShLangFragment));

    // Without this pass, varyings in the SPIR-V come out either
    // unlocated or with per-stage-independent locations, and SPIRV-Cross
    // emits the mangled `m_NN_<name>` member form without `[[user(locN)]]`
    // attributes — which Metal rejects at `MTLRenderPipelineState`
    // creation time with a varying-mismatch error.
    if (!program.mapIO()) {
        const std::string mapIOLog = std::string("mapIO: ") + program.getInfoLog();
        if (log != nullptr) {
            *log = mapIOLog;
        }
        result.linkLog = mapIOLog;  // CKPT79: propagate (mapIO failures are typically recoverable via per-stage fallback, but caller decides)
        return result;
    }

    // glslang's default resolver can assign different locations to same-name
    // producer outputs and fragment inputs when one side declares additional
    // outputs. Re-pin each matched fragment input to its producer output after
    // mapIO. This stage-pair helper is specifically an interface oracle for
    // the actual final producer, so name identity is authoritative here.
    glslang::TIntermediate* producerIntermediate =
        program.getIntermediate(producerLanguage);
    glslang::TIntermediate* fragmentIntermediate =
        program.getIntermediate(EShLangFragment);
    if (producerIntermediate != nullptr && fragmentIntermediate != nullptr) {
        class OutputLocationCollector final : public glslang::TIntermTraverser {
        public:
            OutputLocationCollector()
                : glslang::TIntermTraverser(
                      true, false, false, false, true) {}
            std::unordered_map<std::string, int> locations;

            void visitSymbol(glslang::TIntermSymbol* symbol) override {
                const glslang::TType& type = symbol->getType();
                const glslang::TQualifier& qualifier = type.getQualifier();
                if (qualifier.storage == glslang::EvqVaryingOut &&
                    qualifier.hasLocation()) {
                    locations[std::string(symbol->getName().c_str())] =
                        qualifier.layoutLocation;
                }
            }
        } outputs;
        class FragmentInputRepinner final : public glslang::TIntermTraverser {
        public:
            FragmentInputRepinner(
                const std::unordered_map<std::string, int>& producerLocations,
                const std::unordered_set<std::string>& placedByBothStages)
                : glslang::TIntermTraverser(
                      true, false, false, false, true),
                  producerLocations_(producerLocations),
                  placedByBothStages_(placedByBothStages) {}

            void visitSymbol(glslang::TIntermSymbol* symbol) override {
                glslang::TType& type = symbol->getWritableType();
                glslang::TQualifier& qualifier = type.getQualifier();
                if (qualifier.storage != glslang::EvqVaryingIn) {
                    return;
                }
                const std::string name(symbol->getName().c_str());
                // Placed by both stages: matched by location, not by name.
                if (placedByBothStages_.count(name) != 0) {
                    return;
                }
                const auto it = producerLocations_.find(name);
                if (it != producerLocations_.end()) {
                    qualifier.layoutLocation = it->second;
                }
            }

        private:
            const std::unordered_map<std::string, int>& producerLocations_;
            const std::unordered_set<std::string>& placedByBothStages_;
        } repinner(outputs.locations, placedByBothStages);
        producerIntermediate->getTreeRoot()->traverse(&outputs);
        fragmentIntermediate->getTreeRoot()->traverse(&repinner);
    }

    glslang::SpvOptions spvOptions;
    spvOptions.disableOptimizer = false;
    spvOptions.optimizeSize = true;

    std::vector<unsigned int> producerSpirv;
    std::vector<unsigned int> fsSpirv;
    glslang::GlslangToSpv(*program.getIntermediate(producerLanguage),
                          producerSpirv, &spvOptions);
    glslang::GlslangToSpv(*program.getIntermediate(EShLangFragment), fsSpirv, &spvOptions);

    if (producerSpirv.empty() || fsSpirv.empty()) {
        if (log != nullptr) {
            *log = "GlslangToSpv produced empty output for at least one stage";
        }
        return result;
    }

    result.producerSpirv.assign(producerSpirv.begin(), producerSpirv.end());
    result.fragmentSpirv.assign(fsSpirv.begin(), fsSpirv.end());
    result.linkSucceeded = true;
    if (log != nullptr) {
        *log = "ok";
    }
    return result;
}

LinkedProgramSpirv ShaderTranslator::compileGLSLProgram(
    std::string_view vertexSource, std::string_view fragmentSource,
    int version, std::string* log, int vertexSourceVersion,
    int fragmentSourceVersion) const {
    const LinkedStagePairSpirv pair = compileGLSLStagePair(
        vertexSource, GL_VERTEX_SHADER, fragmentSource, version, log,
        vertexSourceVersion, fragmentSourceVersion);
    LinkedProgramSpirv result;
    result.vertexSpirv = pair.producerSpirv;
    result.fragmentSpirv = pair.fragmentSpirv;
    result.linkSucceeded = pair.linkSucceeded;
    result.linkLog = pair.linkLog;
    return result;
}

// Elements of a resource declared as an array (of arrays): the product of
// every dimension, each read as its literal length or, for a dimension
// sized by a specialization constant, as that constant's value. The SPIR-V
// type stores such a dimension as the constant's id, and counting the id
// as a length shifted every later slot.
static std::uint32_t appglResourceArrayElementCount(
    const spirv_cross::Compiler& compiler, const spirv_cross::SPIRType& type) {
    std::uint32_t count = 1u;
    for (std::size_t i = 0; i < type.array.size(); ++i) {
        std::uint32_t dim = type.array[i];
        if (i < type.array_size_literal.size() && !type.array_size_literal[i]) {
            dim = compiler.evaluate_constant_u32(dim);
        }
        count *= dim > 0 ? dim : 1u;
    }
    return count;
}

// The bytes a type occupies in a block laid out by explicit Offset,
// ArrayStride and MatrixStride decorations, up to the last byte it uses: an
// array ends at its last element (stride x (length - 1) plus that element's
// own extent), a matrix at its last column (row when row-major), a struct at
// the furthest end of its members. A stride wider than its element leaves no
// trailing stride after the last one.
static std::size_t explicitLayoutExtent(const spirv_cross::Compiler& compiler,
                                        std::uint32_t typeId, bool rowMajor,
                                        std::uint32_t matrixStride) {
    const auto& type = compiler.get_type(typeId);
    if (!type.array.empty()) {
        std::uint32_t length = type.array.back();
        if (!type.array_size_literal.back()) {
            length = compiler.evaluate_constant_u32(length);
        }
        const std::size_t element = explicitLayoutExtent(
            compiler, type.parent_type, rowMajor, matrixStride);
        const std::uint32_t stride =
            compiler.get_decoration(typeId, spv::DecorationArrayStride);
        return length > 1
            ? static_cast<std::size_t>(stride) * (length - 1) + element
            : element;
    }
    if (type.basetype == spirv_cross::SPIRType::Struct) {
        std::size_t end = 0;
        for (std::uint32_t i = 0; i < type.member_types.size(); ++i) {
            const bool memberRowMajor = compiler.has_member_decoration(
                type.self, i, spv::DecorationRowMajor);
            const std::uint32_t memberMatrixStride =
                compiler.has_member_decoration(type.self, i, spv::DecorationMatrixStride)
                    ? compiler.get_member_decoration(type.self, i, spv::DecorationMatrixStride)
                    : 0u;
            end = std::max(end,
                static_cast<std::size_t>(compiler.type_struct_member_offset(type, i)) +
                    explicitLayoutExtent(compiler, type.member_types[i],
                                         memberRowMajor, memberMatrixStride));
        }
        return end;
    }
    const std::size_t component = type.width / 8;
    if (type.columns > 1 && matrixStride > 0) {
        const std::uint32_t vectors = rowMajor ? type.vecsize : type.columns;
        const std::uint32_t perVector = rowMajor ? type.columns : type.vecsize;
        return static_cast<std::size_t>(matrixStride) * (vectors - 1) +
               component * perVector;
    }
    return component * type.vecsize * type.columns;
}

// Whether a module decorates a variable BuiltIn ViewportMaskNV, the form of
// GL_NV_viewport_array2's gl_ViewportMask[] in the vertex, tessellation
// evaluation and geometry stages.
static bool spirvDecoratesViewportMaskVariable(const std::uint32_t* spirv,
                                               std::size_t wordCount)
{
    if (spirv == nullptr || wordCount < 5) {
        return false;
    }
    for (std::size_t pc = 5; pc < wordCount;) {
        const std::uint32_t inst = spirv[pc];
        const std::uint32_t opcode = inst & 0xFFFFu;
        const std::uint32_t count = inst >> 16;
        if (count == 0 || pc + count > wordCount) {
            break;
        }
        if (opcode == spv::OpDecorate && count >= 4 &&
            spirv[pc + 2] == spv::DecorationBuiltIn &&
            spirv[pc + 3] == spv::BuiltInViewportMaskNV) {
            return true;
        }
        pc += count;
    }
    return false;
}

// GL_NV_viewport_array2 gives the vertex, tessellation evaluation and geometry
// stages the output gl_ViewportMask[] (BuiltIn ViewportMaskNV). Metal has no
// output for it, and the backend writes the variable under a name it never
// declares, so the function did not compile. The variable becomes the local
// kViewportMaskLocalName of the entry function instead: it loses its BuiltIn
// decoration and takes a location past every location of the stage's
// interface, and that location is masked. True when the module writes such a
// variable.
static bool keepViewportMaskInLocal(spirv_cross::CompilerMSL& compiler)
{
    std::uint32_t maskVariable = 0;
    std::uint32_t lastLocation = 0;
    for (const auto id : compiler.get_active_interface_variables()) {
        if (compiler.get_storage_class(id) == spv::StorageClassOutput &&
            compiler.has_decoration(id, spv::DecorationBuiltIn) &&
            compiler.get_decoration(id, spv::DecorationBuiltIn) ==
                spv::BuiltInViewportMaskNV) {
            maskVariable = id;
        }
        if (compiler.has_decoration(id, spv::DecorationLocation)) {
            lastLocation = std::max(
                lastLocation, compiler.get_decoration(id, spv::DecorationLocation));
        }
        const auto& type = compiler.get_type_from_variable(id);
        for (std::uint32_t member = 0; member < type.member_types.size(); ++member) {
            if (compiler.has_member_decoration(type.self, member,
                                               spv::DecorationLocation)) {
                lastLocation = std::max(
                    lastLocation, compiler.get_member_decoration(
                                      type.self, member, spv::DecorationLocation));
            }
        }
    }
    if (maskVariable == 0) {
        return false;
    }
    const std::uint32_t location = lastLocation + 64u;
    compiler.unset_decoration(maskVariable, spv::DecorationBuiltIn);
    compiler.set_decoration(maskVariable, spv::DecorationLocation, location);
    compiler.set_name(maskVariable, kViewportMaskLocalName);
    compiler.mask_stage_output_by_location(location, 0);
    return true;
}

// GL_NV_viewport_array2 (OpenGL 4.3 compatibility section 13.6.1 as the
// extension edits it): a primitive whose last vertex processing stage writes
// gl_ViewportMask[] is emitted to every viewport whose bit is set, transformed
// by that viewport's state; the fragment shader reads that viewport's index as
// gl_ViewportIndex, and a gl_Layer redeclared viewport_relative is increased
// by it. A Metal vertex function sends a primitive to the one viewport its
// [[viewport_array_index]] output names, taken from one vertex of the
// primitive, so a draw of a program whose vertex shader is that stage is drawn
// once for each viewport, with the viewport of the copy in
// kViewportBroadcastCopyParameter, and every other viewport of the copy given
// a scissor rectangle with no area. This writes that program's vertex
// function: as it begins, the vertex names the copy's viewport, so what runs
// before its clip-space epilogue sees the viewport the vertex is drawn
// through; before each return it names another viewport when the mask (the
// local kViewportMaskLocalName) does not have the copy's bit, so that a
// primitive whose viewport comes from that vertex draws nothing in the copy,
// and a viewport_relative gl_Layer is increased by the copy's viewport. Bits
// at or past the sixteenth leave a primitive's copies undefined; no copy
// reads them. False, with *declined naming what was not found and `msl`
// unchanged, when the text is not in the form this reads.
bool vertexMslWithViewportBroadcast(std::string& msl,
                                    bool relativeLayer,
                                    const char** declined)
{
    *declined = nullptr;
    static constexpr char kEntry[] = "vertex main0_out main0(";
    const std::size_t entry = msl.find(kEntry);
    if (entry == std::string::npos ||
        msl.find(kEntry, entry + 1) != std::string::npos) {
        *declined = "entry-function";
        return false;
    }
    std::size_t parametersEnd = std::string::npos;
    int depth = 0;
    for (std::size_t i = entry + sizeof(kEntry) - 2; i < msl.size(); ++i) {
        if (msl[i] == '(') {
            ++depth;
        } else if (msl[i] == ')' && --depth == 0) {
            parametersEnd = i;
            break;
        }
    }
    const std::size_t bodyBegin = parametersEnd == std::string::npos
        ? std::string::npos
        : msl.find('{', parametersEnd);
    std::size_t bodyEnd = std::string::npos;
    if (bodyBegin != std::string::npos) {
        depth = 0;
        for (std::size_t i = bodyBegin; i < msl.size(); ++i) {
            if (msl[i] == '{') {
                ++depth;
            } else if (msl[i] == '}' && --depth == 0) {
                bodyEnd = i;
                break;
            }
        }
    }
    if (bodyEnd == std::string::npos) {
        *declined = "entry-function";
        return false;
    }
    static constexpr char kStruct[] = "struct main0_out\n{\n";
    const std::size_t structAt = msl.find(kStruct);
    const std::size_t structClose = structAt == std::string::npos
        ? std::string::npos
        : msl.find("\n};", structAt);
    if (structClose == std::string::npos || structClose > entry ||
        msl.find(kStruct, structAt + 1) != std::string::npos) {
        *declined = "output-structure";
        return false;
    }
    const std::string members = msl.substr(structAt, structClose - structAt);
    if (members.find("[[viewport_array_index]]") != std::string::npos) {
        *declined = "viewport-index-written";
        return false;
    }
    std::string layerMember;
    const std::size_t layerAttribute = members.find(" [[render_target_array_index]]");
    if (layerAttribute != std::string::npos) {
        std::size_t begin = layerAttribute;
        while (begin > 0 && isIdentifierChar(members[begin - 1])) {
            --begin;
        }
        layerMember = members.substr(begin, layerAttribute - begin);
    }
    bool maskLocal = false;
    for (std::size_t at = msl.find(kViewportMaskLocalName, bodyBegin);
         at != std::string::npos && at < bodyEnd;
         at = msl.find(kViewportMaskLocalName, at + 1)) {
        const std::size_t after = at + sizeof(kViewportMaskLocalName) - 1;
        if (!isIdentifierChar(msl[at - 1]) &&
            (after >= msl.size() || !isIdentifierChar(msl[after]))) {
            maskLocal = true;
            break;
        }
    }
    if (!maskLocal) {
        *declined = "mask-local";
        return false;
    }
    static constexpr char kOut[] = "main0_out out = {};";
    const std::size_t outAt = msl.find(kOut, bodyBegin);
    if (outAt == std::string::npos || outAt > bodyEnd ||
        msl.find(kOut, outAt + 1) < bodyEnd) {
        *declined = "output-variable";
        return false;
    }
    struct Insertion {
        std::size_t at;
        std::string text;
    };
    std::vector<Insertion> insertions;
    std::string addedMembers = "\n    uint gl_ViewportIndex [[viewport_array_index]];";
    if (relativeLayer && layerMember.empty()) {
        layerMember = "gl_Layer";
        addedMembers += "\n    uint gl_Layer [[render_target_array_index]];";
    }
    insertions.push_back({structClose, addedMembers});
    bool hasParameters = false;
    for (std::size_t i = entry + sizeof(kEntry) - 1; i < parametersEnd; ++i) {
        if (!std::isspace(static_cast<unsigned char>(msl[i]))) {
            hasParameters = true;
            break;
        }
    }
    const std::uint32_t slot =
        chooseFreeBufferSlot(msl, kViewportBroadcastCopyPreferredBufferSlot);
    if (slot > kMaxMetalBufferSlot) {
        *declined = "buffer-slot";
        return false;
    }
    insertions.push_back({parametersEnd,
        std::string(hasParameters ? ", " : "") + "constant uint& " +
            kViewportBroadcastCopyParameter + " [[buffer(" +
            std::to_string(slot) + ")]]"});
    insertions.push_back({outAt + sizeof(kOut) - 1,
        std::string("\n    out.gl_ViewportIndex = ") +
            kViewportBroadcastCopyParameter + ";"});
    const std::string copy = kViewportBroadcastCopyParameter;
    bool returned = false;
    for (std::size_t at = msl.find("return out;", outAt);
         at != std::string::npos && at < bodyEnd;
         at = msl.find("return out;", at + 1)) {
        const std::size_t newline = msl.rfind('\n', at);
        const std::size_t lineBegin = newline == std::string::npos ? 0 : newline + 1;
        const std::string indent = msl.substr(lineBegin, at - lineBegin);
        if (indent.find_first_not_of(" \t") != std::string::npos) {
            *declined = "return-form";
            return false;
        }
        std::string text = "if (((uint(" + std::string(kViewportMaskLocalName) +
            "[0]) >> " + copy + ") & 1u) == 0u) out.gl_ViewportIndex = (" + copy +
            " + 1u) & 15u;       " + kViewportBroadcastMarker + "\n" + indent;
        if (relativeLayer) {
            text += "out." + layerMember + " += " + copy + ";       " +
                kViewportBroadcastMarker + "\n" + indent;
        }
        insertions.push_back({at, text});
        returned = true;
    }
    if (!returned) {
        *declined = "no-return";
        return false;
    }
    std::sort(insertions.begin(), insertions.end(),
              [](const Insertion& a, const Insertion& b) { return a.at < b.at; });
    std::string rewritten;
    rewritten.reserve(msl.size() + 1024);
    std::size_t copied = 0;
    for (const Insertion& insertion : insertions) {
        rewritten.append(msl, copied, insertion.at - copied);
        rewritten += insertion.text;
        copied = insertion.at;
    }
    rewritten.append(msl, copied, std::string::npos);
    msl = std::move(rewritten);
    return true;
}

std::string ShaderTranslator::spirvToMSL(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log) const {
    return spirvToMSL(spirv, wordCount, bindings, log, TranslatorOptions{});
}

std::string ShaderTranslator::spirvToMSL(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log, const TranslatorOptions& options) const {
    // T4D probe: dump the INPUT SPIR-V before SPIRV-Cross runs, so we
    // capture it even when compile() throws or returns empty MSL.
    // Useful for diagnosing translator failures (isolines TES landed
    // here in 2026-04-26 while debugging tc2te.data_pass_through).
    // Pairs with APPGL_DUMP_MSL via the same counter — but the counter
    // bump happens later (post-compile) for the existing dump site, so
    // this helper allocates its own.  When BOTH envs are set, we want
    // ONE counter so spv/msl pair by index — moved to the top of the
    // function and shared.
    if (const char* spirvDumpPath = std::getenv("APPGL_DUMP_SPIRV_INPUT")) {
        static std::atomic<int> spvInputCounter{0};
        const int n = spvInputCounter.fetch_add(1);
        char path[512];
        std::snprintf(path, sizeof(path), "%s/spv_%04d.spv", spirvDumpPath, n);
        if (FILE* f = std::fopen(path, "wb")) {
            std::fwrite(spirv, sizeof(std::uint32_t), wordCount, f);
            std::fclose(f);
        }
    }
    std::vector<std::uint32_t> loweredSpirv;
    if (lowerAtomicCounterVariables(spirv, wordCount, loweredSpirv)) {
        spirv = loweredSpirv.data();
        wordCount = loweredSpirv.size();
    }
    try {
        spirv_cross::CompilerMSL compiler(spirv, wordCount);
        applySpirvModuleOptions(compiler, options);
        // GL_NV_viewport_array2: gl_ViewportMask[] stays in a local.
        if (spirvDecoratesViewportMaskVariable(spirv, wordCount)) {
            (void)keepViewportMaskInLocal(compiler);
        }
        const auto execModel = compiler.get_execution_model();
        const bool isTessControl = (execModel == spv::ExecutionModelTessellationControl);
        const bool isTessEval = (execModel == spv::ExecutionModelTessellationEvaluation);
        const bool isVertex = (execModel == spv::ExecutionModelVertex);
        const bool isGeometry = (execModel == spv::ExecutionModelGeometry);
        const bool isFragment = (execModel == spv::ExecutionModelFragment);
        const bool isGraphicsStage =
            isVertex || isTessControl || isTessEval || isGeometry || isFragment;
        (void)isTessControl; (void)isTessEval; (void)isVertex;
        (void)isGeometry; (void)isFragment; (void)isGraphicsStage;

        const auto shaderResourcesForOptions = compiler.get_shader_resources();

        spirv_cross::CompilerMSL::Options mslOpts;
        mslOpts.platform = spirv_cross::CompilerMSL::Options::macOS;
        // Native Metal texture1d backings are single-mip in AppGL due
        // AGX descriptor/assertion limits. Extension paths that need
        // mipmapped 1D/1D-array sampling or query visibility lower 1D
        // image/sampler declarations to 2D/2D-array. Keep the option off
        // for non-1D shaders so extension advertising does not perturb
        // unrelated SPIRV-Cross emission or compiler behavior.
        const bool extensionNeeds1DAs2D =
            extensions::ExtensionRegistry::isExtensionActive("GL_ARB_sparse_texture_clamp") ||
            extensions::ExtensionRegistry::isExtensionActive("GL_ARB_texture_query_levels");
        mslOpts.texture_1D_as_2D =
            extensionNeeds1DAs2D && resourcesUse1DImages(compiler, shaderResourcesForOptions);
        mslOpts.texel_buffer_texture_width = 8192;
        mslOpts.sample_dref_lod_cube_as_nearest_level =
            extensions::ExtensionRegistry::isExtensionActive("GL_EXT_texture_shadow_lod");
        // Step 8 (tessellation on Metal via SPIRV-Cross): when the shader is
        // a tess stage, we emit MSL compatible with Metal's native tess
        // pipeline (TCS-as-compute + TES-as-vertex-function + hardware
        // tessellator). The Metal-side wiring is not yet in place, so
        // this emission is gated behind APPGL_ENABLE_METAL_TESS=1 — when
        // unset, tess stages fall back to the CPU interpreter path.
        //
        // SPIRV-Cross emits for the three stages under these options:
        //  * VS (when `vertex_for_tessellation=true, capture_output_to_
        //    buffer=true`): `kernel` that writes per-vertex attribs to
        //    a buffer indexed by gl_VertexID. Input comes via
        //    MTLStageInputOutputDescriptor bound to the compute encoder.
        //  * TCS (auto on `ExecutionModelTessellationControl`): `kernel`
        //    with per-thread `[[stage_in]]` pulling VS output buffer,
        //    threadgroup `gl_in[]`, per-CP output buffer at buffer(28),
        //    patch output at buffer(27), tess factor buffer at
        //    buffer(26).
        //  * TES (auto on `ExecutionModelTessellationEvaluation`):
        //    `vertex` function intended for an MTLRenderPipeline with
        //    `tessellationEnabled = YES`. `raw_buffer_tese_input=true`
        //    makes it read per-CP (buffer 22) and per-patch (buffer 20)
        //    inputs from buffers, enabling nested-array varyings.
        static const bool metalTessEnvEnabled = []() {
            const char* v = std::getenv("APPGL_ENABLE_METAL_TESS");
            return v != nullptr && v[0] != '0' && v[0] != '\0';
        }();
        const bool metalTessEnabled = metalTessEnvEnabled || options.forceTessellation;
        if (metalTessEnabled && (isTessControl || isTessEval)) {
            if (isTessEval) {
                mslOpts.raw_buffer_tese_input = true;
                // Path J' Option E.4 (`0ee35f2`): explicit-flag-gated
                // emission opt-in for TES main0_in field order. When set,
                // SPIRV-Cross's `add_interface_block` emits TES Input
                // members in `inputs_by_location_insertion_order` order
                // (the order in which add_msl_shader_input was called)
                // instead of TES IR-walk order. The recorded order
                // matches TCS main0_out emission once the β orchestrator
                // iterates TCS active interface IDs in ascending order
                // (sort below at line 811-823). Without this flag,
                // E.4's recording is observably a no-op.
                mslOpts.input_emission_in_call_order = true;
            }
            mslOpts.tess_domain_origin_lower_left = true;
            // Phase 3: route TCS VS-input through a buffer rather than
            // [[stage_in]] so Metal doesn't reject the kernel with
            // "invalid type 'main0_in' of input declaration with
            // attribute 'stage_in'". With `multi_patch_workgroup` on,
            // SPIRV-Cross emits the TCS reading VS output directly from
            // `input_buffer_var_name` rather than via a struct-typed
            // stage-input, which sidesteps the MSL member-attribute
            // requirement.
            if (isTessControl) {
                mslOpts.multi_patch_workgroup = true;
                // Option C [metal-tess-TF] (SPIRV-Cross commit 26adef0):
                // classify TCS user-varying outputs by TES consumption
                // when a sibling-TES SPIR-V is provided. TES-consumed
                // outputs land in main0_out (per-CP device buffer) at
                // matching offsets; TCS-internal-only outputs (read by
                // TCS itself after barrier()) route to threadgroup
                // memory instead. Closes the per-CP stride mismatch on
                // tc_barriers / data_pass_through / gl_PerVertex-padded
                // tests where TCS's main0_out included slots TES doesn't
                // declare. Effective only when siblingTesInputSpirv
                // populates `name` on each MSLShaderInterfaceVariable
                // (see the wiring block below).
                mslOpts.split_tcs_outputs_by_consumption = true;
            }
        }
        // Phase 3 of metal-tess: VS-as-compute for tess programs. When
        // the caller opts in (tess program link time), emit the VS
        // as a `kernel` with `capture_output_to_buffer=true` so the
        // per-vertex outputs land in a Metal buffer the TCS compute
        // dispatch can pull via its `[[stage_in]]` descriptor.
        if (options.forceVertexForTessellation && isVertex) {
            mslOpts.vertex_for_tessellation = true;
            mslOpts.capture_output_to_buffer = true;
        }
        // Phase 3B [metal-tess-TF]: route TES as a compute kernel via
        // the AppGL fork's `tess_evaluation_as_compute` option. The
        // emission differs from the vertex-function form in three
        // ways: entry type is `kernel`, Metal-intrinsic args
        // (`[[position_in_patch]]`, `[[patch_id]]`) are replaced with
        // reads from a domain-coord buffer, and TES output is written
        // to a TF-capture buffer instead of being returned. Requires
        // `raw_buffer_tese_input = true` (already set above by
        // `forceTessellation`) and `capture_output_to_buffer = true`
        // so the upstream SPIRV-Cross switch at
        // `add_variable_to_interface_block` routes `main0_out` through
        // a `device main0_out& out = spvOut[i]` reference instead of
        // a returned local variable.
        if (options.forceTessEvalAsCompute && isTessEval) {
            mslOpts.tess_evaluation_as_compute = true;
            mslOpts.capture_output_to_buffer = true;
        }
        if (isTessEval && options.tesePatchVertices != 0) {
            mslOpts.tese_input_patch_vertices = options.tesePatchVertices;
        }
        // Sprint 5 Phase 1: Path L Class 2A — full-precision tess level
        // shadow buffer flag. Apply to BOTH TCS-compute (writes both half
        // and full per Path L extension `635380d`) AND TES-compute (reads
        // from full per Path L `4f626b9`).
        if (options.useFullPrecisionTessLevelBuffer &&
            (isTessControl || isTessEval)) {
            mslOpts.use_full_precision_tess_level_buffer = true;
        }
        // Sprint 3 [metal-mesh-GS]: route GS source into the
        // mesh-shader emission path when the linked program's GS
        // shape is supported by the SPIRV-Cross patch's MVP coverage
        // and the device has mesh-shader capability. Only emitted on
        // ExecutionModelGeometry — gated by isGeometry. Caller is
        // responsible for the capability + shape gate (link-time).
        if (options.forceGeometryShaderAsMesh && isGeometry) {
            mslOpts.geometry_shader_as_mesh = true;
        }
        // Path E mitigation [metal-tess-TF Checkpoint 11]: kernel-exit
        // device-memory barrier on VS-as-compute targeting mesh-GS.
        // Apple's AIR optimizer eliminates `device main0_out* spvOut`
        // writes when the consumer is a different encoder family
        // (mesh render pipeline) than the producer (compute encoder).
        // The barrier provides the alternative signal that blocks
        // elimination — see SPIRV-Cross fork commit e06f883 + AppGL-W
        // Checkpoint 10 falsification of H11c.
        if (options.forceComputeKernelDeviceBarrierAtExit && isVertex) {
            mslOpts.force_compute_kernel_device_barrier_at_exit = true;
        }
        // Path E++ mitigation [Checkpoint 11 escalation, fork 76aacf7]:
        // emit `volatile device main0_out*` for spvOut. Required when
        // the barrier alone is insufficient — AIR optimizer is
        // spec-obligated to preserve writes through volatile.
        if (options.forceComputeKernelDeviceVolatileWrites && isVertex) {
            mslOpts.force_compute_kernel_device_volatile_writes = true;
        }
        // Path E+++ mitigation [Checkpoint 11 escalation 3, fork 915d81c]:
        // atomic_store_explicit on spvOut field writes. Strength-tier
        // ladder terminus for spec-defensible mitigations.
        if (options.forceComputeKernelAtomicWritesOnSpvOut && isVertex) {
            mslOpts.force_compute_kernel_atomic_writes_on_spvOut = true;
        }
        // Path E+++ diagnostic [orthogonal to strength tiers]: emit
        // entry-counter atomic increment for 2-bit signal decoding.
        if (options.forceComputeKernelEntryCounterProbe && isVertex) {
            mslOpts.force_compute_kernel_entry_counter_probe = true;
        }
        // Path G [Checkpoint 15, fork f19ce45]: ACTUAL fix for the
        // VS-as-compute kernel-doesn't-execute symptom. Emits
        // `[[threads_per_grid]]` for spvStageInputSize so the bounds
        // check returns the dispatched grid size (not the broken
        // [[grid_size]] which returns 0).
        if (options.forceThreadsPerGridForStageInputSize && isVertex) {
            mslOpts.force_threads_per_grid_for_stage_input_size = true;
        }
        // MSL 2.2 (macOS 10.15+, 2019) required for:
        //   - `[[primitive_id]]` in fragment shaders on macOS — without it
        //     SPIRV-Cross throws `PrimitiveId on macOS requires MSL 2.2`
        //     and the FS translation returns empty. That made
        //     `geometry_shader.primitive_counter.primitive_id_from_fragment`
        //     render the clear color because the pipeline had no FS.
        //   - `[[barycentric]]` inputs (relevant for future GLSL_EXT_
        //     fragment_shader_barycentric support).
        // We're safe to bump: 10.15 is below every macOS version we
        // support as a host (12.0+), so every target platform has a
        // Metal driver ≥ MSL 2.2. Keep an eye on Apple-platform
        // regressions via the CTS sweep if we ever go back to 10.14
        // testing.
        //
        // CKPT122 (Sprint 11 Phase 2 Cluster A Day 7 gamma-pivot):
        // bump to MSL 2.3 so SPIRV-Cross can emit pull-model
        // interpolation (`stage_in.X.interpolate_at_sample(N)` /
        // `interpolate_at_centroid()` / `interpolate_at_offset(o)`).
        // Without 2.3, SPIRV-Cross throws "Pull-model interpolation
        // requires MSL 2.3." for every FS using `interpolateAt*` GLSL
        // functions, leaving the program unlinked. CTS
        // KHR-GL46.shader_multisample_interpolation.render.{interpolate_at_*}
        // (72F before this fix) all hit this wall. MSL 2.3 minimum
        // matches macOS 11 Big Sur (Nov 2020), well below our 12.0+
        // host minimum.
        //
        // Sprint 19: only shaders that actually use GL_EXT_fragment_shading_rate
        // builtins need MSL 2.4 (`[[shading_rate]]` /
        // `[[primitive_shading_rate]]`). Keep the rest of the runtime on the
        // long-held MSL 2.3 ABI so unrelated translated/GS pass-through
        // pipelines do not inherit FSR-specific compiler behavior.
        if (resourcesUseMultiviewBuiltins(shaderResourcesForOptions)) {
            mslOpts.multiview = true;
            // A stage of a mesh pipeline is drawn once per view and reads the
            // view from the view mask. Every other stage keeps the layered
            // form: the vertex function takes the view from the instance
            // index and writes the layer, the fragment function reads it back.
            mslOpts.multiview_layered_rendering = !options.viewIndexFromViewMask;
        }
        if (options.fp64EmulationAvailable &&
            spirvModuleDeclaresFp64(spirv, wordCount)) {
            mslOpts.appgl_fp64_emulation = true;
        }
        // Metal refuses long and ulong in a stage input or output, so a
        // 64-bit integer varying crosses as 32-bit words: the cross-compiler
        // lowers a plain 64-bit variable itself, and its fork carries arrays
        // of 64-bit integers and 64-bit integer structure members.
        // A depth texture keeps the cross-compiler's own typing: declared
        // with its plain texture type, it is cast to its depth type with
        // spvDepthCast() at each comparison, where the comparison control
        // below (injectDepthCompareControl) finds it.
        if (resourcesUseFragmentShadingRateBuiltins(shaderResourcesForOptions)) {
            mslOpts.set_msl_version(2, 4);
        } else {
            mslOpts.set_msl_version(2, 3);
        }
        // GL_EXT_mesh_shader: object and mesh functions are Metal 3 functions.
        if (execModel == spv::ExecutionModelTaskEXT ||
            execModel == spv::ExecutionModelMeshEXT) {
            mslOpts.set_msl_version(3, 0);
        }
        mslOpts.enable_decoration_binding = true;
        // GL_EXT_shader_framebuffer_fetch: the front end reads the value an
        // inout fragment output holds on entry from an input attachment whose
        // index is the output's location. Metal reads a colour attachment in
        // the fragment function itself, in the order the primitives are
        // drawn: the cross-compiler's framebuffer-fetch option makes each
        // input attachment a [[color(n)]] input at its attachment index. The
        // input attachments take a descriptor set no other resource of the
        // module uses, so no resource binding keyed on a set and a binding
        // moves that index. The frame graph places each read at its output's
        // colour attachment (placeFramebufferFetchReads).
        if (isFragment && !shaderResourcesForOptions.subpass_inputs.empty()) {
            mslOpts.use_framebuffer_fetch_subpasses = true;
            constexpr std::uint32_t kFramebufferFetchDescriptorSet = 6;
            for (const auto& input : shaderResourcesForOptions.subpass_inputs) {
                compiler.set_decoration(input.id, spv::DecorationDescriptorSet,
                                        kFramebufferFetchDescriptorSet);
            }
        }
        // Pad fragment outputs to vec4 so Metal doesn't reject pipelines
        // where the shader outputs fewer components than the render target
        // format (e.g. float → MTLPixelFormatRGBA8Unorm).
        mslOpts.pad_fragment_output_components = true;
        // A discarded fragment makes no further update to any buffer and its
        // control flow exits the shader, while its earlier writes stand (GLSL
        // 4.60 section 6.4); the stores, atomics and atomic counter updates of
        // a helper invocation have no effect (OpenGL 4.6 section 7.13.1). The
        // translator lowers discard to discard_fragment(), after which the
        // invocation keeps running as a helper invocation. For a fragment
        // module that discards and updates memory atomically, set the
        // cross-compiler's discard checks: the function then tracks whether
        // the invocation was discarded or is a helper, and makes each store
        // and atomic operation only when it is neither.
        if (isFragment && spirvModuleDiscardsWithAtomicUpdates(spirv, wordCount)) {
            mslOpts.check_discarded_frag_stores = true;
        }
        // Step 7 (phase-7-1): env-gated argument-buffers (Tier-2)
        // emission. When APPGL_ENABLE_ARGUMENT_BUFFERS=1, SPIRV-Cross
        // emits the fragment/vertex/compute entry points with
        // `constant spvDescriptorSetBufferN& spvDescriptorSetN
        // [[buffer(N)]]` arguments instead of individual
        // `[[texture(N)]]` / `[[sampler(N)]]` / `[[buffer(N)]]`
        // parameters. Unlocks Metal's per-stage 31-texture limit
        // (matches Metal 3 bindless resource counts) and is required
        // for the advertised GL_MAX_TEXTURE_IMAGE_UNITS=48 to work on
        // shaders that actually sample all 48 units.
        //
        // THE METAL-SIDE BINDING IS NOT YET WIRED — enabling this env
        // var WILL BREAK tests because the CPU-side encoder still
        // calls setFragmentTexture/Sampler/Buffer with direct slots.
        // A follow-up phase 7-2 adds the argument-buffer construction
        // on the consumer side. This commit's scope is just the
        // translator opt-in; leaving the baseline untouched so the
        // full Phase 6 arc + the 67-test win stack stays intact.
        //
        // Tier-2 (vs Tier-1): Apple Silicon M1+ supports Tier-2
        // (writable images on macOS + higher resource limits). We
        // advertise + require Apple7-class GPUs, so Tier-2 is always
        // the right pick.
        const bool forceArgBuf = options.forceArgumentBuffers ||
            (std::getenv("APPGL_ENABLE_ARGUMENT_BUFFERS") != nullptr);
        if (forceArgBuf) {
            // MSL 3.0 required for Tier-2 full mutable aliasing —
            // SPIRV-Cross throws "Full mutable aliasing of argument
            // buffer descriptors only works on Metal 3+" when this
            // option is enabled with MSL < 3.0. Available on macOS 13
            // (Ventura, 2022) and later; safe bump because we require
            // Apple7+ GPUs which are all on macOS ≥ 13 by now.
            mslOpts.set_msl_version(3, 0);
            mslOpts.argument_buffers = true;
            mslOpts.argument_buffers_tier =
                spirv_cross::CompilerMSL::Options::ArgumentBuffersTier::Tier2;
        }
        // OVR_multiview broadcasts a draw into every view of a multiview
        // framebuffer, whether or not a shader reads gl_ViewID_OVR. The
        // vertex function is what places a view in its layer (it takes the
        // view from the instance index of a draw amplified by the view count
        // and writes the layer), so the vertex stage of a program that
        // declares more than one view takes the multiview form even when it
        // never reads the view index. Not with argument buffers: the first
        // argument buffer and the view mask share one Metal buffer slot.
        // False for a stage that reads the view index: it has the form
        // already.
        const bool vertexBroadcastsToViews =
            isVertex && options.vertexBroadcastsToViews &&
            !options.forceVertexForTessellation && !forceArgBuf &&
            !mslOpts.multiview;
        if (vertexBroadcastsToViews) {
            mslOpts.multiview = true;
            mslOpts.multiview_layered_rendering = true;
        }
        // A sub-group of the vertex, tessellation and geometry stages has one
        // active invocation, invocation 0 of a group of kSubgroupSize, as on
        // the interpreter. A vertex function has no SIMD-group lanes, so its
        // sub-group operations are lowered for that invocation; a geometry
        // stage translated for Metal gets the same lowering. The compute
        // kernels of the Metal tessellation route keep the SIMD-group
        // lowering: a draw whose stages use sub-group operations takes the
        // CPU tessellation route.
        if (((isVertex && !mslOpts.vertex_for_tessellation) || isGeometry) &&
            extensions::subgroupOperationsInEveryStage()) {
            mslOpts.appgl_single_invocation_subgroups = true;
            mslOpts.fixed_subgroup_size =
                static_cast<std::uint32_t>(extensions::kSubgroupSize);
        }
        // An image atomic on an element of an image array has no emulated
        // form below MSL 3.1. Metal 3.1 has atomic functions on 1D, 2D and 3D
        // textures, their arrays and texture buffers, on every Apple GPU this
        // runtime runs on: such a stage is translated with them, and its
        // other image atomics take them too. Every other stage keeps its
        // version and the emulation.
        if (spirvModuleHasImageArrayAtomics(spirv, wordCount) &&
            !mslOpts.supports_msl_version(3, 1)) {
            mslOpts.set_msl_version(3, 1);
        }
        // A native image atomic takes the texture the runtime keeps the image
        // in: a cube image's two-dimensional array texture, a multisample
        // image's companion array texture (rewritten below with the image's
        // loads and stores). Without native atomics the options do nothing.
        mslOpts.appgl_cube_image_atomics_as_2d_array = true;
        mslOpts.appgl_multisample_image_atomic_sample = true;
        // A unit without a usable texture binds nothing (section 8.26: the
        // atomic returns zero and updates no texture), and Metal leaves a
        // texture function called on a null texture undefined: a native atomic
        // runs only on a texture that is there, and the retry loop of a native
        // compare exchange is bounded.
        mslOpts.appgl_native_image_atomic_guard = true;
        // GL_NV_shader_atomic_int64: an atomic memory function on a 64-bit
        // integer is made under a lock word (the cross-compiler's
        // appgl_atomic64_lock): a shared variable's under its workgroup's
        // lock word, buffer memory's under a lock of the table every such
        // stage declares (placed at a free buffer slot at the end of the
        // translation, bound by the compute dispatch). While the extension is
        // not requested a 64-bit atomic is refused, as before.
        mslOpts.appgl_atomic64_lock = extensions::nvShaderAtomicInt64Requested();
        mslOpts.appgl_atomic64_lock_buffer_index = kMaxMetalBufferSlot;
        // GLSL leaves the result of min, max and clamp open when an operand is
        // a NaN (4.7.1: an operation on a NaN need not return one). Where the
        // shader can see a NaN -- it tests a value for NaN or infinity, or an
        // operand is computed from an operation that can make a NaN of finite
        // numbers, such as 0.0 / 0.0 -- the cross-compiler returns the operand
        // that is a number, as IEEE 754's minNum and maxNum do; every other
        // min, max and clamp keeps Metal's fast form.
        mslOpts.appgl_nan_exact_min_max = true;
        compiler.set_msl_options(mslOpts);

        // Phase 7 [metal-tess-TF]: cross-stage wiring (Track 2 scaffold).
        // When translating TCS-as-compute and the caller passed the linked
        // TES's SPIR-V, walk TES's INPUT user varyings and call
        // add_msl_shader_output on this (TCS) CompilerMSL for each. Tells
        // SPIRV-Cross "the next stage reads slots N..M, ensure your
        // main0_out includes them at matching locations." Filters out
        // built-ins (gl_TessCoord, gl_PrimitiveID, gl_PatchVerticesIn,
        // gl_Position, gl_PointSize, gl_ClipDistance) — those are handled
        // by SPIRV-Cross's own gl_PerVertex propagation, and propagating
        // them as user-named outputs would inject placeholder uint slots
        // that displace the user-varying layout (observed in scaffold v1
        // as a `uint m_111` field corrupting tc_position offsets).
        // Filters out per-patch (`patch in`) varyings — TES's per-patch
        // inputs come from the patch buffer (atIndex 20), not the per-CP
        // buffer (atIndex 22).
        if (isTessControl && options.siblingTesInputSpirv != nullptr &&
            options.siblingTesInputWordCount > 0) {
            try {
                spirv_cross::Compiler tesSibling(
                    options.siblingTesInputSpirv, options.siblingTesInputWordCount);
                const auto activeIds = tesSibling.get_active_interface_variables();
                std::size_t wired = 0;
                std::size_t skippedBuiltin = 0;
                std::size_t skippedPatch = 0;
                // Sprint 4 Phase 1 fix: SPIRV-Cross's
                // `add_msl_shader_output` keys `outputs_by_location` on
                // (location, component). When TES has multiple loose
                // top-level varyings without explicit
                // `layout(location=N)` decorations, glslang's auto-
                // assignment may not emit `OpDecorate Location` (for
                // monolithic programs in particular), and our
                // `has_decoration(... Location)` test returns false →
                // all entries collapse to (0, 0) and only the last-
                // added survives in the map. The downstream
                // `classify_tcs_outputs_by_consumption` then sees
                // only one name in `consumed_names`, the other TCS
                // outputs land in threadgroup memory, and TES reads
                // zero. Assign a unique synthetic location per wired
                // entry. Critically, TCS's emitted main0_out struct
                // field order is determined by location-sort, while
                // TES's main0_in is laid out by SPIR-V variable ID.
                // To keep the per-CP buffer stride / field offsets
                // matched cross-stage, use the TES variable's ID as
                // the synthetic location (offset to a high range so
                // it doesn't collide with natural < 64 locations or
                // the classifier's 0xF000_0000+ range).
                for (auto id : activeIds) {
                    const spv::StorageClass sc = tesSibling.get_storage_class(id);
                    if (sc != spv::StorageClassInput) continue;
                    // Direct-decorated builtins (rare for tess: gl_PrimitiveID
                    // / gl_PatchVerticesIn might land here as standalone
                    // variables) — skip.
                    if (tesSibling.has_decoration(id, spv::DecorationBuiltIn)) {
                        ++skippedBuiltin;
                        continue;
                    }
                    // Block-typed variables (interface blocks like `in OUT_TC
                    // { … } in_data[]` and gl_PerVertex) — the user-named
                    // block is already coordinated across stages by
                    // glslang's link+mapIO at the location level, so TCS-
                    // out's emission already includes the matching block on
                    // the symmetric output side. Calling add_msl_shader_output
                    // with a block-typed variable causes SPIRV-Cross to
                    // synthesize a placeholder `uint m_<id>` member that
                    // displaces the user-varying layout (observed in scaffold
                    // v1/v2 as `uint m_111` corrupting tc_position offsets).
                    // Skip blocks entirely; only wire loose top-level
                    // varyings — those are the ones that can mismatch
                    // between sibling stages without coordination.
                    const auto& varType = tesSibling.get_type_from_variable(id);
                    const auto typeSelfId = varType.self;
                    if (tesSibling.has_decoration(typeSelfId, spv::DecorationBlock) ||
                        tesSibling.has_decoration(typeSelfId, spv::DecorationBufferBlock)) {
                        ++skippedBuiltin;  // counter doubles for "block-skipped"
                        continue;
                    }
                    if (!varType.member_types.empty() &&
                        tesSibling.has_member_decoration(typeSelfId, 0, spv::DecorationBuiltIn)) {
                        ++skippedBuiltin;
                        continue;
                    }
                    if (tesSibling.has_decoration(id, spv::DecorationPatch)) {
                        ++skippedPatch;
                        continue;
                    }
                    spirv_cross::MSLShaderInterfaceVariable sib;
                    // When TES emits an explicit Location decoration,
                    // honor it (separable programs path). Otherwise
                    // synthesize from the TES variable's ID — IDs are
                    // unique per module and ID-order matches TES's
                    // main0_in field-emission order, so TCS's
                    // location-sort emission of main0_out lands fields
                    // at the same offsets TES reads from.
                    sib.location = tesSibling.has_decoration(id, spv::DecorationLocation)
                        ? tesSibling.get_decoration(id, spv::DecorationLocation)
                        : (0xE0000000u + (std::uint32_t)id);
                    sib.component = tesSibling.has_decoration(id, spv::DecorationComponent)
                        ? tesSibling.get_decoration(id, spv::DecorationComponent) : 0;
                    sib.format = spirv_cross::MSL_SHADER_VARIABLE_FORMAT_OTHER;
                    sib.builtin = spv::BuiltInMax;
                    sib.vecsize = varType.vecsize > 0 ? varType.vecsize : 1;
                    sib.rate = spirv_cross::MSL_SHADER_VARIABLE_RATE_PER_VERTEX;
                    // Option C [metal-tess-TF]: feed the sibling's source
                    // name so the TCS classifier (split_tcs_outputs_by
                    // _consumption) can name-match across stages.
                    // Separable programs auto-assign locations per-stage
                    // independently, so location alone is unstable as a
                    // cross-stage identifier.
                    sib.name = tesSibling.get_name(id);
                    compiler.add_msl_shader_output(sib);
                    ++wired;
                    if (std::getenv("APPGL_DUMP_TESOUT")) {
                        std::fprintf(stderr,
                            "APPGL_DETECTOR xstage_name id=%u name='%s' loc=%u "
                            "vecsize=%u\n",
                            (unsigned)id, sib.name.c_str(),
                            (unsigned)sib.location, (unsigned)sib.vecsize);
                    }
                }
                if (std::getenv("APPGL_DETECTOR_TF") || std::getenv("APPGL_TRACE_TESS")) {
                    std::fprintf(stderr,
                        "APPGL_DETECTOR lift_xstage stage=tcs sibling=tes-input "
                        "active=%zu wired=%zu skipped_builtin=%zu skipped_patch=%zu\n",
                        activeIds.size(), wired, skippedBuiltin, skippedPatch);
                }
            } catch (const std::exception& e) {
                if (std::getenv("APPGL_TRACE_TESS")) {
                    std::fprintf(stderr,
                        "[APPGL] cross-stage wiring (TCS←TES) failed: %s\n", e.what());
                }
            }
        }

        // tc_barriers cluster — inverse direction. When translating TES
        // and the caller passed the linked TCS's SPIR-V, walk TCS's
        // OUTPUT interface variables and call add_msl_shader_input on
        // this (TES) CompilerMSL for each USER VARYING the TES doesn't
        // already declare. The mismatch this closes: TCS uses some of
        // its own outputs internally (read after barrier()), so SPIRV-
        // Cross can't trim main0_out — the device per-CP buffer stride
        // grows beyond what TES's main0_in covers, and TES reads at the
        // wrong offset. By teaching TES "the previous stage put extra
        // slots in your input struct," we re-align the per-CP stride.
        // Filters mirror the TCS-direction block: builtins, blocks,
        // and `patch out` are skipped.
        //
        // Option C supersedes this branch entirely. When TCS uses
        // `split_tcs_outputs_by_consumption=true` + name-aware wiring
        // via siblingTesInputSpirv, its main0_out is trimmed to TES-
        // consumed slots only — the per-CP stride matches TES's
        // main0_in natively. The TES-side padding workaround adds
        // duplicate inputs (location-based dedup misses tcs-out /
        // tes-in pairs that lack OpDecorate Location), corrupting
        // layouts under Option C. Disabled unconditionally now that
        // Option C is the canonical cross-stage path; siblingTcsOutput
        // Spirv option still exists on TranslatorOptions for binary-
        // compat, but no longer triggers any emission change. Keeping
        // the block in place until callers stop populating the option
        // (cosmetic cleanup).
        // Sprint 6 Phase 1 sub-task 2: Path J' β orchestrator TES-input
        // extension. Re-enabled now that SPIRV-Cross fork's Path J'
        // Option E.2 (`01cfa15`) lands. Option E.2 widens Option E's
        // Pass 1 gathering to capture all natural Input variable names
        // (with OR without OpDecorate Location). Pass 3 dedupes
        // synthetic-range entries against the widened natural-name set,
        // covering monolithic programs (CKPT30 finding: TES inputs lack
        // Location decoration in monolithic programs but have names).
        const bool isTessEvalAny = isTessEval ||
            (isVertex && options.forceTessEvalAsCompute);  // false-safe; TES path is isTessEval
        if (isTessEvalAny && options.siblingTcsOutputSpirv != nullptr &&
            options.siblingTcsOutputWordCount > 0) {
            try {
                spirv_cross::Compiler tcsSibling(
                    options.siblingTcsOutputSpirv, options.siblingTcsOutputWordCount);
                // Collect TES's natural input NAMES — used to filter TCS
                // outputs to "those that TES actually reads." TCS-internal
                // outputs (like barrier_guarded_*'s test_vector) must NOT
                // be added; SPIRV-Cross's Pass 3 dedupe only fires when
                // names match natural entries. TCS-internal-only outputs
                // (NOT in TES inputs) wouldn't have a natural counterpart,
                // would be added as new entries → m_<N> placeholders.
                std::set<std::string> tesInputNames;
                {
                    const auto activeTes = compiler.get_active_interface_variables();
                    for (auto id : activeTes) {
                        if (compiler.get_storage_class(id) != spv::StorageClassInput) continue;
                        const std::string& name = compiler.get_name(id);
                        if (name.empty()) continue;
                        tesInputNames.insert(name);
                    }
                }
                // Legacy alias for diagnostic line below.
                std::set<std::pair<std::uint32_t,std::uint32_t>> tesInputLocs;
                // Path J' E.4 synchronized landing — paired with
                // SPIRV-Cross `0ee35f2` flag-gated emission. CKPT42 A/B
                // test confirmed Config B (flag + ID-ascending sort)
                // PASSES while Config A (flag only) FAILS. E.4's
                // emission aspect honors call order — and our call
                // order is the iteration order of
                // `get_active_interface_variables()` (an unordered_set
                // returning non-deterministic iteration). Sorting
                // active TCS interface IDs ascending reproduces TCS's
                // natural main0_out emission walk (SPIR-V variable IDs
                // ascend in declaration order). Without this sort,
                // call order mismatches TCS emission and TES main0_in
                // bytes don't align with TCS main0_out bytes.
                std::vector<spirv_cross::ID> activeIds;
                {
                    const auto activeSet = tcsSibling.get_active_interface_variables();
                    activeIds.assign(activeSet.begin(), activeSet.end());
                    std::sort(activeIds.begin(), activeIds.end(),
                        [](spirv_cross::ID a, spirv_cross::ID b) {
                            return static_cast<std::uint32_t>(a) <
                                   static_cast<std::uint32_t>(b);
                        });
                }
                std::size_t wired = 0;
                std::size_t skippedBuiltin = 0;
                std::size_t skippedPatch = 0;
                std::size_t skippedExisting = 0;
                for (auto id : activeIds) {
                    const spv::StorageClass sc = tcsSibling.get_storage_class(id);
                    if (sc != spv::StorageClassOutput) continue;
                    if (tcsSibling.has_decoration(id, spv::DecorationBuiltIn)) {
                        ++skippedBuiltin;
                        continue;
                    }
                    const auto& varType = tcsSibling.get_type_from_variable(id);
                    const auto typeSelfId = varType.self;
                    if (tcsSibling.has_decoration(typeSelfId, spv::DecorationBlock) ||
                        tcsSibling.has_decoration(typeSelfId, spv::DecorationBufferBlock)) {
                        ++skippedBuiltin;
                        continue;
                    }
                    if (!varType.member_types.empty() &&
                        tcsSibling.has_member_decoration(typeSelfId, 0, spv::DecorationBuiltIn)) {
                        ++skippedBuiltin;
                        continue;
                    }
                    if (tcsSibling.has_decoration(id, spv::DecorationPatch)) {
                        ++skippedPatch;
                        continue;
                    }
                    // Skip TCS outputs that TES doesn't read — those are
                    // TCS-internal varyings (like barrier_guarded_*'s
                    // test_vector). Option E.2's Pass 3 only dedupes if
                    // the synthetic-range name matches a natural entry;
                    // TCS-internal outputs wouldn't match → added as new
                    // entries → m_<N> placeholders → barrier regression.
                    const std::string tcsName = tcsSibling.get_name(id);
                    if (tcsName.empty() || !tesInputNames.count(tcsName)) {
                        ++skippedExisting;
                        continue;
                    }
                    // Synthetic location (0xE0000000+id). Option E.2's
                    // Pass 3 (`01cfa15`) dedupes synthetic-range entries
                    // against natural names (with/without Location
                    // decoration). Re-orders TES main0_in emission to
                    // match TCS main0_out emission order — Path J'
                    // field-order parity goal.
                    const std::uint32_t loc = tcsSibling.has_decoration(id, spv::DecorationLocation)
                        ? tcsSibling.get_decoration(id, spv::DecorationLocation)
                        : (0xE0000000u + (std::uint32_t)id);
                    const std::uint32_t comp = tcsSibling.has_decoration(id, spv::DecorationComponent)
                        ? tcsSibling.get_decoration(id, spv::DecorationComponent) : 0;
                    spirv_cross::MSLShaderInterfaceVariable sib;
                    sib.location = loc;
                    sib.component = comp;
                    sib.format = spirv_cross::MSL_SHADER_VARIABLE_FORMAT_OTHER;
                    sib.builtin = spv::BuiltInMax;
                    sib.vecsize = varType.vecsize > 0 ? varType.vecsize : 1;
                    sib.rate = spirv_cross::MSL_SHADER_VARIABLE_RATE_PER_VERTEX;
                    sib.name = tcsName;
                    compiler.add_msl_shader_input(sib);
                    ++wired;
                }
                // The per-patch record. The control stage writes its patch
                // outputs into one record per patch and this stage reads that
                // record, but each translation lays out its own side: sorted by
                // location, and a patch variable without one (an unqualified
                // `patch out` / `patch in`) at location 0, in the order of its
                // own module (for a GLSL shader, the order in which the shader
                // first uses its patch variables). Two shaders that use them in
                // different orders read each other's members at the wrong
                // offsets. When the two orders differ, register the control
                // stage's patch outputs in the order its record holds them, so
                // that this record takes that order
                // (input_emission_in_call_order). The synthetic locations keep
                // them out of the input map, as their names are this stage's
                // own inputs: only the order is used. A record with a block or
                // an unnamed variable, or with an input the control stage does
                // not write, is left as it is.
                struct PatchVariable {
                    spirv_cross::ID id;
                    std::string name;
                    std::uint32_t location;
                    std::uint32_t component;
                };
                auto patchRecordOrder = [](const spirv_cross::Compiler& stage,
                                           const auto& vars, bool& unmatchable) {
                    std::vector<PatchVariable> record;
                    for (const auto& var : vars) {
                        const bool block = stage.has_decoration(var.base_type_id, spv::DecorationBlock);
                        if (!stage.has_decoration(var.id, spv::DecorationPatch) &&
                            !(block && stage.has_member_decoration(var.base_type_id, 0, spv::DecorationPatch))) {
                            continue;
                        }
                        if (block || var.name.empty()) {
                            unmatchable = true;
                            continue;
                        }
                        record.push_back({var.id, var.name,
                                          stage.get_decoration(var.id, spv::DecorationLocation),
                                          stage.get_decoration(var.id, spv::DecorationComponent)});
                    }
                    std::stable_sort(record.begin(), record.end(),
                        [](const PatchVariable& a, const PatchVariable& b) {
                            return a.location != b.location ? a.location < b.location
                                                            : a.component < b.component;
                        });
                    return record;
                };
                bool tcsPatchUnmatchable = false;
                bool tesPatchUnmatchable = false;
                const auto tcsPatchRecord = patchRecordOrder(
                    tcsSibling, tcsSibling.get_shader_resources().stage_outputs, tcsPatchUnmatchable);
                const auto tesPatchRecord = patchRecordOrder(
                    compiler, compiler.get_shader_resources().stage_inputs, tesPatchUnmatchable);
                std::vector<const PatchVariable*> patchWritten;
                for (const auto& out : tcsPatchRecord) {
                    for (const auto& in : tesPatchRecord) {
                        if (in.name == out.name) {
                            patchWritten.push_back(&out);
                            break;
                        }
                    }
                }
                const char* patchRecord = "none";
                std::size_t wiredPatch = 0;
                if (tesPatchRecord.empty() && !tesPatchUnmatchable) {
                    // This stage reads no patch variable.
                } else if (tcsPatchUnmatchable || tesPatchUnmatchable ||
                           patchWritten.size() != tesPatchRecord.size()) {
                    patchRecord = "unmatched";
                } else if (std::equal(patchWritten.begin(), patchWritten.end(), tesPatchRecord.begin(),
                                      [](const PatchVariable* out, const PatchVariable& in) {
                                          return out->name == in.name;
                                      })) {
                    patchRecord = "same";
                } else {
                    patchRecord = "reordered";
                    for (const PatchVariable* out : patchWritten) {
                        const auto& varType = tcsSibling.get_type_from_variable(out->id);
                        spirv_cross::MSLShaderInterfaceVariable sib;
                        sib.location = 0xE0000000u + (std::uint32_t)out->id;
                        sib.component = 0;
                        sib.format = spirv_cross::MSL_SHADER_VARIABLE_FORMAT_OTHER;
                        sib.builtin = spv::BuiltInMax;
                        sib.vecsize = varType.vecsize > 0 ? varType.vecsize : 1;
                        sib.rate = spirv_cross::MSL_SHADER_VARIABLE_RATE_PER_PATCH;
                        sib.name = out->name;
                        compiler.add_msl_shader_input(sib);
                        ++wiredPatch;
                    }
                }
                if (std::getenv("APPGL_DETECTOR_TF") || std::getenv("APPGL_TRACE_TESS")) {
                    std::fprintf(stderr,
                        "APPGL_DETECTOR lift_xstage stage=tes sibling=tcs-output "
                        "active=%zu wired=%zu skipped_builtin=%zu skipped_patch=%zu skipped_existing=%zu "
                        "patch_record=%s wired_patch=%zu\n",
                        activeIds.size(), wired, skippedBuiltin, skippedPatch, skippedExisting,
                        patchRecord, wiredPatch);
                }
            } catch (const std::exception& e) {
                if (std::getenv("APPGL_TRACE_TESS")) {
                    std::fprintf(stderr,
                        "[APPGL] cross-stage wiring (TES←TCS) failed: %s\n", e.what());
                }
            }
        }

        // Sprint 17 Day 3+ BONUS-1 [clip_control]: drive SPIRV-Cross's
        // depth-fixup flag from the per-link `clipDepthMode` snapshot
        // captured at translation time.
        //   GL_NEGATIVE_ONE_TO_ONE (GL default, [-1,+1] clip-z) →
        //     fixup_clipspace=true; SPIRV-Cross emits
        //     `gl_Position.z = (z + w) * 0.5` so the [0,+1] Metal
        //     clip-z range receives the correctly-mapped value.
        //   GL_ZERO_TO_ONE (D3D-like [0,+1] clip-z) →
        //     fixup_clipspace=false; the GL clip-z range already
        //     matches Metal's, no shader-side mapping needed.
        // Origin side (`flip_vert_y`) stays default false — AppGL
        // already handles the GL bottom-up → Metal top-down convention
        // via the viewport descriptor's `originY = rtH - glY - glH`
        // flip in MetalFrameGraph (single-source-of-truth). Enabling
        // SPIRV-Cross flip_vert_y here would compound with that
        // viewport-flip into a double-flip artifact on UPPER_LEFT.
        spirv_cross::CompilerGLSL::Options glslOpts = compiler.get_common_options();
        glslOpts.vertex.fixup_clipspace =
            (options.clipDepthMode == GL_NEGATIVE_ONE_TO_ONE);
        compiler.set_common_options(glslOpts);

        // Remap uniform buffers (UBOs + push constants) to Metal buffer slots.
        // UBO arrays occupy consecutive Metal buffer indices, so we compute
        // a running offset rather than using uniformBufferBase + glBinding
        // (which would overlap when array sizes > 1).
        //
        // IMPORTANT: filter to only ACTIVE UBOs. In linked SPIR-V, an
        // unused UBO may share the same binding number as an active one
        // (glslang assigns binding=0 to dead variables). If we register
        // both with add_msl_resource_binding, the inactive one's slot
        // overwrites the active one's (keyed by desc_set+binding),
        // causing a Metal buffer slot mismatch at draw time.
        auto resources = compiler.get_shader_resources();
        auto activeVars = compiler.get_active_interface_variables();
        constexpr std::uint32_t kAtomicCounterSyntheticBindingBase = 64;
        const std::uint32_t atomicCounterDirectBufferBase =
            bindings.atomicCounterBufferBase;
        auto isAtomicCounterStorageBuffer = [&](const spirv_cross::Resource& res) {
            auto hasAtomicCounterName = [](const std::string& name) {
                return name.find("AtomicCounter") != std::string::npos ||
                       name.find("atomicCounter") != std::string::npos;
            };
            if (hasAtomicCounterName(res.name)) return true;
            try {
                const auto& type = compiler.get_type(res.base_type_id);
                if (hasAtomicCounterName(compiler.get_name(type.self))) return true;
            } catch (...) {
            }
            return false;
        };
        auto parseAtomicCounterBlockBinding = [](const std::string& name,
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
            const unsigned long value =
                std::strtoul(name.c_str() + start, &end, 10);
            if (end == name.c_str() + start) return false;
            binding = static_cast<std::uint32_t>(value);
            return true;
        };
        auto atomicCounterStorageBinding = [&](const spirv_cross::Resource& res) {
            std::uint32_t parsed = 0;
            if (parseAtomicCounterBlockBinding(res.name, parsed)) return parsed;
            try {
                const auto& type = compiler.get_type(res.base_type_id);
                if (parseAtomicCounterBlockBinding(
                        compiler.get_name(type.self), parsed)) {
                    return parsed;
                }
            } catch (...) {
            }
            return compiler.get_decoration(res.id, spv::DecorationBinding);
        };

        // GL 4.6 §7.4.1 (separate programs) — when a shader is compiled
        // as a separable program via glCreateShaderProgramv, glslang's
        // setAutoMapLocations(true) assigns Location decorations to bare
        // top-level `in`/`out` varyings but *leaves interface-block*
        // variables undecorated (the block member SPIR-V decorations
        // use MemberDecoration/Offset rather than an OpVariable-level
        // Location). SPIRV-Cross then emits MSL without any
        // `[[user(locnN)]]` attribute and Metal can't match the VS's
        // stage_out names (e.g. `vs_out_color`) against the FS's
        // stage_in names (e.g. `fs_in_color`) across a program
        // pipeline. CTS `vertex_attrib_binding.basic-*` exercises this.
        //
        // Synthesize Location decorations here so MSL gets
        // `[[user(locnN)]]` on every user varying. Sort interface
        // variables by SPIR-V source name so the VS and FS independent
        // compilations agree: both stages declare the same blocks in
        // the same GLSL order, producing the same sort key and
        // therefore the same Location values. Keep any glslang-assigned
        // Location untouched; only fill in missing ones starting from
        // the next-available slot.
        // How many consecutive locations a variable of this type occupies
        // (GLSL 4.60 §4.4.1 / §15.2). A local struct so it can recurse.
        struct LocationSpan {
            static std::uint32_t of(const spirv_cross::Compiler& c,
                                    const spirv_cross::SPIRType& type) {
                if (!type.array.empty()) {
                    // Outermost dimension times the span of one element. A
                    // non-literal (spec-constant) bound is unknowable here;
                    // count it as one rather than guess a stride.
                    spirv_cross::SPIRType element = type;
                    element.array.pop_back();
                    if (!element.array_size_literal.empty()) {
                        element.array_size_literal.pop_back();
                    }
                    std::uint32_t n = 1u;
                    const bool literal = type.array_size_literal.empty()
                        ? true
                        : type.array_size_literal.back();
                    if (literal && type.array.back() > 0) {
                        n = static_cast<std::uint32_t>(type.array.back());
                    }
                    return n * of(c, element);
                }
                if (type.basetype == spirv_cross::SPIRType::Struct) {
                    std::uint32_t total = 0;
                    for (const auto member : type.member_types) {
                        total += of(c, c.get_type(member));
                    }
                    return total > 0u ? total : 1u;
                }
                // A 64-bit vector wider than two components spans two
                // locations (dvec3, dvec4); everything else spans one per
                // matrix column.
                std::uint32_t perColumn = 1u;
                const bool is64 =
                    type.basetype == spirv_cross::SPIRType::Double ||
                    type.basetype == spirv_cross::SPIRType::Int64 ||
                    type.basetype == spirv_cross::SPIRType::UInt64;
                if (is64 && type.vecsize > 2u) {
                    perColumn = 2u;
                }
                const std::uint32_t columns =
                    type.columns > 0u ? type.columns : 1u;
                return columns * perColumn;
            }
        };
        // `arrayedPerElement`: the variables are a mesh stage's outputs, each
        // an array over the vertices or the primitives. That outermost
        // dimension occupies no locations: a location is that of one vertex's
        // or one primitive's value.
        auto assignMissingLocations = [&compiler](
            auto& vars, bool arrayedPerElement = false) {
            auto spanOf = [&compiler, arrayedPerElement](std::uint32_t typeId) {
                const spirv_cross::SPIRType& type = compiler.get_type(typeId);
                if (arrayedPerElement && !type.array.empty()) {
                    spirv_cross::SPIRType element = type;
                    element.array.pop_back();
                    if (!element.array_size_literal.empty()) {
                        element.array_size_literal.pop_back();
                    }
                    return LocationSpan::of(compiler, element);
                }
                return LocationSpan::of(compiler, type);
            };
            // Determine the first location past every explicit
            // `layout(location=N)` qualifier, so a synthesized one cannot land
            // inside a variable that is already placed. Stepping by 1 here
            // would seed on top of an explicitly-located array or matrix.
            std::uint32_t nextLoc = 0;
            bool anyExplicit = false;
            // A block one of whose members has its own location qualifier is
            // placed by its members (GLSL 4.60 section 4.4.1: the member's
            // qualifier overrides the block's and the following members
            // continue from it). The front end then gives every member a
            // Location and drops the block's own, so the variable carries no
            // Location of its own while its members occupy theirs. Reports the
            // first location past those members; false when no member has one.
            auto memberPlacedEnd = [&compiler, arrayedPerElement](
                                       const auto& v,
                                       std::uint32_t& end) -> bool {
                const spirv_cross::SPIRType& block =
                    compiler.get_type(v.base_type_id);
                if (block.basetype != spirv_cross::SPIRType::Struct) {
                    return false;
                }
                bool placed = false;
                std::uint32_t last = 0;
                const std::uint32_t memberCount =
                    static_cast<std::uint32_t>(block.member_types.size());
                for (std::uint32_t m = 0; m < memberCount; ++m) {
                    if (!compiler.has_member_decoration(
                            v.base_type_id, m, spv::DecorationLocation)) {
                        continue;
                    }
                    const std::uint32_t memberEnd =
                        compiler.get_member_decoration(
                            v.base_type_id, m, spv::DecorationLocation) +
                        LocationSpan::of(
                            compiler, compiler.get_type(block.member_types[m]));
                    if (!placed || memberEnd > last) {
                        last = memberEnd;
                    }
                    placed = true;
                }
                if (!placed) {
                    return false;
                }
                // The further elements of an array of such blocks follow the
                // first one.
                const spirv_cross::SPIRType& type = compiler.get_type(v.type_id);
                std::uint32_t elements = 1u;
                for (std::size_t d = 0; d < type.array.size(); ++d) {
                    // The outermost dimension of a mesh output (the last
                    // here) counts vertices or primitives, not locations.
                    if (arrayedPerElement && d + 1 == type.array.size()) {
                        continue;
                    }
                    const bool literal = d < type.array_size_literal.size()
                        ? type.array_size_literal[d]
                        : true;
                    if (literal && type.array[d] > 0) {
                        elements *= static_cast<std::uint32_t>(type.array[d]);
                    }
                }
                end = last + (elements - 1u) * LocationSpan::of(compiler, block);
                return true;
            };
            for (auto& v : vars) {
                std::uint32_t end = 0;
                bool placed = false;
                if (compiler.has_decoration(v.id, spv::DecorationLocation)) {
                    auto loc = compiler.get_decoration(v.id, spv::DecorationLocation);
                    end = loc + spanOf(v.type_id);
                    placed = true;
                }
                std::uint32_t membersEnd = 0;
                if (memberPlacedEnd(v, membersEnd)) {
                    if (!placed || membersEnd > end) {
                        end = membersEnd;
                    }
                    placed = true;
                }
                if (placed && (!anyExplicit || end > nextLoc)) {
                    nextLoc = end;
                    anyExplicit = true;
                }
            }
            // Collect vars that still need a Location, sorted by the
            // block's SPIR-V name (set by glslang from the GLSL
            // interface block's *type* name — identical across VS/FS
            // for matching blocks per GLSL 4.60 §4.4.1).
            struct Pending {
                std::uint32_t id;
                std::uint32_t typeId;
                std::string sortKey;
            };
            std::vector<Pending> pending;
            for (auto& v : vars) {
                if (compiler.has_decoration(v.id, spv::DecorationLocation)) {
                    continue;
                }
                // Placed by its members (above): the backend takes each
                // member's own location, and a location given to the block
                // would only push the variables numbered after it.
                std::uint32_t membersEnd = 0;
                if (memberPlacedEnd(v, membersEnd)) {
                    continue;
                }
                Pending p;
                p.id = v.id;
                p.typeId = v.type_id;
                // Prefer the block type name (stable across VS/FS);
                // fall back to variable name when not an interface block.
                p.sortKey = compiler.get_name(v.base_type_id);
                if (p.sortKey.empty()) {
                    p.sortKey = v.name;
                }
                pending.push_back(p);
            }
            std::sort(pending.begin(), pending.end(),
                [](const Pending& a, const Pending& b) {
                    return a.sortKey < b.sortKey;
                });
            for (const auto& p : pending) {
                compiler.set_decoration(p.id, spv::DecorationLocation, nextLoc);
                // ⭐ Advance by what this variable OCCUPIES, not by one. A
                // `float x[2]` output took locations N and N+1 while this
                // counter moved only to N+1, so the next variable collided and
                // SPIRV-Cross emitted two members with the same
                // [[user(locnN)]] — which Metal rejects outright, dropping
                // every draw that used the program.
                nextLoc += spanOf(p.typeId);
            }
        };
        auto repairDuplicateLocations = [&compiler](
            auto& vars) {
            // Occupancy is per (location, index, component): outputs that
            // share a location with disjoint component ranges
            // (layout(component = N), ARB_enhanced_layouts) are not
            // duplicates — SPIRV-Cross packs them into one member.
            std::set<std::pair<std::uint32_t, std::uint32_t>> occupied;
            auto outputIndex = [&compiler](const auto& v) -> std::uint32_t {
                if (compiler.has_decoration(v.id, spv::DecorationIndex)) {
                    return compiler.get_decoration(v.id, spv::DecorationIndex);
                }
                return 0u;
            };
            auto componentRange = [&compiler](const auto& v,
                                              std::uint32_t& first,
                                              std::uint32_t& count) {
                const auto& type = compiler.get_type(v.type_id);
                first = compiler.has_decoration(v.id, spv::DecorationComponent)
                    ? compiler.get_decoration(v.id, spv::DecorationComponent)
                    : 0u;
                count = std::max<std::uint32_t>(1u, type.vecsize);
                if (type.basetype == spirv_cross::SPIRType::Double ||
                    type.basetype == spirv_cross::SPIRType::Int64 ||
                    type.basetype == spirv_cross::SPIRType::UInt64) {
                    count *= 2u;
                }
                if (first + count > 4u) {
                    // Wider than one location: treat the location as whole.
                    first = 0u;
                    count = 4u;
                }
            };
            auto slotKey = [](std::uint32_t loc, std::uint32_t index,
                              std::uint32_t comp) {
                return std::make_pair(loc, index * 4u + comp);
            };
            auto collides = [&](std::uint32_t firstLoc, std::uint32_t slots,
                                std::uint32_t index, std::uint32_t firstComp,
                                std::uint32_t compCount) {
                for (std::uint32_t i = 0; i < slots; ++i) {
                    for (std::uint32_t c = firstComp; c < firstComp + compCount; ++c) {
                        if (occupied.count(slotKey(firstLoc + i, index, c)) != 0) {
                            return true;
                        }
                    }
                }
                return false;
            };
            auto markOccupied = [&](std::uint32_t firstLoc, std::uint32_t slots,
                                    std::uint32_t index, std::uint32_t firstComp,
                                    std::uint32_t compCount) {
                for (std::uint32_t i = 0; i < slots; ++i) {
                    for (std::uint32_t c = firstComp; c < firstComp + compCount; ++c) {
                        occupied.emplace(slotKey(firstLoc + i, index, c));
                    }
                }
            };
            auto arraySlots = [&compiler](const auto& v) -> std::uint32_t {
                const auto& type = compiler.get_type(v.type_id);
                if (!type.array.empty() && type.array[0] > 0) {
                    return type.array[0];
                }
                return 1u;
            };
            for (auto& v : vars) {
                if (!compiler.has_decoration(v.id, spv::DecorationLocation)) {
                    continue;
                }
                std::uint32_t loc =
                    compiler.get_decoration(v.id, spv::DecorationLocation);
                const std::uint32_t slots =
                    std::max<std::uint32_t>(1u, arraySlots(v));
                const std::uint32_t index = outputIndex(v);
                std::uint32_t firstComp = 0;
                std::uint32_t compCount = 4;
                componentRange(v, firstComp, compCount);
                if (collides(loc, slots, index, firstComp, compCount)) {
                    loc = 0;
                    while (collides(loc, slots, index, firstComp, compCount)) {
                        ++loc;
                    }
                    compiler.set_decoration(v.id, spv::DecorationLocation, loc);
                }
                markOccupied(loc, slots, index, firstComp, compCount);
            }
        };
        if (execModel == spv::ExecutionModelVertex) {
            assignMissingLocations(resources.stage_inputs);
            assignMissingLocations(resources.stage_outputs);
        } else if (execModel == spv::ExecutionModelGeometry) {
            assignMissingLocations(resources.stage_outputs);
        } else if (execModel == spv::ExecutionModelTessellationEvaluation &&
                   options.forceTessellation &&
                   !options.forceTessEvalAsCompute) {
            assignMissingLocations(resources.stage_outputs);
        } else if (execModel == spv::ExecutionModelMeshEXT) {
            // GL_EXT_mesh_shader: a mesh stage linked without the fragment
            // stage (a separable program, for a program pipeline) reaches
            // here with its outputs that have no location qualifier still
            // unnumbered, and the backend would declare them with no
            // [[user(locnN)]] attribute: nothing could pair them with a
            // fragment function's inputs. They are numbered as a vertex
            // stage's outputs are, in the order of their names; the pipeline
            // then renumbers them for the fragment program it draws with.
            assignMissingLocations(resources.stage_outputs, true);
        } else if (execModel == spv::ExecutionModelFragment) {
            assignMissingLocations(resources.stage_inputs);
            assignMissingLocations(resources.stage_outputs);
            repairDuplicateLocations(resources.stage_outputs);
        }

        {
            // Sort by GL binding to get a deterministic assignment order
            // that matches between spirvToMSL and reflect.
            struct UBOEntry { std::uint32_t glBinding; spirv_cross::Resource* res; std::uint32_t arraySize; };
            auto spirvArrayElementCount = [](const spirv_cross::SPIRType& type) -> std::uint32_t {
                std::uint32_t count = 1;
                for (const auto dim : type.array) {
                    count *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                }
                return count;
            };
            std::vector<UBOEntry> sortedUBOs;
            for (auto& ubo : resources.uniform_buffers) {
                // Skip UBOs not actively referenced in this stage.
                if (activeVars.find(ubo.id) == activeVars.end()) continue;
                UBOEntry e;
                e.glBinding = compiler.get_decoration(ubo.id, spv::DecorationBinding);
                e.res = &ubo;
                const auto& varType = compiler.get_type(ubo.type_id);
                e.arraySize = !varType.array.empty() ? spirvArrayElementCount(varType) : 1;
                sortedUBOs.push_back(e);
            }
            std::sort(sortedUBOs.begin(), sortedUBOs.end(),
                      [](const UBOEntry& a, const UBOEntry& b) {
                          if (a.glBinding != b.glBinding) return a.glBinding < b.glBinding;
                          return a.res->id < b.res->id;  // ties: same order as reflect()
                      });

            // UBOs and SSBOs live in separate binding namespaces in GL but
            // share (desc_set=0, binding=N) under the Vulkan-rules-relaxed
            // glslang output we feed into SPIRV-Cross. Move user UBOs to
            // set 1. The synthetic default-uniform block also appears in
            // resources.uniform_buffers on some programs; give it a private
            // binding inside set 1 so `uniform int x;` cannot alias a real
            // `layout(binding=0) uniform Block`.
            bool defaultUniformActive = false;
            for (auto& entry : sortedUBOs) {
                if (!isDefaultUniformBlockResource(compiler, *entry.res)) {
                    continue;
                }
                defaultUniformActive = true;
                compiler.set_decoration(entry.res->id, spv::DecorationDescriptorSet, 1);
                compiler.set_decoration(entry.res->id, spv::DecorationBinding,
                                        kDefaultUniformSyntheticBinding);
                spirv_cross::MSLResourceBinding binding;
                binding.stage = compiler.get_execution_model();
                binding.desc_set = 1;
                binding.binding = kDefaultUniformSyntheticBinding;
                binding.msl_buffer = bindings.uniformBufferBase;
                compiler.add_msl_resource_binding(binding);
            }

            std::uint32_t nextSlot = bindings.uniformBufferBase +
                (defaultUniformActive ? 1u : 0u);
            // Two blocks can legitimately share a GL binding point, and glslang
            // leaves every unbound block at 0 on some compile paths; SPIRV-Cross
            // refuses two Uniform variables on one (set, binding) when either is an
            // array. The key handed to SPIRV-Cross is therefore a synthetic index in
            // the sorted order, unique per block, exactly as storage images are keyed
            // below. The Metal slot is what matters and is unchanged; reflect() keeps
            // the original binding as glBinding from its own Compiler instance.
            std::uint32_t userUniformBlockIndex = 0;
            for (auto& entry : sortedUBOs) {
                if (isDefaultUniformBlockResource(compiler, *entry.res)) {
                    continue;
                }
                const std::uint32_t syntheticBinding =
                    kUserUniformBlockSyntheticBase + userUniformBlockIndex++;
                compiler.set_decoration(entry.res->id,
                    spv::DecorationDescriptorSet, 1);
                compiler.set_decoration(entry.res->id,
                    spv::DecorationBinding, syntheticBinding);
                spirv_cross::MSLResourceBinding binding;
                binding.stage = compiler.get_execution_model();
                binding.desc_set = 1;  // UBO descriptor set (mirrors set_decoration above)
                binding.binding = syntheticBinding;
                binding.msl_buffer = nextSlot;
                compiler.add_msl_resource_binding(binding);
                nextSlot += entry.arraySize;
            }
        }

        // Step 7-2 consolidation: argument-buffers layout needs three
        // additional scoped adjustments relative to the direct-binding
        // baseline (all gated on APPGL_ENABLE_ARGUMENT_BUFFERS):
        //
        //   (a) The argument-buffer variables themselves (one per
        //       descriptor set) must sit at Metal buffer slots that
        //       don't collide with VBOs (`vertexBufferBase` = 0..15),
        //       push-constants (`uniformBufferBase` = 16), or legacy
        //       UBO slots (16..). We pin them at [[buffer(24)]] and
        //       [[buffer(25)]] for descriptor sets 0 and 1. SPIRV-Cross
        //       would otherwise auto-allocate starting from 0, stomping
        //       the VBO slot 0 on the VS stage.
        //
        //   (b) Storage images would otherwise get `msl_texture =
        //       textureBase + glBinding`, which under argument_buffers
        //       becomes [[id(glBinding)]] inside spvDescriptorSetBuffer0
        //       — colliding with sampled_images at 2*glBinding_sampled.
        //       Offset storage-image ids to 128+ so they live in a
        //       clearly-separated range.
        //
        //   (c) SSBOs would otherwise get `msl_buffer = storageBufferBase
        //       + K (=28+K)`, colliding with sampled-image ids 2*14..
        //       inside the same argument buffer. Offset SSBO ids to 192+
        //       so they sit above both sampled (0..) and storage (128..)
        //       image ranges.
        //
        // Full id-space layout per argument buffer (desc_set 0):
        //   [0..127]    sampled_images   (2*N for image, 2*N+1 for sampler)
        //   [128..191]  storage_images
        //   [192..255]  SSBOs
        //   [256..263]  atomic counters
        //
        // Desc_set 1 contains only UBOs, so no internal collision risk.
        // Push constants stay as a direct [[buffer(16)]] binding per
        // SPIRV-Cross's convention (they're never placed inside an
        // argument buffer by `analyze_argument_buffers`).
        const bool useArgBuf = forceArgBuf;
        if (useArgBuf) {
            // (a) Argument-buffer self-bindings. One per descriptor set
            // in use (0 = samplers/storage/SSBOs; 1 = UBOs). When a
            // descriptor set has no resources, the binding is silently
            // ignored by SPIRV-Cross.
            for (uint32_t set = 0; set < 2; ++set) {
                spirv_cross::MSLResourceBinding argBufBinding;
                argBufBinding.stage = compiler.get_execution_model();
                argBufBinding.desc_set = set;
                argBufBinding.binding = spirv_cross::kArgumentBufferBinding;
                argBufBinding.msl_buffer = 24 + set;
                compiler.add_msl_resource_binding(argBufBinding);
            }
        }

        // Remap push-constant blocks (SPIRV-Cross treats default-block uniforms
        // as a push-constant buffer when coming from OpenGL GLSL).
        for (auto& pc : resources.push_constant_buffers) {
            spirv_cross::MSLResourceBinding binding;
            binding.stage = compiler.get_execution_model();
            binding.desc_set = spirv_cross::kPushConstDescSet;
            binding.binding = spirv_cross::kPushConstBinding;
            binding.msl_buffer = bindings.uniformBufferBase;
            compiler.add_msl_resource_binding(binding);
        }

        // Remap shader-storage buffer objects (GL 4.3+). Assign Metal
        // buffer slots SEQUENTIALLY from `storageBufferBase` in
        // glBinding-sorted order — NOT `storageBufferBase + glBinding`
        // directly. GL permits bindings up to GL_MAX_SHADER_STORAGE_
        // BUFFER_BINDINGS (spec minimum 8), but Metal only exposes
        // 31 total buffer slots per stage of which we've reserved a
        // handful for SSBOs. Sequential allocation lets a shader
        // declare `layout(binding=7) buffer X` without us overflowing
        // Metal's slot budget — the reflection path mirrors this
        // ordering so dispatch-time bindings line up.
        //
        // Covers KHR-GL46.compute_shader.one-work-group which
        // iterates through bindings 0..7 over several sub-dispatches.
        {
            struct SSBORef { std::uint32_t glBinding; spirv_cross::Resource* res; };
            std::vector<SSBORef> sortedSSBOs;
            for (auto& ssbo : resources.storage_buffers) {
                if (isAtomicCounterStorageBuffer(ssbo)) continue;
                SSBORef r;
                r.glBinding = compiler.get_decoration(ssbo.id, spv::DecorationBinding);
                r.res = &ssbo;
                sortedSSBOs.push_back(r);
            }
            std::sort(sortedSSBOs.begin(), sortedSSBOs.end(),
                      [](const SSBORef& a, const SSBORef& b) { return a.glBinding < b.glBinding; });
            std::uint32_t nextSSBOSlot = bindings.storageBufferBase;
            for (std::size_t i = 0; i < sortedSSBOs.size(); ++i) {
                auto& entry = sortedSSBOs[i];
                std::uint32_t slotSpan = 1;
                const auto& varType = compiler.get_type(entry.res->type_id);
                if (!varType.array.empty()) {
                    slotSpan = 1;
                    for (const auto dim : varType.array) {
                        slotSpan *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                    }
                }
                spirv_cross::MSLResourceBinding binding;
                binding.stage = compiler.get_execution_model();
                // Step 7-2 consolidation (c) — SSBO msl_buffer offset to
                // 192+ under argument_buffers mode to avoid colliding
                // with sampled-image ids (2*n) and storage-image ids
                // (128+n) within the same spvDescriptorSetBuffer0.
                // Direct-binding path unchanged (sequential from
                // storageBufferBase=28), but uses a private descriptor
                // set/key so sampled-image synthetic bindings 0..N do
                // not overwrite SSBO remaps that share GL binding
                // numbers.
                if (useArgBuf) {
                    binding.desc_set =
                        compiler.get_decoration(entry.res->id,
                                                spv::DecorationDescriptorSet);
                    binding.binding = entry.glBinding;
                    binding.msl_buffer = 192 + entry.glBinding;
                    // An array of storage blocks occupies one id per element,
                    // counted over every dimension: the argument-buffer member
                    // is declared with this many pointers.
                    binding.count = slotSpan;
                } else {
                    constexpr std::uint32_t kDirectSSBODescSet = 3;
                    const std::uint32_t syntheticBinding =
                        static_cast<std::uint32_t>(i);
                    compiler.set_decoration(entry.res->id,
                        spv::DecorationDescriptorSet, kDirectSSBODescSet);
                    compiler.set_decoration(entry.res->id,
                        spv::DecorationBinding, syntheticBinding);
                    binding.desc_set = kDirectSSBODescSet;
                    binding.binding = syntheticBinding;
                    binding.msl_buffer = nextSSBOSlot;
                    nextSSBOSlot += slotSpan;
                }
                compiler.add_msl_resource_binding(binding);
            }
        }

        // Atomic counters occupy their own GL binding namespace and
        // SPIRV-Cross lowers them as buffer resources. Under argument
        // buffers, leave SSBOs in the 192+ range and put atomic counters
        // above them so `layout(binding=N) uniform atomic_uint` cannot
        // collide with `layout(binding=N) buffer`.
        for (auto& atomicCounter : resources.atomic_counters) {
            const std::uint32_t glBinding =
                compiler.get_decoration(atomicCounter.id, spv::DecorationBinding);
            const std::uint32_t syntheticBinding =
                kAtomicCounterSyntheticBindingBase + glBinding;
            compiler.set_decoration(atomicCounter.id, spv::DecorationDescriptorSet, 0);
            compiler.set_decoration(atomicCounter.id, spv::DecorationBinding, syntheticBinding);
            spirv_cross::MSLResourceBinding binding;
            binding.stage = compiler.get_execution_model();
            binding.desc_set = 0;
            binding.binding = syntheticBinding;
            binding.msl_buffer = useArgBuf
                ? (256 + glBinding)
                : (atomicCounterDirectBufferBase + glBinding);
            compiler.add_msl_resource_binding(binding);
        }
        for (auto& atomicCounter : resources.storage_buffers) {
            if (!isAtomicCounterStorageBuffer(atomicCounter)) continue;
            const std::uint32_t glBinding =
                atomicCounterStorageBinding(atomicCounter);
            const std::uint32_t syntheticBinding =
                kAtomicCounterSyntheticBindingBase + glBinding;
            compiler.set_decoration(atomicCounter.id, spv::DecorationDescriptorSet, 0);
            compiler.set_decoration(atomicCounter.id, spv::DecorationBinding, syntheticBinding);
            spirv_cross::MSLResourceBinding binding;
            binding.stage = compiler.get_execution_model();
            binding.desc_set = 0;
            binding.binding = syntheticBinding;
            binding.msl_buffer = useArgBuf
                ? (256 + glBinding)
                : (atomicCounterDirectBufferBase + glBinding);
            compiler.add_msl_resource_binding(binding);
        }

        // Sprint 8 B Cluster F F1 Day 9 (CKPT81): unified sequential
        // allocator across sampled + storage images. Both occupy the
        // same Metal texture slot pool per stage; on Apple Silicon
        // outside argument-buffer mode, that pool is capped at 31 per
        // stage. CKPT77 fixed sampled images by collapsing GL bindings
        // 0..47 into [0, sampled_count). CKPT81 extends the same shape
        // to storage images: they're allocated AFTER the sampled
        // images at `nextSampledSlot..` rather than from the global
        // `storageImageBase=48` (which sat past Metal's 31-texture
        // limit and silently failed pipeline build, mirroring CKPT76's
        // sampled-binding-at-39 diagnostic, this time for image
        // uniforms).
        //
        // Apple-Silicon-31-resource-cap-cluster pattern, 3rd instance
        // (CKPT58 vertex attrs + CKPT76 sampled textures + CKPT81
        // storage images). The pool partition `sampled at 0..47,
        // storage at 48..55` was correct for the GL-spec advertised
        // limits but wrong for the underlying Metal hardware cap.
        std::uint32_t unifiedNextTextureSlot = bindings.textureBase;
        struct StorageImageAccessFixup {
            std::uint32_t metalSlot = 0;
            bool argumentBufferId = false;
            bool nonWritable = false;
            bool nonReadable = false;
            // The image's SPIR-V id, its element count, and whether its
            // declaration stays read_write whatever the count of read_write
            // textures below (set for the direct-binding images).
            std::uint32_t id = 0;
            std::uint32_t elements = 1;
            bool keepsReadWrite = true;
        };
        std::vector<StorageImageAccessFixup> storageImageAccessFixups;
        std::vector<std::uint32_t> cubeStorageImageSlots;
        std::vector<std::uint32_t> cubeArrayStorageImageSlots;
        std::vector<std::uint32_t> multisampleStorageImageSlots;
        std::vector<std::uint32_t> multisampleStorageImageArraySlots;

        // Remap sampled images (combined image samplers).
        //
        // Step 7-2: with argument_buffers enabled, Image and Sampler
        // halves of each SampledImage must land at DISTINCT argument-
        // buffer `[[id(N)]]` slots — SPIRV-Cross treats equal indices
        // as descriptor aliasing, which trips its fixup_hooks lambda
        // with a zero `overlapping_var_id` → Variant::get<SPIRVariable>
        // at spirv_common.hpp:1644 throws "nullptr". The argbuf branch
        // gives image and sampler separate id ranges (2*glBinding and
        // 2*glBinding + 1).
        //
        // Sprint 8 B Cluster F F1 Day 5 (CKPT77): in the direct-binding
        // path, allocate Metal texture/sampler slots SEQUENTIALLY in
        // glBinding-sorted order — NOT `textureBase + glBinding`
        // directly. GL advertises GL_MAX_TEXTURE_IMAGE_UNITS = 48 and
        // CTS layout_binding tests legally declare
        // `layout(binding=39) uniform sampler2D s;` (and binding values
        // up to 47 across binding_array_size sub-tests). However Apple
        // Silicon Metal silently fails pipeline state build when MSL
        // declares `[[texture(N)]]` for N >= 31 in the fragment stage
        // outside argument-buffer mode — `newRenderPipelineState…`
        // returns nil, the draw is queued against a non-bound pipeline,
        // no fragment runs, and the framebuffer stays at clear color.
        // This shape was diagnosed in CKPT76 via the APPGL_LOG_LB
        // trace: glUnit=39, metalSlot=39, texture pointer non-null,
        // but rendered pixel = (0,0,0,1) instead of the expected
        // green texture (0,1,0,1). The MSL dump showed
        // `[[texture(39)]]` emitted directly from GL binding 39.
        //
        // Sequential allocation collapses the [0..47] GL binding range
        // into the dense [0..N) Metal slot range where N is the count
        // of sampled images actually used in the program — typically
        // 1..16 for cluster F tests, well inside Metal's 31-texture
        // budget. The runtime-side resolver still uses the original
        // `glBinding` for the GL texture-unit lookup (via the GL
        // sampler uniform value), and `metalBinding` for the Metal
        // slot. Reflection mirrors the same sort + sequential index so
        // dispatch-time `setFragmentTexture(tex, atIndex:metalBinding)`
        // lines up with the MSL `[[texture(metalBinding)]]` slot.
        //
        // Sampler arrays (`uniform sampler2D arr[N]`) consume N
        // consecutive Metal slots — the runtime adds `arrayElement` to
        // `metalBinding` when binding each element (see
        // GLContext.mm::resolveStage). Sequential allocator must
        // advance `nextSlot` by the array size per entry so the next
        // sampler doesn't collide with arr[N-1].
        //
        // Argument-buffer mode is unchanged (uses distinct
        // 2*glBinding / 2*glBinding+1 ranges inside spvDescriptorSetBuffer0
        // — argbuf programs sit on the deferred path and aren't part
        // of the current cluster F failure mode).
        {
            struct SampledRef {
                std::uint32_t glBinding;
                std::uint32_t id;
                std::uint32_t arraySize;  // 1 for scalar, N for `samplerXX arr[N]`
                spirv_cross::Resource* res;
            };
            std::vector<SampledRef> sortedSampled;
            for (auto& img : resources.sampled_images) {
                if (isBindlessDescriptorTable(compiler, img)) {
                    continue;  // bound by the draw (below)
                }
                SampledRef r;
                r.glBinding = compiler.get_decoration(img.id, spv::DecorationBinding);
                r.id = img.id;
                const auto& imgType = compiler.get_type(img.type_id);
                // Every dimension counts: an array of arrays of resources is
                // one flattened array on the Metal side.
                r.arraySize = appglResourceArrayElementCount(compiler, imgType);
                r.res = &img;
                sortedSampled.push_back(r);
            }
            std::sort(sortedSampled.begin(), sortedSampled.end(),
                      [](const SampledRef& a, const SampledRef& b) {
                          if (a.glBinding != b.glBinding) return a.glBinding < b.glBinding;
                          return a.id < b.id;
                      });
            for (std::size_t i = 0; i < sortedSampled.size(); ++i) {
                auto& entry = sortedSampled[i];
                spirv_cross::MSLResourceBinding binding;
                binding.stage = compiler.get_execution_model();
                binding.desc_set = compiler.get_decoration(entry.res->id, spv::DecorationDescriptorSet);
                if (useArgBuf) {
                    binding.binding = entry.glBinding;
                    binding.msl_texture = bindings.textureBase + 2 * entry.glBinding;
                    binding.msl_sampler = bindings.samplerBase + 2 * entry.glBinding + 1;
                } else {
                    // GLSL sampler uniforms without layout(binding=N)
                    // can share DecorationBinding=0. SPIRV-Cross keys
                    // add_msl_resource_binding on (stage,set,binding),
                    // so make the direct-Metal key unique while
                    // reflection preserves the original GL binding for
                    // runtime sampler-unit lookup.
                    const auto syntheticBinding = static_cast<std::uint32_t>(i);
                    compiler.set_decoration(entry.id, spv::DecorationBinding,
                                            syntheticBinding);
                    binding.binding = syntheticBinding;
                    binding.msl_texture = unifiedNextTextureSlot;
                    binding.msl_sampler = unifiedNextTextureSlot;
                    unifiedNextTextureSlot += entry.arraySize;
                }
                compiler.add_msl_resource_binding(binding);
            }
        }

        // Remap storage images (imageLoad/imageStore — GL `image2D` etc.).
        // These map to MSL `texture2d<T, access::read|write|read_write>`
        // and share Metal's single per-stage texture slot pool with
        // sampled images. Three independent collision concerns drive
        // the layout here:
        //
        //  (i) GL's sampler-uniform and image-uniform binding spaces
        //      are INDEPENDENT — a shader can legally declare both
        //      `layout(binding=0) uniform sampler2D s;` AND
        //      `layout(binding=0) uniform image2D i;` and the two
        //      units refer to different GL state. Metal has a single
        //      texture slot pool so we partition it: sampled at
        //      `textureBase..+47` (matches GL_MAX_TEXTURE_IMAGE_UNITS
        //      = 48 in caps) and storage at
        //      `storageImageBase..+7` (GL_MAX_IMAGE_UNITS = 8).
        //
        // (ii) Two storage-image uniforms can land with the same
        //      glBinding — e.g. `layout(rgba8) uniform image2D a;`
        //      and `layout(rgba8) uniform image2D b;`, both with no
        //      explicit binding, both taking SPIR-V
        //      DecorationBinding=0 from glslang. GL 4.6 §7.6 lets the
        //      app then call `glUniform1i(locA, 0)` and
        //      `glUniform1i(locB, 1)` to route them to distinct image
        //      units at runtime. Metal requires distinct per-resource
        //      slot indices, so we allocate SEQUENTIALLY from the
        //      storage-image range in glBinding-sorted order —
        //      mirroring how SSBOs are packed (see above) — and the
        //      reflection-side mirror uses the same ordering so
        //      dispatch-time binding resolution lines up.
        //
        // (iii) SPIRV-Cross's `add_msl_resource_binding` keys its
        //       table on `(stage, desc_set, binding)`. Both sampler
        //       and storage image arrive with desc_set=0 and the
        //       same glBinding, so two writes to the same triple
        //       silently overwrite each other. Fix: reassign storage
        //       images' `DecorationDescriptorSet` to 2 (unused —
        //       UBOs already sit at set=1) in direct-binding mode.
        //       Argument-buffer mode keeps set=0, but still assigns a
        //       unique synthetic binding and dense `[[id(N)]]` in the
        //       storage-image range so same-glBinding image uniforms
        //       do not collapse to one argument-buffer field.
        //
        // Reflection (in reflect() below) mirrors the sort and the
        // sequential `metalBinding = storageImageBase + seq`
        // assignment, while keeping the original glBinding for the
        // runtime-side glUniform1i lookup — that field drives the
        // GL image-unit → texture resolution in dispatchCompute /
        // resolveImageBindings.
        //
        // KHR-GL46.compute_shader.copy-image and resource-image also
        // rely on the GL-side bind routing to read a sampled binding
        // back into an image binding at draw time — that still works
        // because the routing happens via distinct reflection lists
        // (sampledTextures vs storageImages) with distinct metalSlot
        // values.
        {
            // Filter out declared-but-unused storage images to match
            // what reflect() does. SPIRV-Cross's dead-code pass elides
            // inactive images from the emitted MSL, so including them
            // in the sequential index allocation here would make
            // active images land at different msl_texture slots than
            // reflection expects — reflection also filters by
            // `get_active_interface_variables()`. Mirror that filter
            // so both sides agree on the seq→slot mapping.
            const auto activeVarsForImages = compiler.get_active_interface_variables();
            const StorageImageAccessVariables storageImageUses =
                storageImageAccessVariables(spirv, wordCount, resources.storage_images);
            struct StorageImgRef {
                std::uint32_t glBinding;
                std::uint32_t id;
                std::uint32_t arraySize;
                bool nonWritable;
                bool nonReadable;
                bool cube = false;
                bool cubeArray = false;
                bool multisample = false;
                bool multisampleArray = false;
            };
            std::vector<StorageImgRef> sortedStorageImages;
            for (auto& img : resources.storage_images) {
                if (activeVarsForImages.find(img.id) == activeVarsForImages.end())
                    continue;
                if (isBindlessDescriptorTable(compiler, img))
                    continue;  // bound by the draw (below)
                StorageImgRef r;
                r.glBinding = compiler.get_decoration(img.id, spv::DecorationBinding);
                r.id = img.id;
                const auto& imgType = compiler.get_type(img.type_id);
                // Every dimension counts: an array of arrays of resources is
                // one flattened array on the Metal side.
                r.arraySize = appglResourceArrayElementCount(compiler, imgType);
                const auto& baseType = compiler.get_type(img.base_type_id);
                const auto& imageType =
                    imgType.basetype == spirv_cross::SPIRType::Image
                        ? imgType : baseType;
                r.cube =
                    imageType.basetype == spirv_cross::SPIRType::Image &&
                    imageType.image.dim == spv::DimCube &&
                    !imageType.image.arrayed &&
                    !imageType.image.ms;
                r.cubeArray =
                    imageType.basetype == spirv_cross::SPIRType::Image &&
                    imageType.image.dim == spv::DimCube &&
                    imageType.image.arrayed &&
                    !imageType.image.ms;
                r.multisampleArray =
                    imageType.basetype == spirv_cross::SPIRType::Image &&
                    imageType.image.dim == spv::Dim2D &&
                    imageType.image.ms &&
                    imageType.image.arrayed;
                r.multisample =
                    imageType.basetype == spirv_cross::SPIRType::Image &&
                    imageType.image.dim == spv::Dim2D &&
                    imageType.image.ms;
                r.nonWritable = compiler.has_decoration(img.id, spv::DecorationNonWritable);
                r.nonReadable = compiler.has_decoration(img.id, spv::DecorationNonReadable);
                sortedStorageImages.push_back(r);
            }
            std::sort(sortedStorageImages.begin(), sortedStorageImages.end(),
                      [](const StorageImgRef& a, const StorageImgRef& b) {
                          if (a.glBinding != b.glBinding) return a.glBinding < b.glBinding;
                          return a.id < b.id;
                      });
            std::uint32_t nextArgBufStorageImageSlot = 0;
            for (std::size_t i = 0; i < sortedStorageImages.size(); ++i) {
                const auto& entry = sortedStorageImages[i];
                spirv_cross::MSLResourceBinding binding;
                binding.stage = compiler.get_execution_model();
                if (useArgBuf) {
                    // Argument-buffer mode still shares one set-0
                    // id-space, but multiple image uniforms can have the
                    // same original GL binding and be routed later via
                    // glUniform1i. Give SPIRV-Cross a unique binding key
                    // and assign a dense id in the storage-image range
                    // while reflection keeps the original glBinding for
                    // runtime image-unit lookup.
                    const std::uint32_t syntheticBinding =
                        static_cast<std::uint32_t>(i);
                    compiler.set_decoration(entry.id,
                        spv::DecorationDescriptorSet, 0);
                    compiler.set_decoration(entry.id,
                        spv::DecorationBinding, syntheticBinding);
                    binding.desc_set = 0;
                    binding.binding = syntheticBinding;
                    binding.msl_texture = 128 + nextArgBufStorageImageSlot;
                    binding.msl_buffer =
                        bindings.storageImageAtomicBufferBase + static_cast<std::uint32_t>(i);
                    // SPIRV-Cross takes an argument-buffer member's array
                    // size from this count: an array of images is declared
                    // with its element count, its elements at consecutive
                    // ids from msl_texture (the draw and dispatch binders
                    // encode element e at msl_texture + e). With no count it
                    // is declared as an unsized descriptor array that its
                    // own element accesses do not match.
                    binding.count = std::max<std::uint32_t>(entry.arraySize, 1u);
                    nextArgBufStorageImageSlot += std::max<std::uint32_t>(
                        entry.arraySize, 1u);
                    if (isGraphicsStage ||
                        execModel == spv::ExecutionModelGLCompute ||
                        execModel == spv::ExecutionModelTaskEXT ||
                        execModel == spv::ExecutionModelMeshEXT) {
                        storageImageAccessFixups.push_back({
                            binding.msl_texture, true,
                            entry.nonWritable, entry.nonReadable});
                    }
                    if (entry.cubeArray) {
                        cubeArrayStorageImageSlots.push_back(binding.msl_texture);
                    }
                    if (entry.cube) {
                        cubeStorageImageSlots.push_back(binding.msl_texture);
                    }
                    if (entry.multisample) {
                        multisampleStorageImageSlots.push_back(binding.msl_texture);
                    }
                    if (entry.multisampleArray) {
                        multisampleStorageImageArraySlots.push_back(binding.msl_texture);
                    }
                } else {
                    constexpr std::uint32_t kStorageImageDescSet = 2;
                    // Override both the descriptor-set AND the
                    // binding so the (stage, set, binding) triple is
                    // unique per image uniform even when multiple
                    // images came in with the same glBinding. The
                    // overridden binding is a SEQUENTIAL index into
                    // the sorted order, so reflection can reproduce
                    // it deterministically.
                    compiler.set_decoration(entry.id,
                        spv::DecorationDescriptorSet, kStorageImageDescSet);
                    compiler.set_decoration(entry.id,
                        spv::DecorationBinding, static_cast<std::uint32_t>(i));
                    binding.desc_set = kStorageImageDescSet;
                    binding.binding = static_cast<std::uint32_t>(i);
                    // CKPT81: allocate after the sampled-image
                    // sequential pool, not from the legacy
                    // `storageImageBase=48` constant. Same pool as
                    // sampled (Metal has one texture slot pool per
                    // stage), capped at 31 on Apple Silicon outside
                    // argbuf mode. Reflection mirrors below.
                    binding.msl_texture = unifiedNextTextureSlot;
                    binding.msl_buffer =
                        bindings.storageImageAtomicBufferBase + static_cast<std::uint32_t>(i);
                    // An array of image uniforms is one Metal argument whose
                    // elements take consecutive texture slots from its first
                    // slot (the draw and dispatch binders bind element e at
                    // the first slot + e). The next image starts after the
                    // last element: two arguments that claim one slot make
                    // the Metal compiler refuse the function.
                    unifiedNextTextureSlot +=
                        std::max<std::uint32_t>(entry.arraySize, 1u);
                    if (isGraphicsStage ||
                        execModel == spv::ExecutionModelGLCompute ||
                        execModel == spv::ExecutionModelTaskEXT ||
                        execModel == spv::ExecutionModelMeshEXT) {
                        StorageImageAccessFixup fixup;
                        fixup.metalSlot = binding.msl_texture;
                        fixup.argumentBufferId = false;
                        fixup.nonWritable = entry.nonWritable;
                        fixup.nonReadable = entry.nonReadable;
                        fixup.id = entry.id;
                        fixup.elements =
                            std::max<std::uint32_t>(entry.arraySize, 1u);
                        fixup.keepsReadWrite =
                            entry.multisample || entry.multisampleArray ||
                            compiler.has_decoration(entry.id, spv::DecorationCoherent) ||
                            compiler.has_decoration(entry.id, spv::DecorationVolatile) ||
                            storageImageUses.writes.count(entry.id) != 0 ||
                            storageImageUses.atomics.count(entry.id) != 0 ||
                            storageImageUses.passed.count(entry.id) != 0;
                        storageImageAccessFixups.push_back(fixup);
                    }
                    if (entry.cubeArray) {
                        cubeArrayStorageImageSlots.push_back(binding.msl_texture);
                    }
                    if (entry.cube) {
                        cubeStorageImageSlots.push_back(binding.msl_texture);
                    }
                    if (entry.multisample) {
                        multisampleStorageImageSlots.push_back(binding.msl_texture);
                    }
                    if (entry.multisampleArray) {
                        multisampleStorageImageArraySlots.push_back(binding.msl_texture);
                    }
                }
                compiler.add_msl_resource_binding(binding);
            }
        }

        const std::unordered_set<std::string> textureBufferResourceNames =
            collectTextureBufferResourceNames(compiler, resources);
        const std::unordered_set<std::string> rectangleDepthNames =
            collectRectangleDepthResourceNames(compiler, resources);
        const std::unordered_set<std::string> depthResourceNames =
            collectDepthResourceNames(compiler, resources);
        // GL_ARB_bindless_texture: a lookup through a sampler value indexes a
        // descriptor table (an unsized array of combined image samplers),
        // which Metal takes as a buffer of resource ids with tier-2 argument
        // buffers: one buffer argument for the textures and one for the
        // sampler states, at slots chosen once the text is final. A lookup
        // through an image value indexes a table of storage images: one
        // buffer argument of resource ids. The draw binds them on the vertex
        // and fragment functions of the translated route; a table in any
        // other stage or form of a stage, and a table of an image type no
        // table is drawn for (cube, buffer, one-dimensional and multisample
        // images), is refused here with the reason.
        std::vector<std::uint32_t> bindlessTableSentinels;
        {
            std::vector<const spirv_cross::Resource*> samplerTables;
            std::vector<const spirv_cross::Resource*> imageTables;
            for (const auto& img : resources.sampled_images) {
                if (isBindlessDescriptorTable(compiler, img)) {
                    samplerTables.push_back(&img);
                }
            }
            for (const auto& img : resources.storage_images) {
                if (isBindlessDescriptorTable(compiler, img)) {
                    imageTables.push_back(&img);
                }
            }
            if (!samplerTables.empty() || !imageTables.empty()) {
                const bool tableStage =
                    isFragment ||
                    (isVertex && !mslOpts.vertex_for_tessellation &&
                     !options.forceVertexForTessellation &&
                     !options.forceTessellation);
                const bool imageTableStage =
                    tableStage || execModel == spv::ExecutionModelGLCompute;
                std::string tableRefusal;
                if (!samplerTables.empty() && !tableStage) {
                    tableRefusal = "a lookup through a sampler value is drawn only by "
                                   "the vertex and fragment functions of a draw";
                } else if (!imageTables.empty() && !imageTableStage) {
                    tableRefusal = "a lookup through an image value is not drawn in this stage";
                }
                for (const spirv_cross::Resource* table : imageTables) {
                    // appgl_bt_i<dim>[Array][MS]_<type>_<access>
                    const std::string tableName =
                        !table->name.empty() ? table->name : compiler.get_name(table->id);
                    const std::string imageForm =
                        tableName.size() > 10 ? tableName.substr(10) : std::string();
                    const bool drawnType =
                        (imageForm.rfind("2D", 0) == 0 || imageForm.rfind("3D", 0) == 0 ||
                         imageForm.rfind("Rect", 0) == 0) &&
                        imageForm.find("MS_") == std::string::npos;
                    if (tableRefusal.empty() && !drawnType) {
                        tableRefusal = "a lookup through an image value of this image type is not drawn";
                    }
                }
                if (!tableRefusal.empty()) {
                    if (log != nullptr) {
                        *log = tableRefusal;
                    }
                    return {};
                }
                auto tableOptions = compiler.get_msl_options();
                tableOptions.argument_buffers_tier =
                    spirv_cross::CompilerMSL::Options::ArgumentBuffersTier::Tier2;
                compiler.set_msl_options(tableOptions);
                if (useArgBuf) {
                    compiler.add_discrete_descriptor_set(7);
                }
                std::uint32_t sentinel = kBindlessTableSentinelSlot;
                for (const spirv_cross::Resource* table : samplerTables) {
                    spirv_cross::MSLResourceBinding binding;
                    binding.stage = compiler.get_execution_model();
                    binding.desc_set = 7;
                    binding.binding =
                        compiler.get_decoration(table->id, spv::DecorationBinding);
                    binding.msl_buffer = sentinel;
                    binding.msl_texture = sentinel;
                    binding.msl_sampler = sentinel + 1u;
                    compiler.add_msl_resource_binding(binding);
                    bindlessTableSentinels.push_back(sentinel);
                    bindlessTableSentinels.push_back(sentinel + 1u);
                    sentinel += 2u;
                }
                for (const spirv_cross::Resource* table : imageTables) {
                    spirv_cross::MSLResourceBinding binding;
                    binding.stage = compiler.get_execution_model();
                    binding.desc_set = 7;
                    binding.binding =
                        compiler.get_decoration(table->id, spv::DecorationBinding);
                    binding.msl_buffer = sentinel;
                    binding.msl_texture = sentinel;
                    binding.msl_sampler = sentinel + 1u;
                    compiler.add_msl_resource_binding(binding);
                    bindlessTableSentinels.push_back(sentinel);
                    sentinel += 2u;
                }
            }
        }
        std::string msl = compiler.compile();
        if (vertexBroadcastsToViews) {
            // The view mask has a fixed buffer slot. A stage whose own
            // buffers reach that slot would declare it twice and the
            // function would not compile, so such a stage keeps the
            // single-view form it had.
            const std::string viewMaskSlot = "[[buffer(" +
                std::to_string(mslOpts.view_mask_buffer_index) + ")]]";
            const std::size_t first = msl.find(viewMaskSlot);
            if (first != std::string::npos &&
                msl.find(viewMaskSlot, first + viewMaskSlot.size()) !=
                    std::string::npos) {
                TranslatorOptions singleView = options;
                singleView.vertexBroadcastsToViews = false;
                return spirvToMSL(spirv, wordCount, bindings, log, singleView);
            }
        }
        if (options.viewIndexFromViewMask && mslOpts.multiview) {
            // The view mask of a mesh pipeline stage has a fixed buffer slot.
            // A stage whose own buffers reach that slot would declare it twice
            // and the function would not compile: it is refused with the
            // reason instead.
            const std::string viewMaskSlot = "[[buffer(" +
                std::to_string(mslOpts.view_mask_buffer_index) + ")]]";
            const std::size_t first = msl.find(viewMaskSlot);
            if (first != std::string::npos &&
                msl.find(viewMaskSlot, first + viewMaskSlot.size()) !=
                    std::string::npos) {
                if (log != nullptr) {
                    *log = "the stage reads gl_ViewID_OVR, whose view mask takes "
                           "buffer slot " +
                           std::to_string(mslOpts.view_mask_buffer_index) +
                           ", and the stage's own buffers reach that slot";
                }
                return {};
            }
        }

        if (!useArgBuf) {
            // Metal direct bindings expose 16 sampler-state slots. Texture
            // arrays can span higher slots, so oversized GLSL sampler arrays
            // keep their per-element texture array and share the first sampler.
            (void)collapseOversizedDirectSamplerArrays(msl);
        }
        (void)rewriteVectorImageAtomicBufferSubscripts(msl);
        (void)rewriteTexelBufferImageAtomicReads(msl);
        // Object and mesh functions take the compute stage's buffer slots
        // (makeMeshStageBindingMap), so their texel buffer sizes go where a
        // kernel's do.
        const std::uint32_t textureBufferSizeSlot =
            (execModel == spv::ExecutionModelGLCompute ||
             execModel == spv::ExecutionModelTaskEXT ||
             execModel == spv::ExecutionModelMeshEXT)
                ? kTextureBufferSizesComputeBufferSlot
                : kTextureBufferSizesGraphicsBufferSlot;
        (void)injectTextureBufferSizeSidecar(
            msl, textureBufferResourceNames, textureBufferSizeSlot);
        (void)fixUnsafeArrayDoubleIndex(msl);

        if (isVertex && mslOpts.appgl_fp64_emulation) {
            (void)lowerFp64VertexStageInputs(msl);
            (void)rewriteVertexFp64StageOutputTransport(
                msl, options.fp64VaryingsReachFragmentDirectly);
        }
        if (isVertex) {
            std::string matrixArrayRewriteReason;
            if (!rewriteVertexMatrixArrayInputs(
                    msl,
                    compiler,
                    resources,
                    mslOpts.appgl_fp64_emulation,
                    &matrixArrayRewriteReason)) {
                if (log != nullptr) {
                    *log = matrixArrayRewriteReason;
                }
                return {};
            }
        }
        if (isVertex) {
            (void)injectPrimitiveFragmentShadingRateCombiner(msl);
            (void)adjustVertexInstanceIDForMetalBaseInstance(msl);
        }
        if (isVertex && options.enableClipControlYSignFixup) {
            (void)injectClipControlYSignFixup(
                msl, options.clipControlYSignFixupWithClipDistances);
        }

        if (isFragment && mslOpts.appgl_fp64_emulation) {
            (void)rewriteFragmentFp64StageInputTransport(
                msl, options.fp64VaryingsReachFragmentDirectly);
        }
        if (mslOpts.appgl_fp64_emulation) {
            (void)rewritePackedFp64DefaultUniforms(msl);
            (void)injectFp64FractOverloads(msl);
        }
        if (isFragment) {
            // Sprint 18 Bank D-3 (`textures_bind_unit`): SPIRV-Cross
            // maps GLSL gl_FragCoord to Metal's top-left
            // `[[position]]`. For OpenGL's default LOWER_LEFT
            // convention, flip the fragment-side built-in through a
            // tiny per-draw buffer(15) payload. This is deliberately
            // separate from the 5930a4d/c196254 FBO readback
            // orientation markers: readback already unflips the
            // rendered renderbuffer; the shader's texelFetch coordinate
            // must be GL-space before the write happens.
            const auto& execModes = compiler.get_execution_mode_bitset();
            const bool originUpperLeft =
                options.fragmentCoordOriginFromModule
                    ? execModes.get(spv::ExecutionModeOriginUpperLeft)
                    : options.fragmentCoordOriginUpperLeft;
            const bool pixelCenterInteger =
                execModes.get(spv::ExecutionModePixelCenterInteger);
            if (!originUpperLeft) {
                (void)injectFragmentCoordYFixup(msl, pixelCenterInteger);
            }
            // Y-flip rider: the pixel-centre bias that rides on the
            // coordinate. Deliberately OUTSIDE the originUpperLeft gate --
            // pixel_center_integer is orthogonal to which way the rows run.
            if (pixelCenterInteger) {
                (void)injectFragmentPixelCenterIntegerXFixup(msl);
            }
            // Compare coordinate control also owns nonseamless cube
            // clamping, so it must be present for UPPER_LEFT shaders even
            // though their 2D Y-flip flag stays clear.
            (void)injectDepthCompareControl(msl, rectangleDepthNames,
                                            depthResourceNames, true);
            (void)rewriteFragmentSamplePositionYForGL(msl);
            (void)rewriteFragmentInterpolateAtOffsetYForGL(msl);
            // Y-flip rider: the derivative of a flipped coordinate.
            (void)rewriteFragmentDerivativeYForGL(msl);
        }
        // A vertex function's comparisons take the same control (GL 4.6
        // core section 8.23.1 is the same in every stage): a depth texture
        // drawn with the lower-left origin, the reference against a
        // fixed-point format, the texture's level-of-detail bias, the
        // depth texture mode and the gathers. A vertex stage written as a
        // kernel that writes its outputs to a buffer (the Metal tessellation
        // route's) is left as it is: that route binds no record of the
        // stage's textures.
        if (isVertex && !mslOpts.vertex_for_tessellation) {
            (void)injectDepthCompareControl(msl, rectangleDepthNames,
                                            depthResourceNames, false);
        }

        // SSBO block arrays are lowered through argument buffers when
        // storage buffers are present. SPIRV-Cross emits these as
        // `[1] /* unsized array hack */` inside the argument-buffer struct,
        // but GL block arrays bind consecutive SSBO slots and the generated
        // MSL indexes the full declared range. Patch the argument-buffer
        // member declaration to the reflected fixed array size so indices
        // beyond zero reach the slots populated by resolveSSBOBindings().
        if (useArgBuf) {
            auto replaceAll = [](std::string& text,
                                 const std::string& needle,
                                 const std::string& replacement) {
                std::size_t pos = 0;
                while ((pos = text.find(needle, pos)) != std::string::npos) {
                    text.replace(pos, needle.size(), replacement);
                    pos += replacement.size();
                }
            };
            for (auto& ssbo : resources.storage_buffers) {
                if (isAtomicCounterStorageBuffer(ssbo)) continue;
                const auto& varType = compiler.get_type(ssbo.type_id);
                if (varType.array.empty() || varType.array[0] <= 1) {
                    continue;
                }
                const std::uint32_t glBinding =
                    compiler.get_decoration(ssbo.id, spv::DecorationBinding);
                const std::string attr =
                    "[[id(" + std::to_string(192 + glBinding) + ")]]";
                replaceAll(msl,
                    attr + "[1] /* unsized array hack */",
                    attr + "[" + std::to_string(varType.array[0]) + "]");
            }

            // Function parameters that take an argument-buffer member array
            // by reference can keep SPIRV-Cross's `[0]` size even after the
            // field declaration is widened above. Repair those references by
            // reading the emitted field name and array size directly.
            std::size_t pos = 0;
            while ((pos = msl.find("[[id(", pos)) != std::string::npos) {
                const std::size_t lineEnd = msl.find('\n', pos);
                const std::size_t effectiveLineEnd =
                    lineEnd == std::string::npos ? msl.size() : lineEnd;
                const std::size_t attrEnd = msl.find("]]", pos);
                if (attrEnd == std::string::npos ||
                    attrEnd + 2 >= effectiveLineEnd ||
                    msl[attrEnd + 2] != '[') {
                    pos += 5;
                    continue;
                }

                const std::size_t arrayOpen = attrEnd + 2;
                const std::size_t arrayClose =
                    msl.find(']', arrayOpen + 1);
                if (arrayClose == std::string::npos ||
                    arrayClose > effectiveLineEnd) {
                    pos = arrayOpen + 1;
                    continue;
                }

                std::uint32_t arraySize = 0;
                bool digitsOnly = true;
                for (std::size_t i = arrayOpen + 1; i < arrayClose; ++i) {
                    const unsigned char c =
                        static_cast<unsigned char>(msl[i]);
                    if (!std::isdigit(c)) {
                        digitsOnly = false;
                        break;
                    }
                    arraySize = arraySize * 10u +
                        static_cast<std::uint32_t>(msl[i] - '0');
                }
                if (!digitsOnly || arraySize <= 1) {
                    pos = arrayClose + 1;
                    continue;
                }

                std::size_t nameEnd = pos;
                while (nameEnd > 0) {
                    const unsigned char c =
                        static_cast<unsigned char>(msl[nameEnd - 1]);
                    if (!std::isspace(c)) break;
                    --nameEnd;
                }
                std::size_t nameBegin = nameEnd;
                while (nameBegin > 0) {
                    const unsigned char c =
                        static_cast<unsigned char>(msl[nameBegin - 1]);
                    if (!(std::isalnum(c) || c == '_')) break;
                    --nameBegin;
                }
                if (nameBegin == nameEnd) {
                    pos = arrayClose + 1;
                    continue;
                }

                const std::string name =
                    msl.substr(nameBegin, nameEnd - nameBegin);
                replaceAll(msl,
                    "(&" + name + ")[0]",
                    "(&" + name + ")[" + std::to_string(arraySize) + "]");
                pos = arrayClose + 1;
            }
        }

        // Sprint 18 Item 42 / shader_image_load_store: storage-image MSL
        // post-process, matching the established R3B padded-array and
        // R-argbuf spvBufferSizeConstants rewrite pattern. GL image
        // memory qualifiers are lowered to SPIR-V decorations:
        //   readonly  => NonWritable => Metal access::read
        //   writeonly => NonReadable => Metal access::write
        // SPIRV-Cross's AppGL fork intentionally emits read_write for
        // readonly storage images to keep reflection conservative, but
        // direct Metal pipelines need the precise access qualifier:
        // graphics image-read paths otherwise return zero, and compute
        // shaders with many readonly images can exceed writable-texture
        // limits before dispatch. Object and mesh functions declare their
        // storage images the same way.
        if ((isGraphicsStage || execModel == spv::ExecutionModelGLCompute ||
             execModel == spv::ExecutionModelTaskEXT ||
             execModel == spv::ExecutionModelMeshEXT) &&
            !storageImageAccessFixups.empty()) {
            auto accessChar = [](char ch) {
                return (ch >= 'a' && ch <= 'z') ||
                       (ch >= 'A' && ch <= 'Z') ||
                       (ch >= '0' && ch <= '9') ||
                       ch == '_' || ch == ':';
            };
            auto setTextureAccess = [&](const StorageImageAccessFixup& fixup,
                                        const char* access) {
                std::vector<std::string> variableNames;
                std::unordered_set<std::string> variableNameSet;
                const std::string attr =
                    std::string("[[") +
                    (fixup.argumentBufferId ? "id(" : "texture(") +
                    std::to_string(fixup.metalSlot) + ")]]";
                const std::string replacement =
                    std::string("access::") + access;

                auto rememberVariableName = [&](std::size_t close,
                                                std::size_t limit) {
                    std::size_t nameStart = close + 1;
                    while (nameStart < limit &&
                           std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                        ++nameStart;
                    }
                    // An array of images, `array<texture2d<T, access::A>, N>
                    // name`: the name follows the array's closing bracket.
                    if (nameStart < limit && msl[nameStart] == ',') {
                        const std::size_t arrayClose = msl.find('>', nameStart);
                        if (arrayClose == std::string::npos || arrayClose >= limit) {
                            return;
                        }
                        nameStart = arrayClose + 1;
                        while (nameStart < limit &&
                               std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                            ++nameStart;
                        }
                    }
                    while (nameStart < limit && msl[nameStart] == '&') {
                        ++nameStart;
                        while (nameStart < limit &&
                               std::isspace(static_cast<unsigned char>(msl[nameStart]))) {
                            ++nameStart;
                        }
                    }
                    std::size_t nameEnd = nameStart;
                    while (nameEnd < limit && isIdentifierChar(msl[nameEnd])) {
                        ++nameEnd;
                    }
                    if (nameEnd <= nameStart) {
                        return;
                    }
                    const std::string variableName =
                        msl.substr(nameStart, nameEnd - nameStart);
                    if (variableNameSet.insert(variableName).second) {
                        variableNames.push_back(variableName);
                    }
                };

                auto applyTextureAccess = [&](std::size_t typePos,
                                              std::size_t close) {
                    const std::size_t accessPos = msl.find("access::", typePos);
                    if (accessPos != std::string::npos && accessPos < close) {
                        std::size_t accessEnd = accessPos;
                        while (accessEnd < close && accessChar(msl[accessEnd])) {
                            ++accessEnd;
                        }
                        const std::size_t oldAccessLen = accessEnd - accessPos;
                        msl.replace(accessPos, accessEnd - accessPos,
                                    replacement);
                        return
                            static_cast<std::ptrdiff_t>(replacement.size()) -
                            static_cast<std::ptrdiff_t>(oldAccessLen);
                    }
                    const std::string insertion =
                        std::string(", ") + replacement;
                    msl.insert(close, insertion);
                    return static_cast<std::ptrdiff_t>(insertion.size());
                };

                std::size_t search = 0;
                while ((search = msl.find(attr, search)) != std::string::npos) {
                    const std::size_t attrPos = search;
                    const std::size_t lineStart = msl.rfind('\n', search);
                    const std::size_t begin =
                        (lineStart == std::string::npos) ? 0 : lineStart + 1;
                    const std::size_t typePos = msl.rfind("texture", search);
                    if (typePos == std::string::npos || typePos < begin) {
                        search += attr.size();
                        continue;
                    }
                    const std::size_t close = msl.find('>', typePos);
                    if (close == std::string::npos || close >= search) {
                        search += attr.size();
                        continue;
                    }
                    rememberVariableName(close, search);
                    const auto delta = applyTextureAccess(typePos, close);
                    search = static_cast<std::size_t>(
                        static_cast<std::ptrdiff_t>(attrPos) + delta) +
                        attr.size();
                }

                // Compute subroutine lowering threads storage images through
                // helper signatures; keep those parameter types consistent
                // with the bound entry-point texture declaration.
                for (const auto& variableName : variableNames) {
                    std::size_t typePos = 0;
                    while ((typePos = msl.find("texture", typePos)) !=
                           std::string::npos) {
                        const std::size_t close = msl.find('>', typePos);
                        if (close == std::string::npos) {
                            break;
                        }
                        std::size_t nameStart = close + 1;
                        while (nameStart < msl.size() &&
                               std::isspace(static_cast<unsigned char>(
                                   msl[nameStart]))) {
                            ++nameStart;
                        }
                        // The same for a helper's array parameter.
                        if (nameStart < msl.size() && msl[nameStart] == ',') {
                            const std::size_t arrayClose =
                                msl.find('>', nameStart);
                            if (arrayClose != std::string::npos) {
                                nameStart = arrayClose + 1;
                                while (nameStart < msl.size() &&
                                       std::isspace(static_cast<unsigned char>(
                                           msl[nameStart]))) {
                                    ++nameStart;
                                }
                            }
                        }
                        while (nameStart < msl.size() &&
                               msl[nameStart] == '&') {
                            ++nameStart;
                            while (nameStart < msl.size() &&
                                   std::isspace(static_cast<unsigned char>(
                                       msl[nameStart]))) {
                                ++nameStart;
                            }
                        }
                        const std::size_t nameEnd =
                            nameStart + variableName.size();
                        if (nameEnd <= msl.size() &&
                            msl.compare(nameStart, variableName.size(),
                                        variableName) == 0 &&
                            (nameEnd == msl.size() ||
                             !isIdentifierChar(msl[nameEnd]))) {
                            const auto delta =
                                applyTextureAccess(typePos, close);
                            typePos = static_cast<std::size_t>(
                                static_cast<std::ptrdiff_t>(typePos) +
                                delta) + std::strlen("texture");
                        } else {
                            typePos += std::strlen("texture");
                        }
                    }
                }
            };

            // Metal admits at most eight read_write textures in one function:
            // the compiler refuses a function that declares more. The
            // shading language counts every image uniform of a stage against
            // the stage's image limit, read or written. While it compiles,
            // SPIRV-Cross marks an image the stage never writes NonWritable
            // and one it never reads NonReadable (declared access::write).
            // When the function would declare more than eight read_write
            // textures, each image the stage only reads is declared
            // access::read. An image the stage writes, addresses with an
            // atomic operation, hands to a function call, or declares
            // coherent or volatile keeps read_write (a coherent read observes
            // writes made by other invocations), as does a multisample
            // image, whose companion textures follow its declaration.
            constexpr std::uint32_t kMetalReadWriteTexturesPerFunction = 8;
            const auto declaredReadWrite =
                [&](const StorageImageAccessFixup& fixup) {
                    return !fixup.argumentBufferId &&
                           !fixup.nonWritable && !fixup.nonReadable &&
                           !compiler.has_decoration(fixup.id,
                                                    spv::DecorationNonReadable);
                };
            std::uint32_t readWriteTextures = 0;
            for (const auto& fixup : storageImageAccessFixups) {
                if (declaredReadWrite(fixup)) {
                    readWriteTextures += fixup.elements;
                }
            }
            if (readWriteTextures > kMetalReadWriteTexturesPerFunction) {
                for (auto& fixup : storageImageAccessFixups) {
                    if (declaredReadWrite(fixup) && !fixup.keepsReadWrite &&
                        compiler.has_decoration(fixup.id,
                                                spv::DecorationNonWritable)) {
                        fixup.nonWritable = true;
                    }
                }
            }

            for (const auto& fixup : storageImageAccessFixups) {
                if (fixup.nonWritable && !fixup.nonReadable) {
                    setTextureAccess(fixup, "read");
                } else if (fixup.nonReadable && !fixup.nonWritable) {
                    setTextureAccess(fixup, "write");
                }
            }
        }

        if (!resources.storage_images.empty()) {
            (void)retargetCubeStorageImagesAs2DArray(
                msl, cubeStorageImageSlots);
            (void)retargetCubeArrayStorageImagesAs2DArray(
                msl, cubeArrayStorageImageSlots);
            (void)rewriteMultisampleStorageImageWritesToSidecars(
                msl,
                multisampleStorageImageSlots,
                multisampleStorageImageArraySlots);
            (void)rewriteMultisampleStorageImageReadsFromSidecars(
                msl,
                multisampleStorageImageSlots,
                multisampleStorageImageArraySlots);
            (void)rewriteMultisampleStorageImageSampleQueries(
                msl, multisampleStorageImageSlots);
            (void)rewriteMultisampleStorageImageSampleQueries(
                msl, multisampleStorageImageArraySlots);
            (void)rewriteMultisampleStorageImageArraySizes(
                msl, multisampleStorageImageArraySlots);
            (void)rewriteAppglImageSamplesShimQueries(msl);
        }

        if (execModel == spv::ExecutionModelGLCompute ||
            execModel == spv::ExecutionModelFragment ||
            execModel == spv::ExecutionModelVertex) {
            (void)rewriteMultisampleSampledImageReads(msl);
        }
        (void)injectMultisampleSampledImageSidecars(msl);
        // The sidecar parameter is added to main0, but the read it feeds can
        // sit inside a helper — the vertex path reads through
        // `appgl_LegacyClipMain` — and an undeclared identifier there fails
        // the whole library, which is negative-cached and silently drops every
        // draw using the shader. Thread it the same way the storage sidecar
        // below already is.
        threadMainTextureParamsThroughHelpers(
            msl, "appgl_ms_sampled_sidecar_");
        (void)injectMultisampleStorageReadSidecars(msl);
        threadMainTextureParamsThroughHelpers(
            msl, "appgl_ms_storage_read_sidecar_");
        (void)injectSparseSampledImageSidecars(msl);
        (void)injectMultisampleStorageImageSampleCounts(msl);
        threadTextureReductionModesThroughHelpers(
            msl, "appgl_ms_storage_image_samples");
        (void)injectMultisampleStorageSparseResidencyTextures(msl);
        // The fork guards every multisample storage-image read, write and
        // atomic of a kernel on `appgl_ms_storage_sparse_<slot>` at the access
        // site. The parameter is injected into main0 only; an access inside a
        // helper (the piglit grid framework's `op()`) left the identifier
        // undeclared there, Metal refused the library, and the program linked
        // with no compute pipeline. Thread it like the two sidecars above.
        threadMainTextureParamsThroughHelpers(
            msl, "appgl_ms_storage_sparse_");

        // SPIRV-Cross lowers GLSL image coordinates as signed integer
        // temporaries (`int2`, `int3`), but Metal storage texture
        // read/write APIs require unsigned coordinates. Apple Metal's
        // compiler rejects `texture2d.read(int2)` outright, leaving the
        // compute PSO null and graphics image reads returning the clear
        // path. Cast only coordinates used in storage texture accessors.
        if (!resources.storage_images.empty()) {
            fixStorageImageSignedCoordinateCasts(msl);
        }

        // Sprint 18 Item 32 candidate: GL storage-image side effects
        // survive `discard`, while Metal can suppress texture writes in
        // a fragment that terminates with `discard_fragment()`. CTS
        // shader_image_load_store.basic-allFormats-store uses exactly
        // this "imageStore then discard" shape with no color output.
        // For pure write-only fragment-void shaders, return normally
        // instead: no color is produced, but the image side effect is
        // preserved. Leave read+write copy shaders on the existing
        // discard path; CTS single-byte_data_alignment already depends
        // on that shape preserving both imageLoad and imageStore.
        if (isFragment &&
            msl.find("fragment void ") != std::string::npos &&
            msl.find("access::write") != std::string::npos &&
            msl.find("access::read") == std::string::npos) {
            // The discard checks mark the invocation in the same statement
            // (`gl_HelperInvocation = true, discard_fragment();`); a return
            // cannot stand in a comma expression, so that statement becomes
            // the return whole.
            const std::string markedDiscard =
                "gl_HelperInvocation = true, discard_fragment();";
            const std::string discard = "discard_fragment();";
            const std::string ret = "return;";
            std::size_t pos = 0;
            while ((pos = msl.find(markedDiscard, pos)) != std::string::npos) {
                msl.replace(pos, markedDiscard.size(), ret);
                pos += ret.size();
            }
            pos = 0;
            while ((pos = msl.find(discard, pos)) != std::string::npos) {
                msl.replace(pos, discard.size(), ret);
                pos += ret.size();
            }
        }

        // Sprint 18 Item42: graphics-stage argument buffers need SSBO
        // `.length()` / OpArrayLength sizes, but Metal's argument-buffer
        // encoding does not reliably surface SPIRV-Cross's
        // `spvBufferSizeConstants` pointer member for this shape. Keep
        // SSBO resources in the set-0 argbuf, but route the size sidecar
        // through a direct graphics buffer slot. Slot 30 is outside the
        // argbuf self-bindings (24/25) and the direct path is not active
        // for these SSBOs.
        if (useArgBuf &&
            (execModel == spv::ExecutionModelVertex ||
             execModel == spv::ExecutionModelFragment) &&
            msl.find("spvBufferSizeConstants") != std::string::npos) {
            auto replaceAll = [](std::string& text,
                                 const std::string& needle,
                                 const std::string& replacement) {
                std::size_t pos = 0;
                while ((pos = text.find(needle, pos)) != std::string::npos) {
                    text.replace(pos, needle.size(), replacement);
                    pos += replacement.size();
                }
            };
            replaceAll(msl,
                "spvBufferSizeConstants [[buffer(25)]]",
                "spvBufferSizeConstants [[buffer(30)]]");
            replaceAll(msl,
                "spvDescriptorSet0.spvBufferSizeConstants",
                "spvBufferSizeConstants");
        }

        // Runtime-sized array handling for SSBOs: SPIRV-Cross emits MSL
        // with `[65536]` for trailing `OpTypeRuntimeArray` members
        // (configured via backend.unsized_array_fallback_literal in the
        // patched third_party/SPIRV-Cross). The "1" default — which the
        // upstream MSL backend previously used — caused Apple GPUs to
        // silently drop `device T&` writes past index 0 under reference
        // semantics. Only actual runtime arrays get the large fallback;
        // fixed-size `[1]` members (e.g. `struct sC { uint3 mA[1]; };`)
        // keep their declared size because they take the `else if(size)`
        // branch in CompilerGLSL::to_array_size.
        {
            static constexpr const char* kPaddedArrayNeedle =
                "template <typename T, int stride>\n"
                "struct spvPaddedArrayElement { T data; char padding[stride - sizeof(T)]; };";
            static constexpr const char* kPaddedArrayReplacement =
                "template <typename T, int stride, bool hasPadding = (stride > sizeof(T))>\n"
                "struct spvPaddedArrayElement { T data; char padding[stride - sizeof(T)]; };\n"
                "\n"
                "template <typename T, int stride>\n"
                "struct spvPaddedArrayElement<T, stride, false> { T data; };";
            const std::size_t pos = msl.find(kPaddedArrayNeedle);
            if (pos != std::string::npos) {
                msl.replace(pos, std::strlen(kPaddedArrayNeedle), kPaddedArrayReplacement);
            }
        }

        // gl_ClipDistance / gl_CullDistance array-to-flattened rewrite:
        // SPIRV-Cross's MSL backend declares ClipDistance/CullDistance as
        // split individual `[[user(clipN)]]` / `[[user(cullN)]]` outputs
        // on `main0_out` (see CompilerMSL::entry_point_args around
        // BuiltInClipDistance/BuiltInCullDistance). But function-body
        // access chains like `out.gl_CullDistance[0] = ...` still
        // reference the unsplit array member that no longer exists on
        // the struct, causing MSL compilation to fail with:
        //   error: no member named 'gl_CullDistance' in 'main0_out'
        //
        // CTS KHR-GL46.cull_distance.* (201 tests) all trip on this.
        // Rewrite the literal access-chain pattern to the split name:
        //   out.gl_CullDistance[N] → out.gl_CullDistance_N
        //   out.gl_ClipDistance[N] → out.gl_ClipDistance_N
        // for N in [0..15] (gl_MaxCullDistances + gl_MaxClipDistances
        // are each 8 per GL spec, but grow the window to 16 so any
        // vendor extension or test that crosses the floor still matches).
        // Not in a mesh function: it keeps gl_CullDistance as an array member
        // of its per-vertex output block, which its copy to the mesh reads by
        // element, so there is no flattened member to rewrite to.
        if (execModel != spv::ExecutionModelMeshEXT) {
            std::string out;
            out.reserve(msl.size());
            const auto rewriteOne = [&out](const std::string& s, const char* arrayName) {
                std::string pattern = std::string(".") + arrayName + "[";
                std::size_t pos = 0;
                while (pos < s.size()) {
                    const std::size_t idx = s.find(pattern, pos);
                    if (idx == std::string::npos) {
                        out.append(s, pos, std::string::npos);
                        return;
                    }
                    out.append(s, pos, idx - pos);
                    // Parse the N in `[N]`.
                    const std::size_t numStart = idx + pattern.size();
                    std::size_t numEnd = numStart;
                    while (numEnd < s.size() && s[numEnd] >= '0' && s[numEnd] <= '9') ++numEnd;
                    if (numEnd == numStart || numEnd >= s.size() || s[numEnd] != ']') {
                        // Not a literal integer subscript — bail without rewriting this instance.
                        out.append(s, idx, pattern.size());
                        pos = idx + pattern.size();
                        continue;
                    }
                    out.append(".");
                    out.append(arrayName);
                    out.append("_");
                    out.append(s, numStart, numEnd - numStart);
                    pos = numEnd + 1;  // skip ']'
                }
            };
            rewriteOne(msl, "gl_CullDistance");
            msl = std::move(out);
            // Intentionally do NOT rewrite `gl_ClipDistance[N]`. Unlike
            // CullDistance, Metal has a hardware `[[clip_distance]]`
            // attribute which SPIRV-Cross emits on `main0_out` under the
            // exact unsplit name `gl_ClipDistance`. SPIRV-Cross's own
            // output *writes both* the split user-varying
            // (`out.gl_ClipDistance_N = EXPR;`) and the hardware copy-back
            // (`out.gl_ClipDistance[N] = out.gl_ClipDistance_N;`) in the
            // emitted function body. Rewriting the hardware write to
            // `out.gl_ClipDistance_N = out.gl_ClipDistance_N;` made it a
            // no-op, leaving the `[[clip_distance]]` array uninitialised —
            // Metal then read garbage (typically negative) and clipped
            // every pixel. That was the root cause of CTS
            // clip_distance.functional + cull_distance.functional_*
            // (~400 tests) all reporting "vertex unexpectedly clipped".
        }

        // [[point_size]] for point primitives is handled purely through
        // `MTLRenderPipelineDescriptor.inputPrimitiveTopology = Point`
        // — Metal defaults point_size to 1.0 in that mode when the VS
        // doesn't write it. A prior iteration of this file injected
        // `out.gl_PointSize = 1.0;` into every VS MSL body, but that
        // caused `AGXMetalG13X Error Domain Code=3: "Vertex shader
        // writes point size but inputPrimitiveTopology is
        // MTLPrimitiveTopologyClassTriangle"` for every triangle /
        // line draw in the suite (all `shaders.arrays.*`, many of
        // `pixelstoragemodes.*`, etc. — 4k+ regressions on sweep s17).
        // Removed unconditionally.

        // gl_CullDistance → [[clip_distance]] routing (vertex stages only).
        //
        // Metal has no `[[cull_distance]]` attribute. GL 4.6 §14.6.3 cull
        // semantics are per-primitive — "discard the whole primitive iff
        // ∃ channel i such that ALL vertices have cull_distance[i] < 0" —
        // and can only be exactly emulated through a compute pre-pass
        // that sees every vertex of a primitive before rasterization
        // (deferred). The pragmatic quick-fix is to route each cull
        // channel into an extra `[[clip_distance]]` slot, which gives
        // correct behaviour for two of three cases:
        //   - all-positive on a channel → primitive drawn (matches cull)
        //   - all-negative on a channel → primitive discarded (matches)
        //   - mixed-sign on a channel   → per-pixel clip instead of full
        //     draw. Over-clips on triangles/lines with mixed-sign cull
        //     channels. Exact for points (1-vertex primitives).
        //
        // SPIRV-Cross emits `gl_CullDistance_K [[user(cullK)]]` user
        // varyings for cull distances — they carry the value as plain
        // interpolated data but don't drive HW culling. We post-process:
        //   1. Count `gl_CullDistance_K` declarations in main0_out (M).
        //   2. Locate `float gl_ClipDistance [[clip_distance]] [N];` and
        //      resize to [N+M]. If absent (0-clip shader), insert with
        //      size [M].
        //   3. For each `out.gl_CullDistance_K = EXPR;` statement, append
        //      a sibling `out.gl_ClipDistance[N+K] = EXPR;` so the HW
        //      clip array sees the cull value.
        // Only applied to vertex shaders (MSL `vertex main0_out main0(`).
        // Fragment/compute stages have no rasterizer clipping and don't
        // declare `[[clip_distance]]` at all.
        //
        // Sprint 17 Day 7+ Bank-Group-H Path B Component A2: when the
        // caller flags `disableCullDistanceClipRouting`, the CPU
        // `emulateVsCullPrepass` handles GL §14.6.3 per-primitive cull
        // by filtering the index buffer; routing cull→[[clip_distance]]
        // here would then over-clip at the per-fragment level for any
        // vertex with a negative cull value on a non-culled channel
        // (Phase 2 confirmed via CTS test design at glcCullDistance
        // .cpp:2236-2246).
        // Sprint 17 Day 9+ Bank-Group-H R13 sub-bank item_4 (dynamic-
        // index cull writes): runs UNGATED by
        // `disableCullDistanceClipRouting` because the issue is
        // unconditional MSL invalidity. SPIRV-Cross's MSL backend
        // flattens `gl_CullDistance` into per-index struct fields
        // (`gl_CullDistance_K [[user(cullK)]]`) but emits
        // `out.gl_CullDistance[expr]` (array access) when the VS code
        // dynamically indexes the array — `gl_CullDistance` is no
        // longer a struct member after flattening, so the access is
        // invalid. The static-index post-processing below matches
        // `out.gl_CullDistance_K = EXPR;` lines (and skips when Path B
        // disables cull→clip routing); dynamic-index lines never match
        // either pattern. Without this transform, CTS
        // `cull_distance.functional_test_item_4`
        // (use_dynamic_index_based_writes) writes were dropped on both
        // Path B (CPU does its own cull, but flattened fields are also
        // read by the FS for fetch_culldistances variants) and the
        // legacy cull→clip routing.
        //
        // Route dynamic-index writes through a local
        // `spvUnsafeArray<float, M>` then unroll a copy-back to the
        // flattened struct fields just before `return out;`. The
        // copy-back lines have static indices so the cull→clip pass
        // below picks them up and emits HW clip-distance siblings
        // automatically (when not disabled by Path B).
        if (msl.find("vertex ") != std::string::npos
            && msl.find("gl_CullDistance_0 [[user(cull0)]]") != std::string::npos) {
            int cullCountForDyn = 0;
            for (int k = 0; k < 8; ++k) {
                char needle[64];
                std::snprintf(needle, sizeof(needle),
                              "gl_CullDistance_%d [[user(cull%d)]]", k, k);
                if (msl.find(needle) != std::string::npos) {
                    cullCountForDyn = k + 1;
                } else {
                    break;
                }
            }
            // Detect any `out.gl_CullDistance[<expr>]` where the bracket
            // contents are NOT a single decimal literal (digit run + `]`).
            // Static-index emit is `out.gl_CullDistance_K = ...` (no
            // `[`), so any `out.gl_CullDistance[` is dynamic. Only fire
            // when at least one such line exists AND we have flattened
            // fields to route to.
            const std::string dynPrefix = "out.gl_CullDistance[";
            const bool hasDynCullWrite =
                cullCountForDyn > 0 &&
                msl.find(dynPrefix) != std::string::npos;
            if (hasDynCullWrite) {
                // Locate `main0_out out = {};` (the function-entry decl
                // emitted by SPIRV-Cross for vertex stages) and inject
                // a synthetic local cull array right after.
                const std::string outInitLine = "main0_out out = {};";
                std::size_t outInitPos = msl.find(outInitLine);
                if (outInitPos != std::string::npos) {
                    std::size_t injectPos = outInitPos + outInitLine.size();
                    std::string localDecl =
                        "\n    spvUnsafeArray<float, " +
                        std::to_string(cullCountForDyn) +
                        "> _appgl_cullDist = {};";
                    msl.insert(injectPos, localDecl);
                    // Replace every `out.gl_CullDistance[` with
                    // `_appgl_cullDist[`. The injection above moved the
                    // remainder of the buffer, so the find-replace pass
                    // operates on the post-injection string.
                    std::size_t scan = 0;
                    while (true) {
                        std::size_t hit = msl.find(dynPrefix, scan);
                        if (hit == std::string::npos) break;
                        msl.replace(hit, dynPrefix.size(), "_appgl_cullDist[");
                        scan = hit + std::string("_appgl_cullDist[").size();
                    }
                    // Insert the unrolled copy-back to flattened struct
                    // fields just before `return out;`. The static-index
                    // cull→clip pass below then picks up these lines and
                    // emits HW `out.gl_ClipDistance[N+K]` siblings.
                    const std::string returnStmt = "return out;";
                    std::size_t retPos = msl.rfind(returnStmt);
                    if (retPos != std::string::npos) {
                        std::string copyBack;
                        copyBack.reserve(cullCountForDyn * 64);
                        for (int k = 0; k < cullCountForDyn; ++k) {
                            copyBack += "    out.gl_CullDistance_";
                            copyBack += std::to_string(k);
                            copyBack += " = _appgl_cullDist[";
                            copyBack += std::to_string(k);
                            copyBack += "];\n";
                        }
                        msl.insert(retPos, copyBack);
                    }
                }
            }
        }
        // Static-index cull→clip routing (Sprint 17 Day 7+ Path B
        // Component A2 disable gate restored). The dynamic-index
        // transform above unconditionally fixes the broken MSL; this
        // block additionally synthesizes HW `[[clip_distance]]`
        // siblings for static-index cull writes when the caller does
        // NOT have a CPU pre-pass to handle GL §14.6.3 cull semantics.
        if (msl.find("vertex ") != std::string::npos
            && msl.find("gl_CullDistance_0 [[user(cull0)]]") != std::string::npos
            && !options.disableCullDistanceClipRouting) {
            // Count cull distances (gl_CullDistance_0 through _7).
            int cullCount = 0;
            for (int k = 0; k < 8; ++k) {
                char needle[64];
                std::snprintf(needle, sizeof(needle),
                              "gl_CullDistance_%d [[user(cull%d)]]", k, k);
                if (msl.find(needle) != std::string::npos) {
                    cullCount = k + 1;
                } else {
                    break;
                }
            }
            if (cullCount > 0) {
                // Find the HW clip-distance declaration and extract N.
                // Pattern: `float gl_ClipDistance [[clip_distance]] [N];`
                int clipCount = 0;
                const std::string clipDeclPrefix = "float gl_ClipDistance [[clip_distance]] [";
                std::size_t clipDeclPos = msl.find(clipDeclPrefix);
                if (clipDeclPos != std::string::npos) {
                    // Parse N between '[' and ']'.
                    std::size_t nStart = clipDeclPos + clipDeclPrefix.size();
                    std::size_t nEnd = nStart;
                    while (nEnd < msl.size() && msl[nEnd] >= '0' && msl[nEnd] <= '9') ++nEnd;
                    if (nEnd > nStart && nEnd < msl.size() && msl[nEnd] == ']') {
                        clipCount = std::stoi(msl.substr(nStart, nEnd - nStart));
                        // Resize in place by rewriting the size digits.
                        const int newSize = clipCount + cullCount;
                        // A copy or a call that takes the clip array whole
                        // (out.gl_ClipDistance without a subscript) fixes its
                        // size: under the whole-primitive option a resized
                        // array that it would no longer match is not made.
                        bool clipArrayUsedWhole = false;
                        if (options.cullDistanceRoutingWholePrimitive) {
                            const std::string use = "out.gl_ClipDistance";
                            for (std::size_t at = msl.find(use);
                                 at != std::string::npos && !clipArrayUsedWhole;
                                 at = msl.find(use, at + use.size())) {
                                const std::size_t next = at + use.size();
                                const char c = (next < msl.size()) ? msl[next] : ';';
                                clipArrayUsedWhole = c != '[' && c != '_' &&
                                    !(c >= '0' && c <= '9') &&
                                    !(c >= 'A' && c <= 'Z') &&
                                    !(c >= 'a' && c <= 'z');
                            }
                        }
                        if (newSize <= 8 && !clipArrayUsedWhole) {   // Metal HW clip cap is 8 total
                            std::string newSizeStr = std::to_string(newSize);
                            msl.replace(nStart, nEnd - nStart, newSizeStr);
                        } else if (options.cullDistanceRoutingTakesLegacyClipPlaneSlots &&
                                   clipCount == 8 && cullCount <= 8) {
                            // The eight slots are the user clip planes the
                            // compatibility rewrite writes. GL 4.6 section 13.7
                            // bounds clip and cull half-spaces together by
                            // MAX_COMBINED_CLIP_AND_CULL_DISTANCES (8): the cull
                            // distances take the last cullCount slots, and their
                            // writes follow the planes' writes.
                            clipCount = 8 - cullCount;
                        } else {
                            clipCount = -1;   // Skip if we'd overflow.
                        }
                    }
                } else {
                    // No HW clip distance. Insert a fresh declaration
                    // before the first `gl_CullDistance_0` declaration.
                    const std::string firstCullDecl = "float gl_CullDistance_0 [[user(cull0)]];";
                    std::size_t insertPos = msl.find(firstCullDecl);
                    if (insertPos != std::string::npos && cullCount <= 8) {
                        std::string newDecl = "float gl_ClipDistance [[clip_distance]] ["
                            + std::to_string(cullCount) + "];\n    ";
                        msl.insert(insertPos, newDecl);
                        clipCount = 0;
                    } else {
                        clipCount = -1;   // Skip.
                    }
                }

                if (clipCount >= 0) {
                    // For each cull write (`out.gl_CullDistance_K = EXPR;`)
                    // append a sibling HW clip write at slot clipCount+K.
                    std::string rebuilt;
                    rebuilt.reserve(msl.size() + cullCount * 64);
                    std::size_t pos = 0;
                    while (pos < msl.size()) {
                        const std::size_t nl = msl.find('\n', pos);
                        const std::size_t lineEnd = (nl == std::string::npos) ? msl.size() : nl + 1;
                        rebuilt.append(msl, pos, lineEnd - pos);
                        // Check for `out.gl_CullDistance_K = EXPR;`.
                        const std::string_view line(msl.data() + pos, lineEnd - pos);
                        const std::string cullLhs = "out.gl_CullDistance_";
                        std::size_t lhsPos = line.find(cullLhs);
                        if (lhsPos != std::string_view::npos) {
                            // Parse K.
                            std::size_t kStart = lhsPos + cullLhs.size();
                            std::size_t kEnd = kStart;
                            while (kEnd < line.size() && line[kEnd] >= '0' && line[kEnd] <= '9') ++kEnd;
                            if (kEnd > kStart && kEnd < line.size()) {
                                int k = std::stoi(std::string(line.substr(kStart, kEnd - kStart)));
                                if (k < cullCount) {
                                    // Find " = " and the trailing ";".
                                    std::size_t eqPos = line.find(" = ", kEnd);
                                    std::size_t semiPos = line.rfind(';', line.size() - 1);
                                    if (eqPos != std::string_view::npos
                                        && semiPos != std::string_view::npos
                                        && semiPos > eqPos + 3) {
                                        std::string rhs(line.substr(eqPos + 3, semiPos - (eqPos + 3)));
                                        // Preserve the leading whitespace.
                                        std::size_t wsEnd = 0;
                                        while (wsEnd < line.size()
                                               && (line[wsEnd] == ' ' || line[wsEnd] == '\t')) {
                                            ++wsEnd;
                                        }
                                        std::string prefix(line.substr(0, wsEnd));
                                        rebuilt.append(prefix);
                                        rebuilt.append("out.gl_ClipDistance[");
                                        rebuilt.append(std::to_string(clipCount + k));
                                        rebuilt.append("] = ");
                                        if (options.cullDistanceRoutingWholePrimitive) {
                                            // GL 4.6 section 13.7: a primitive is
                                            // discarded when one cull distance is
                                            // negative at all of its vertices. -1 at
                                            // every vertex clips it away whole; one
                                            // vertex at 1e30 keeps the interpolated
                                            // value positive wherever that vertex has
                                            // weight.
                                            rebuilt.append("((");
                                            rebuilt.append(rhs);
                                            rebuilt.append(") < 0.0f) ? -1.0f : 1.0e30f");
                                        } else {
                                            rebuilt.append(rhs);
                                        }
                                        rebuilt.append(";\n");
                                    }
                                }
                            }
                        }
                        pos = lineEnd;
                    }
                    msl = std::move(rebuilt);
                }
            }
        }

        // SPIRV-Cross's "copy internal per-vertex block to split user(N)
        // outputs" pass sometimes leaves dangling references to a SPIR-V
        // variable ID that's never emitted as a local (observed as
        // `_NN._RESERVED_IDENTIFIER_FIXUP_gl_CullDistance[K]` on the RHS
        // of the redundant copy-back writes). The immediately-preceding
        // statements already wrote the correct values to the split
        // outputs (e.g. `out.gl_CullDistance_0 = culldistance_data[0];`),
        // so the reserved-identifier copy-back is a duplicate that only
        // fails because its source variable was optimized away. Strip
        // any line where the marker appears as an access-chain member
        // (`.{marker}`) — that's the dangling-RHS shape. Standalone
        // uses (struct definitions, threadgroup/spvUnsafeArray locals
        // for mesh-shader gl_PerVertex / gl_in / gl_out) lack the
        // leading dot and are preserved.
        // The dangling shape is specifically `_NN.<marker>...` — the
        // receiver is a SPIRV-Cross *synthetic temporary* (`_` followed by
        // digits) whose declaration the SPIR-V optimizer removed. Every
        // OTHER receiver names a real, declared object. `out.<marker>` in
        // particular is the entry point's own output struct: SPIRV-Cross
        // renames any variable literally called `gl_*` to
        // `_RESERVED_IDENTIFIER_FIXUP_gl_*`, and a GLSL shader reaches MSL
        // with a literal `gl_FragColor` output whenever the frontend's
        // textual gl_FragColor→appgl_FragColor rewrite could not see the
        // use (e.g. it is hidden behind a macro:
        // `#define piglit_FragColor gl_FragColor`). Stripping receiver-
        // agnostic access chains therefore deleted the fragment shader's
        // only colour write, leaving `main0_out out = {}` returned
        // unmodified — spec@ext_texture_array@compressed {teximage,
        // texsubimage}[ pbo] read back 0,0,0,0 on every probe.
        {
            const std::string kAccessMarker = "._RESERVED_IDENTIFIER_FIXUP_gl_";
            const auto accessesUndeclaredTemp =
                [&kAccessMarker](std::string_view line) -> bool {
                std::size_t at = line.find(kAccessMarker);
                while (at != std::string_view::npos) {
                    std::size_t cursor = at;
                    std::size_t digits = 0;
                    while (cursor > 0 &&
                           line[cursor - 1] >= '0' && line[cursor - 1] <= '9') {
                        --cursor;
                        ++digits;
                    }
                    if (digits > 0 && cursor > 0 && line[cursor - 1] == '_') {
                        const std::size_t underscore = cursor - 1;
                        const bool identifierStart =
                            underscore == 0 ||
                            !(std::isalnum(static_cast<unsigned char>(
                                  line[underscore - 1])) ||
                              line[underscore - 1] == '_');
                        if (identifierStart) {
                            return true;
                        }
                    }
                    at = line.find(kAccessMarker, at + 1);
                }
                return false;
            };
            std::string out;
            out.reserve(msl.size());
            std::size_t pos = 0;
            while (pos < msl.size()) {
                const std::size_t nl = msl.find('\n', pos);
                const std::size_t lineEnd = (nl == std::string::npos) ? msl.size() : nl + 1;
                const std::string_view line(msl.data() + pos, lineEnd - pos);
                if (!accessesUndeclaredTemp(line)) {
                    out.append(line);
                }
                pos = lineEnd;
            }
            msl = std::move(out);
        }

        // CKPT120 (Sprint 11 Phase 2 Cluster A MSAA Day 5):
        // gl_SampleMask write-through fix for non-MSAA framebuffers.
        // GL 4.6 §17.3.3 + ARB_sample_shading: writes to gl_SampleMask
        // have NO EFFECT when MSAA is disabled / sample-count is 1
        // (the per-sample raster path doesn't run). Metal's
        // `[[sample_mask]]` is unconditional — a 0-write at single-sample
        // gates ALL fragment writes, dropping the entire draw. CTS
        // sample_variables.mask.*.samples_0.* (36F) hits this: shader
        // unconditionally writes `gl_SampleMask = u_sampleMask &
        // gl_SampleMaskIn` → mask_zero → 0 → fragment dropped → texture
        // stays clear-green → verifier expects red → FAIL.
        //
        // CKPT121 (Day 6): gate the override on actual sample count so
        // MSAA-mask correctness is preserved for samples > 1.
        // glslang/SPIRV-Cross emits gl_NumSamples as a `[[buffer(0)]]`
        // int parameter — but no runtime path plumbs that buffer, so
        // it reads garbage. Replace it with Metal's `raster_sample_count()`
        // intrinsic (MSL 2.1+ / macOS 10.14+, well within our target):
        //   1. Strip the `constant int& ..._gl_NumSamples [[buffer(0)]],`
        //      parameter from `main0`.
        //   2. Inject a local `int _RESERVED_IDENTIFIER_FIXUP_gl_NumSamples
        //      = int(get_num_samples());` at the top of `main0`.
        //      `get_num_samples()` is the rasterization sample count of
        //      the bound color attachment; existing references in the
        //      shader body resolve to this local without further edits.
        //   3. Gate the gl_SampleMask=UINT_MAX override on
        //      `_RESERVED_IDENTIFIER_FIXUP_gl_NumSamples == 1`.
        // This restores MSAA-mask behaviour for samples > 1 while
        // keeping the samples_0 fix from Day 5.
        // Keyed on the output member: a shader whose only sample_mask
        // is the gl_SampleMaskIn input has no `out.gl_SampleMask` to
        // force, and the store did not compile.
        if (execModel == spv::ExecutionModelFragment
            && mslOutputHasSampleMask(msl)) {
            (void)injectGlNumSamplesParameter(msl);
            // Gate on `_RESERVED_IDENTIFIER_FIXUP_gl_NumSamples == 1`.
            // The MSL keeps SPIRV-Cross's `[[buffer(0)]]` parameter for
            // gl_NumSamples; the runtime (MetalFrameGraph) writes the
            // FBO's color-attachment sampleCount to that buffer slot at
            // each draw, so the comparison reads a genuine sample count
            // (1 for non-MSAA, 2/4/8/... for MSAA). When samples == 1
            // (per GL spec, MSAA disabled), force gl_SampleMask=UINT_MAX
            // to neutralize Metal's unconditional [[sample_mask]] gating.
            // For samples > 1, preserve the user's mask write.
            const bool glNumSamplesUsesArgBuf =
                msl.find("_RESERVED_IDENTIFIER_FIXUP_gl_NumSamples [[id(0)]]") !=
                    std::string::npos &&
                msl.find("spvDescriptorSet0") != std::string::npos;
            const std::string glNumSamplesExpr =
                glNumSamplesUsesArgBuf
                    ? "(*spvDescriptorSet0._RESERVED_IDENTIFIER_FIXUP_gl_NumSamples)"
                    : "_RESERVED_IDENTIFIER_FIXUP_gl_NumSamples";
            const std::string returnPattern = "    return out;";
            // The [[sample_mask]] member is SPIRV-Cross's `gl_SampleMask` when the
            // shader writes gl_SampleMask itself, and `appgl_SampleMask` when
            // injectFixedFunctionSampleMask added it; a fixed spelling here did not
            // compile in the second case (F48-A).
            const char* sampleMaskMember =
                msl.find("appgl_SampleMask [[sample_mask]]") != std::string::npos
                    ? "appgl_SampleMask" : "gl_SampleMask";
            const std::string injection =
                "    if (" + glNumSamplesExpr + " == 1) "
                "{ out." + sampleMaskMember + " = 0xFFFFFFFFu; }\n";
            std::string out2;
            out2.reserve(msl.size() + 128);
            std::size_t pos = 0;
            while (pos < msl.size()) {
                const std::size_t idx = msl.find(returnPattern, pos);
                if (idx == std::string::npos) {
                    out2.append(msl, pos, std::string::npos);
                    break;
                }
                out2.append(msl, pos, idx - pos);
                out2.append(injection);
                out2.append(returnPattern);
                pos = idx + returnPattern.size();
            }
            msl = std::move(out2);
        }
        if (execModel == spv::ExecutionModelFragment) {
            (void)injectFixedFunctionSampleMask(msl);
            (void)eraseNoOpFragDepthWrite(msl);
        }

        if (execModel == spv::ExecutionModelFragment ||
            execModel == spv::ExecutionModelVertex) {
            const bool applyImplicitLodBias =
                execModel == spv::ExecutionModelFragment;
            injectTextureReductionMinmax(msl, applyImplicitLodBias);
            injectTextureLodBiases(msl, applyImplicitLodBias,
                                   depthResourceNames);
            injectIntegerTextureBorderClamp(msl);
            // After the sampling pass, whose mode-word buffer the fetches
            // share (it declares the buffer only for a shader that
            // samples). Only fragment bindings carry the fetch bit.
            if (execModel == spv::ExecutionModelFragment) {
                (void)injectTexelFetchOrientation(msl);
                (void)injectImageRowOrderReflection(msl);
            }
        }

        if ((execModel == spv::ExecutionModelFragment ||
             execModel == spv::ExecutionModelVertex) &&
            msl.find("volatile") != std::string::npos &&
            (msl.find("float3x3") != std::string::npos ||
             msl.find("float4x3") != std::string::npos ||
             msl.find("float3x4") != std::string::npos)) {
            auto replaceAll = [](std::string& text,
                                 const std::string& from,
                                 const std::string& to) {
                std::size_t pos = 0;
                while ((pos = text.find(from, pos)) != std::string::npos) {
                    text.replace(pos, from.size(), to);
                    pos += to.size();
                }
            };
            // SPIRV-Cross maps GLSL `coherent` SSBOs to volatile device
            // pointers. Metal's matrix/vector helper methods are not
            // volatile-qualified, so dynamic indexing of matrix members
            // fails library compilation. Preserve address space and constness;
            // drop only the qualifier that Metal cannot apply to matrices.
            replaceAll(msl, "volatile const device ", "const device ");
            replaceAll(msl, "volatile device ", "device ");
        }

        // GL_ARB_bindless_texture: the descriptor tables take the buffer
        // slots the final text leaves free.
        if (!bindlessTableSentinels.empty()) {
            std::string reason;
            if (!assignBindlessTableBufferSlots(msl, bindlessTableSentinels,
                                                isVertex, &reason)) {
                if (log != nullptr) {
                    *log = reason;
                }
                return {};
            }
        }

        // GL_NV_shader_atomic_int64: the lock table of the stage's 64-bit
        // atomics takes a buffer slot the final text leaves free (see
        // relocateAtomic64LockTable); with none free the stage is not
        // translated.
        if (mslOpts.appgl_atomic64_lock && !relocateAtomic64LockTable(msl)) {
            if (log != nullptr) {
                *log = "the lock table of the 64-bit atomics has no free buffer slot";
            }
            return {};
        }

        // GL_EXT_mesh_shader: the copy of a mesh function's index array can
        // list each primitive from GL's provoking vertex (see
        // injectMeshProvokingVertexSwitch). Added last, so that the buffer
        // slot it takes is one no other argument of the function declares.
        if (execModel == spv::ExecutionModelMeshEXT) {
            (void)injectMeshProvokingVertexSwitch(msl);
        }
        // GL 4.6 core section 14.4: the point size a vertex or mesh
        // function writes reaches the rasterizer clamped to the point size
        // range (clampWrittenPointSize). After every other statement the
        // translator adds before a return.
        if (isVertex || execModel == spv::ExecutionModelMeshEXT) {
            (void)clampWrittenPointSize(
                msl, execModel == spv::ExecutionModelMeshEXT);
        }
        if (log != nullptr) {
            *log = "ok";
        }
        // Diagnostic dumps: APPGL_DUMP_MSL writes the generated MSL to
        // msl_NNNN.metal; APPGL_DUMP_SPIRV writes the *input* SPIR-V to
        // spv_NNNN.spv. The pair shares a counter so msl_0007.metal and
        // spv_0007.spv are produced from the same translator invocation,
        // letting SPIRV-W round-trip the input SPIR-V through their local
        // spirv-cross and compare emission against ours. SPIR-V execution
        // model in word[2] of each OpEntryPoint identifies the stage —
        // run `spirv-dis spv_NNNN.spv | head` to disambiguate VS / TCS /
        // TES / FS / Compute.
        const char* mslDumpPath = std::getenv("APPGL_DUMP_MSL");
        const char* spirvDumpPath = std::getenv("APPGL_DUMP_SPIRV");
        if (mslDumpPath != nullptr || spirvDumpPath != nullptr) {
            static std::atomic<int> counter{0};
            const int n = counter.fetch_add(1);
            char path[512];
            if (mslDumpPath != nullptr) {
                std::snprintf(path, sizeof(path), "%s/msl_%04d.metal", mslDumpPath, n);
                if (FILE* f = std::fopen(path, "w")) {
                    std::fwrite(msl.data(), 1, msl.size(), f);
                    std::fclose(f);
                }
            }
            if (spirvDumpPath != nullptr) {
                std::snprintf(path, sizeof(path), "%s/spv_%04d.spv", spirvDumpPath, n);
                if (FILE* f = std::fopen(path, "wb")) {
                    std::fwrite(spirv, sizeof(std::uint32_t), wordCount, f);
                    std::fclose(f);
                }
            }
        }
        return msl;
    } catch (const spirv_cross::CompilerError& e) {
        if (log != nullptr) {
            *log = std::string("SPIRV-Cross error: ") + e.what();
        }
        // Step 7 debug: SPIRV-Cross throw → log to stderr when
        // APPGL_DUMP_MSL is set so argument-buffer experimentation
        // isn't silent. Caught at the `spirvToMSL` frame; callers see
        // the empty return.
        if (std::getenv("APPGL_DUMP_MSL") != nullptr) {
            std::fprintf(stderr, "[APPGL] SPIRV-Cross throw: %s\n", e.what());
        }
        return {};
    }
}

namespace {

// GL_INTEL_conservative_rasterization: whether a module names
// layout(inner_coverage) in in the source-extension string the front end
// writes for it (OpSourceExtension precedes the module's functions).
bool spirvNamesInnerCoverage(const std::uint32_t* words, std::size_t count) {
    static constexpr char kInnerCoverage[] = "GL_INTEL_conservative_rasterization:inner_coverage";
    if (words == nullptr || count < 5) return false;
    std::size_t at = 5;
    while (at < count) {
        const std::uint32_t wordCount = words[at] >> 16;
        const std::uint32_t opcode = words[at] & 0xFFFFu;
        if (wordCount == 0 || at + wordCount > count) return false;
        if (opcode == spv::OpFunction) return false;
        if (opcode == spv::OpSourceExtension && wordCount > 1) {
            const char* text = reinterpret_cast<const char*>(words + at + 1);
            const std::size_t bytes = static_cast<std::size_t>(wordCount - 1) * sizeof(std::uint32_t);
            const std::size_t length = strnlen(text, bytes);
            if (length == sizeof(kInnerCoverage) - 1 &&
                std::memcmp(text, kInnerCoverage, length) == 0) {
                return true;
            }
        }
        at += wordCount;
    }
    return false;
}

}  // namespace

ShaderReflection ShaderTranslator::reflect(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log) const {
    return reflect(spirv, wordCount, bindings, log, TranslatorOptions{});
}

ShaderReflection ShaderTranslator::reflect(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log, const TranslatorOptions& options) const {
    ShaderReflection result;
    std::vector<std::uint32_t> loweredSpirv;
    if (lowerAtomicCounterVariables(spirv, wordCount, loweredSpirv)) {
        spirv = loweredSpirv.data();
        wordCount = loweredSpirv.size();
    }
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        applySpirvModuleOptions(compiler, options);
        auto resources = compiler.get_shader_resources();
        auto isAtomicCounterStorageBuffer = [&](const spirv_cross::Resource& res) {
            auto hasAtomicCounterName = [](const std::string& name) {
                return name.find("AtomicCounter") != std::string::npos ||
                       name.find("atomicCounter") != std::string::npos;
            };
            if (hasAtomicCounterName(res.name)) return true;
            try {
                const auto& type = compiler.get_type(res.base_type_id);
                if (hasAtomicCounterName(compiler.get_name(type.self))) return true;
            } catch (...) {
            }
            return false;
        };
        result.usesFragmentShadingRateBuiltins =
            resourcesUseFragmentShadingRateBuiltins(resources);
        result.usesFp64 = spirvModuleDeclaresFp64(spirv, wordCount);
        result.fp64TranslationActive =
            result.usesFp64 && options.fp64EmulationAvailable;

        // Vertex inputs (stage_inputs). SPIR-V assigns one OpDecorate
        // Location per input, but SPIRV-Cross MSL EXPANDS arrays and
        // matrix columns into individual `[[attribute(K)]]` slots. FP64
        // dvec3/dvec4 columns are then lowered to two uint-backed Metal
        // attributes. The reflection's .location must match those EXPANDED
        // MSL slots so getAttribLocation("arr[K]") resolves to the real
        // Metal attribute — otherwise a later non-array input ends up
        // colliding with an earlier array's element slots. For example:
        //   in float clipdistance_data[1];  // SPIR-V loc 0 → MSL attr 0
        //   in float culldistance_data[8];  // SPIR-V loc 1 → MSL attr 1..8
        //   in vec2 position;               // SPIR-V loc 2 → MSL attr 9
        // Pre-fix, position was reported at location 2 and CTS's
        // vertexAttribPointer(getAttribLocation("position"), …) wrote
        // into Metal attribute 2 which is actually culldistance_data_1.
        //
        // Re-derive the expanded locations by sorting inputs by their
        // SPIR-V Location and walking them, accumulating per-array
        // slot counts so each subsequent input starts after the
        // previous one's full transport size.
        struct InputEntry {
            spirv_cross::Resource* res;
            std::uint32_t spirvLocation;
            std::uint32_t arrayCount;
            std::uint32_t columnCount;
            std::uint32_t metalSlotsPerColumn;
            std::uint32_t metalSlotCount;
        };
        auto vertexInputArrayCount =
            [](const spirv_cross::SPIRType& type) -> std::uint32_t {
                std::uint32_t count = 1;
                for (const auto dim : type.array) {
                    count *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                }
                return count;
            };
        auto vertexInputColumnCount =
            [](const spirv_cross::SPIRType& type) -> std::uint32_t {
                return type.columns > 1 ? type.columns : 1u;
            };
        auto vertexInputMetalSlotsPerColumn =
            [](const spirv_cross::SPIRType& type) -> std::uint32_t {
                return (type.basetype == spirv_cross::SPIRType::Double &&
                        type.vecsize > 2) ? 2u : 1u;
            };
        std::vector<InputEntry> sortedInputs;
        sortedInputs.reserve(resources.stage_inputs.size());
        for (auto& input : resources.stage_inputs) {
            InputEntry e;
            e.res = &input;
            e.spirvLocation = compiler.get_decoration(input.id, spv::DecorationLocation);
            const auto& type = compiler.get_type(input.type_id);
            e.arrayCount = vertexInputArrayCount(type);
            e.columnCount = vertexInputColumnCount(type);
            e.metalSlotsPerColumn = vertexInputMetalSlotsPerColumn(type);
            e.metalSlotCount =
                e.arrayCount * e.columnCount * e.metalSlotsPerColumn;
            sortedInputs.push_back(e);
        }
        std::stable_sort(sortedInputs.begin(), sortedInputs.end(),
                         [](const InputEntry& a, const InputEntry& b) {
                             return a.spirvLocation < b.spirvLocation;
                         });
        // Walk in SPIR-V location order; emit MSL-remapped locations so
        // each array/matrix aggregate takes contiguous transport slots and
        // the next input starts after the previous input's final slot. Array
        // inputs emit one source location per element; matrices emit one per
        // column; fp64 dvec3/dvec4 columns emit two Metal transport slots for
        // that same GL source location. This matches SPIRV-Cross MSL output
        // after `rewriteFp64VertexInputs()`: `dmat3` is 3 GL source columns
        // and 6 Metal attributes, while `mat3` is 3 source columns and 3
        // Metal attributes. The pipeline builder
        // in MetalFrameGraph.mm iterates `vertexInputs` and sets
        // `vertexDescriptor.attributes[input.location].format`, so
        // missing per-element entries would leave Metal attributes
        // 2..8 unset even with a correctly-bound VAO.
        std::uint32_t nextMslLocation = 0;
        for (auto& entry : sortedInputs) {
            if (entry.spirvLocation > nextMslLocation) {
                nextMslLocation = entry.spirvLocation;
            }
            const auto& type = compiler.get_type(entry.res->type_id);
            const GLenum glType = spirvBaseTypeToGL(type);
            const bool containsFp64 = spirvTypeUsesFp64(compiler, type);
            std::uint32_t metalSlotOffset = 0;
            for (std::uint32_t arrayIndex = 0;
                 arrayIndex < entry.arrayCount; ++arrayIndex) {
                const std::string logicalName = entry.arrayCount > 1
                    ? (entry.res->name + "[" + std::to_string(arrayIndex) + "]")
                    : entry.res->name;
                for (std::uint32_t column = 0;
                     column < entry.columnCount; ++column) {
                    const std::uint32_t sourceLocation =
                        entry.spirvLocation +
                        arrayIndex * entry.columnCount + column;
                    for (std::uint32_t transportSlot = 0;
                         transportSlot < entry.metalSlotsPerColumn;
                         ++transportSlot) {
                        ShaderReflection::VertexInput vi;
                        vi.location = nextMslLocation + metalSlotOffset++;
                        vi.sourceLocation = sourceLocation;
                        vi.name = logicalName;
                        vi.type = glType;
                        vi.containsFp64 = containsFp64;
                        result.vertexInputs.push_back(std::move(vi));
                    }
                }
            }
            nextMslLocation += entry.metalSlotCount;
        }

        // Uniform buffers — two-pass approach:
        //  Pass 1: compute Metal slot assignments for ACTIVE UBOs only,
        //          matching spirvToMSL (which must skip inactive UBOs to
        //          avoid binding-collision with add_msl_resource_binding).
        //  Pass 2: emit ResourceBindings for ALL UBOs (active + inactive)
        //          so that declared-but-unused blocks still appear in the
        //          program's uniform block list (CTS queries them).
        auto activeVars = compiler.get_active_interface_variables();
        {
            struct UBORef { std::uint32_t glBinding; std::uint32_t arraySize;
                            spirv_cross::Resource* res; bool active; };
            auto spirvArrayElementCount = [](const spirv_cross::SPIRType& type) -> std::uint32_t {
                std::uint32_t count = 1;
                for (const auto dim : type.array) {
                    count *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                }
                return count;
            };
            std::vector<UBORef> sortedUBOs;
            for (auto& ubo : resources.uniform_buffers) {
                UBORef r;
                r.glBinding = compiler.get_decoration(ubo.id, spv::DecorationBinding);
                const auto& vt = compiler.get_type(ubo.type_id);
                r.arraySize = !vt.array.empty() ? spirvArrayElementCount(vt) : 1;
                r.res = &ubo;
                r.active = (activeVars.find(ubo.id) != activeVars.end());
                sortedUBOs.push_back(r);
            }
            // Sort active UBOs first (by glBinding), inactive last.
            std::sort(sortedUBOs.begin(), sortedUBOs.end(),
                      [](const UBORef& a, const UBORef& b) {
                          if (a.active != b.active) return a.active > b.active;
                          if (a.glBinding != b.glBinding) return a.glBinding < b.glBinding;
                          return a.res->id < b.res->id;  // ties: same order as spirvToMSL()
                      });

            // Assign Metal slots to ACTIVE UBOs with running offset
            // (matching spirvToMSL). If the default-uniform block is active,
            // reserve slot 16 for it and start real UBOs at 17. Inactive
            // UBOs get a dummy slot (30) — data bound there is harmless
            // (Metal ignores unmatched slots).
            bool defaultUniformActive = false;
            for (auto& entry : sortedUBOs) {
                if (entry.active &&
                    isDefaultUniformBlockResource(compiler, *entry.res)) {
                    defaultUniformActive = true;
                    break;
                }
            }
            std::uint32_t nextSlot = bindings.uniformBufferBase +
                (defaultUniformActive ? 1u : 0u);
            for (auto& entry : sortedUBOs) {
                auto& ubo = *entry.res;
            ShaderReflection::ResourceBinding rb;
            rb.glBinding = entry.glBinding;
            rb.active = entry.active;
            // Sprint 8 B Cluster F F1 Day 2 (CKPT74): track whether
            // the GLSL had an explicit `layout(binding=N)` qualifier
            // on this UBO. Required for block-array consecutive
            // binding semantics — explicit bindings give b[i] = N+i,
            // implicit bindings give b[i] = 0 (default) for all i.
            rb.hasExplicitBinding =
                compiler.has_decoration(ubo.id, spv::DecorationBinding);
            const bool isDefaultUniform =
                isDefaultUniformBlockResource(compiler, ubo);
            if (entry.active && isDefaultUniform) {
                rb.metalBinding = bindings.uniformBufferBase;
            } else if (entry.active) {
                rb.metalBinding = nextSlot;
                nextSlot += entry.arraySize;
            } else {
                rb.metalBinding = 30; // dummy — not in the Metal shader
            }
            // Use the block TYPE name for introspection. The variable name
            // (ubo.name) is the instance name when present, or the type name
            // when the block has no instance name.
            const auto& uboType = compiler.get_type(ubo.base_type_id);
            const std::string typeName = compiler.get_name(uboType.self);
            rb.name = typeName.empty() ? ubo.name : typeName;
            rb.hasInstanceName = (!typeName.empty() && ubo.name != typeName);
            const auto& type = compiler.get_type(ubo.base_type_id);
            rb.byteSize = compiler.get_declared_struct_size(type);
            if (options.explicitLayoutBlockDataSize) {
                // A binary module's own strides: the block ends at the last
                // byte its members use (the vec4 rounding follows below).
                try {
                    rb.byteSize = explicitLayoutExtent(
                        compiler, ubo.base_type_id, false, 0u);
                } catch (...) {
                }
            }
            rb.containsFp64 = spirvTypeUsesFp64(compiler, type);
            // entry.arraySize is 1 for non-arrays AND for 1-element arrays.
            // Distinguish them by checking the SPIR-V variable type directly.
            {
                const auto& varType = compiler.get_type(ubo.type_id);
                if (!varType.array.empty()) {
                    rb.blockArraySize = entry.arraySize; // true array product (even if [1])
                    // Every dimension, outermost first (SPIRV-Cross lists the
                    // innermost first), so a two-dimensional block array names its
                    // instances the way the link and the draw lookups do.
                    for (std::size_t dimIndex = varType.array.size(); dimIndex > 0; --dimIndex) {
                        const auto dim = varType.array[dimIndex - 1];
                        rb.blockArrayDimensions.push_back(
                            dim > 0 ? static_cast<std::uint32_t>(dim) : 1u);
                    }
                }
            }

            // Enumerate struct members for per-stage uniform buffer packing.
            // Struct members are recursively flattened: for a member
            // `S s;` where S has fields `a`, `b`, the output contains
            // entries named `s.a`, `s.b` with offsets relative to the
            // UBO base, not the struct base.
            std::function<void(const spirv_cross::SPIRType&, const std::string&, std::size_t)>
                flattenMembers = [&](const spirv_cross::SPIRType& parentType,
                                     const std::string& prefix,
                                     std::size_t baseOffset) {
                for (std::uint32_t mi = 0; mi < parentType.member_types.size(); ++mi) {
                    const auto& memberType = compiler.get_type(parentType.member_types[mi]);
                    std::string memberName = compiler.get_member_name(parentType.self, mi);
                    std::size_t memberOffset = baseOffset +
                        compiler.type_struct_member_offset(parentType, mi);

                    // Recurse into nested struct members.
                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        memberType.columns == 1 && memberType.array.empty()) {
                        std::string childPrefix = prefix.empty()
                            ? memberName : (prefix + "." + memberName);
                        flattenMembers(memberType, childPrefix, memberOffset);
                        continue;
                    }
                    // An array of arrays of structures (`S s[3][2]`, or
                    // `S[3][2] s`), in a named uniform block or in the
                    // default uniform block (the loose uniforms the front end
                    // gathers into one block, whose leaves are the uniforms
                    // glGetUniformLocation finds): GL 4.6 core section
                    // 7.3.1.1 lists one entry per element of every dimension,
                    // named with every subscript ("s[2][1].m"), and GLSL 4.60
                    // section 4.1.9 lays the elements out with the innermost
                    // (right-most) dimension varying fastest. SPIRV-Cross
                    // lists the dimensions innermost first, and each
                    // dimension's array type carries its own ArrayStride, read
                    // here from the member's outermost array type inward.
                    // (The walk below names one subscript and divides the
                    // member by its innermost size: right for one dimension
                    // only.)
                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        memberType.array.size() > 1) {
                        std::vector<std::uint32_t> dims;   // outermost first
                        bool literalDims = true;
                        for (std::size_t d = memberType.array.size(); d > 0; --d) {
                            if (d - 1 >= memberType.array_size_literal.size() ||
                                !memberType.array_size_literal[d - 1] ||
                                memberType.array[d - 1] == 0) {
                                literalDims = false;
                                break;
                            }
                            dims.push_back(memberType.array[d - 1]);
                        }
                        if (literalDims) {
                            std::vector<std::size_t> strides(dims.size(), 0);
                            spirv_cross::TypeID level = parentType.member_types[mi];
                            for (std::size_t d = 0; d < dims.size(); ++d) {
                                if (compiler.has_decoration(level, spv::DecorationArrayStride)) {
                                    strides[d] = compiler.get_decoration(
                                        level, spv::DecorationArrayStride);
                                }
                                level = compiler.get_type(level).parent_type;
                            }
                            // Without the decoration, a dimension's stride is
                            // the span of the dimension outside it divided by
                            // its own size.
                            std::size_t span = 0;
                            try {
                                span = compiler.get_declared_struct_member_size(parentType, mi);
                            } catch (...) {
                            }
                            for (std::size_t d = 0; d < dims.size(); ++d) {
                                if (strides[d] == 0) {
                                    strides[d] = span / dims[d];
                                }
                                span = strides[d];
                            }
                            const auto& elementType = compiler.get_type(memberType.self);
                            const std::string arrayName = prefix.empty()
                                ? memberName : (prefix + "." + memberName);
                            std::size_t elementCount = 1;
                            for (std::uint32_t dim : dims) {
                                elementCount *= dim;
                            }
                            std::vector<std::uint32_t> index(dims.size(), 0);
                            for (std::size_t flat = 0; flat < elementCount; ++flat) {
                                std::size_t rest = flat;
                                for (std::size_t d = dims.size(); d > 0; --d) {
                                    index[d - 1] = static_cast<std::uint32_t>(rest % dims[d - 1]);
                                    rest /= dims[d - 1];
                                }
                                std::string elementName = arrayName;
                                std::size_t elementOffset = memberOffset;
                                for (std::size_t d = 0; d < dims.size(); ++d) {
                                    elementName += "[" + std::to_string(index[d]) + "]";
                                    elementOffset += index[d] * strides[d];
                                }
                                flattenMembers(elementType, elementName, elementOffset);
                            }
                            continue;
                        }
                    }
                    // Recurse into arrays of structs.
                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        !memberType.array.empty() && memberType.array[0] > 0) {
                        std::size_t elemStride = compiler.get_declared_struct_member_size(parentType, mi)
                            / memberType.array[0];
                        for (std::uint32_t ai = 0; ai < memberType.array[0]; ++ai) {
                            std::string elemPrefix = (prefix.empty() ? memberName : (prefix + "." + memberName))
                                + "[" + std::to_string(ai) + "]";
                            flattenMembers(memberType, elemPrefix,
                                           memberOffset + ai * elemStride);
                        }
                        continue;
                    }

                    // Multi-dim array of non-struct: expand outer dims,
                    // keep innermost as arraySize. GL 4.6 §7.3.1.1 —
                    // parallel to the SSBO path's flattenSSBO. CTS
                    // `program_interface_query.arrays-of-arrays` declares
                    // `uniform vec4 a[3][4][5]` and expects 12 entries
                    // (3*4) with arraySize=5 each.
                    if (!memberType.array.empty() && memberType.array.size() > 1 &&
                        memberType.basetype != spirv_cross::SPIRType::Struct) {
                        // SPIRV-Cross order is innermost-first: for GLSL
                        // `vec4 a[3][4][5]` array = [5, 4, 3].
                        const std::uint32_t innermostDim = memberType.array[0];
                        GLint baseArrayStride = 0;
                        try {
                            baseArrayStride = static_cast<GLint>(
                                compiler.type_struct_member_array_stride(parentType, mi));
                        } catch (...) {}
                        if (baseArrayStride <= 0 &&
                            compiler.has_member_decoration(parentType.self, mi,
                                spv::DecorationArrayStride)) {
                            baseArrayStride = static_cast<GLint>(
                                compiler.get_member_decoration(parentType.self, mi,
                                    spv::DecorationArrayStride));
                        }
                        std::uint32_t totalCombos = 1;
                        for (std::size_t d = 1; d < memberType.array.size(); ++d) {
                            totalCombos *= (memberType.array[d] > 0 ? memberType.array[d] : 1);
                        }
                        std::size_t memberTotalSize = 0;
                        try {
                            memberTotalSize =
                                compiler.get_declared_struct_member_size(parentType, mi);
                        } catch (...) {}
                        const GLint perEntryStride =
                            totalCombos > 0 && memberTotalSize > 0
                                ? static_cast<GLint>(memberTotalSize / totalCombos)
                                : baseArrayStride;
                        const GLint innerArrayStride =
                            innermostDim > 0 && perEntryStride > 0
                                ? perEntryStride / static_cast<GLint>(innermostDim)
                                : baseArrayStride;
                        for (std::uint32_t combo = 0; combo < totalCombos; ++combo) {
                            std::string subscript;
                            std::uint32_t remain = combo;
                            std::vector<std::uint32_t> indices;
                            for (std::size_t d = 1; d < memberType.array.size(); ++d) {
                                const std::uint32_t dimSize =
                                    memberType.array[d] > 0 ? memberType.array[d] : 1;
                                indices.push_back(remain % dimSize);
                                remain /= dimSize;
                            }
                            for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
                                subscript += "[" + std::to_string(*it) + "]";
                            }
                            ShaderReflection::UniformMember member;
                            member.name = (prefix.empty()
                                ? memberName : (prefix + "." + memberName)) + subscript;
                            member.offset = memberOffset + combo * perEntryStride;
                            member.size = static_cast<std::size_t>(perEntryStride);
                            member.type = spirvBaseTypeToGL(memberType);
                            member.containsFp64 = spirvTypeUsesFp64(compiler, memberType);
                            rb.containsFp64 = rb.containsFp64 || member.containsFp64;
                            member.isArray = true;
                            member.arraySize = innermostDim;
                            member.arrayStride = innerArrayStride;
                            if (memberType.columns > 1) {
                                member.isRowMajor = compiler.has_member_decoration(
                                    parentType.self, mi, spv::DecorationRowMajor);
                            }
                            if (compiler.has_member_decoration(parentType.self, mi,
                                    spv::DecorationMatrixStride)) {
                                member.matrixStride = static_cast<GLint>(
                                    compiler.get_member_decoration(parentType.self, mi,
                                        spv::DecorationMatrixStride));
                            }
                            rb.members.push_back(std::move(member));
                        }
                        continue;
                    }

                    ShaderReflection::UniformMember member;
                    member.name = prefix.empty()
                        ? memberName : (prefix + "." + memberName);
                    member.offset = memberOffset;
                    member.size = compiler.get_declared_struct_member_size(parentType, mi);
                    member.type = spirvBaseTypeToGL(memberType);
                    member.containsFp64 = spirvTypeUsesFp64(compiler, memberType);
                    rb.containsFp64 = rb.containsFp64 || member.containsFp64;
                    // Detect row_major decoration on matrix members.
                    // A block-level `layout(row_major)` causes SPIRV-Cross
                    // to decorate each matrix member via
                    // DecorationColMajor=false, so only DecorationRowMajor
                    // reliably signals row_major on the member.
                    if (memberType.columns > 1) {
                        member.isRowMajor = compiler.has_member_decoration(
                            parentType.self, mi, spv::DecorationRowMajor);
                    }
                    // Detect array members.
                    if (!memberType.array.empty()) {
                        member.isArray = true;
                        if (memberType.array[0] > 0) {
                            member.arraySize = memberType.array[0];
                        }
                    }
                    // Block-member strides.
                    if (compiler.has_member_decoration(parentType.self, mi,
                            spv::DecorationArrayStride)) {
                        member.arrayStride = static_cast<GLint>(
                            compiler.get_member_decoration(parentType.self, mi,
                                spv::DecorationArrayStride));
                    }
                    if (compiler.has_member_decoration(parentType.self, mi,
                            spv::DecorationMatrixStride)) {
                        member.matrixStride = static_cast<GLint>(
                            compiler.get_member_decoration(parentType.self, mi,
                                spv::DecorationMatrixStride));
                    }
                    // Fallback array stride from declared-size when SPIR-V
                    // didn't decorate the member with DecorationArrayStride.
                    // That happens for array members of nested structs (the
                    // block-level std140 decoration flows to the outer
                    // struct's members but not to inner struct members' own
                    // array decorations — CTS
                    // `shaders.struct.uniform.nested_struct_array_*` ships
                    // `uniform S s[2]; struct S { ... T b[3]; ... };
                    // struct T { ... vec2 b[2]; };` and the innermost
                    // `vec2 b[2]` had stride=0, so
                    // `buildStageUniformBuffer`'s per-element unpadding
                    // loop never fired and element 1 stayed at the initial
                    // zero fill). The inner stride is still std140 because
                    // the whole block is std140; `size / arraySize` gives
                    // the correct value.
                    if (member.isArray && member.arraySize > 0 &&
                        member.arrayStride == 0 && member.size > 0) {
                        member.arrayStride = static_cast<GLint>(
                            member.size / static_cast<std::size_t>(member.arraySize));
                    }
                    rb.members.push_back(std::move(member));
                }
            };
            flattenMembers(type, "", 0);

            // Ensure byteSize covers all flattened members. SPIRV-Cross's
            // get_declared_struct_size can undercount for the last member
            // of a struct (it omits trailing padding — e.g., uvec4 reported
            // as 12 bytes instead of 16). Compute the true member extent
            // from the GL type's component count × 4 bytes.
            for (const auto& m : rb.members) {
                // Compute scalar component count from the GL type.
                std::size_t memberExtent = m.size;  // default fallback
                switch (m.type) {
                    case GL_FLOAT: case GL_INT: case GL_UNSIGNED_INT: case GL_BOOL:
                        memberExtent = 4; break;
                    case GL_FLOAT_VEC2: case GL_INT_VEC2: case GL_UNSIGNED_INT_VEC2: case GL_BOOL_VEC2:
                        memberExtent = 8; break;
                    case GL_FLOAT_VEC3: case GL_INT_VEC3: case GL_UNSIGNED_INT_VEC3: case GL_BOOL_VEC3:
                        memberExtent = 12; break;
                    case GL_FLOAT_VEC4: case GL_INT_VEC4: case GL_UNSIGNED_INT_VEC4: case GL_BOOL_VEC4:
                        memberExtent = 16; break;
                    // Matrices: major vectors × 16 in std140. Row-major
                    // rectangular matrices are reflected with RowMajor
                    // decoration, so their major vector count is rows.
                    case GL_FLOAT_MAT2:   memberExtent = 2 * 16; break;
                    case GL_FLOAT_MAT3:   memberExtent = 3 * 16; break;
                    case GL_FLOAT_MAT4:   memberExtent = 4 * 16; break;
                    case GL_FLOAT_MAT2x3: memberExtent = (m.isRowMajor ? 3 : 2) * 16; break;
                    case GL_FLOAT_MAT2x4: memberExtent = (m.isRowMajor ? 4 : 2) * 16; break;
                    case GL_FLOAT_MAT3x2: memberExtent = (m.isRowMajor ? 2 : 3) * 16; break;
                    case GL_FLOAT_MAT3x4: memberExtent = (m.isRowMajor ? 4 : 3) * 16; break;
                    case GL_FLOAT_MAT4x2: memberExtent = (m.isRowMajor ? 2 : 4) * 16; break;
                    case GL_FLOAT_MAT4x3: memberExtent = (m.isRowMajor ? 3 : 4) * 16; break;
                    default: break;
                }
                // For arrays, total extent = arraySize × stride (stride = vec4-aligned element)
                if (m.arraySize > 0) {
                    // Each array element is rounded up to vec4 alignment (16 bytes)
                    std::size_t elemAligned = (memberExtent + 15) & ~std::size_t(15);
                    memberExtent = m.arraySize * elemAligned;
                }
                std::size_t memberEnd = m.offset + memberExtent;
                if (memberEnd > rb.byteSize) {
                    rb.byteSize = (memberEnd + 15) & ~std::size_t(15);
                }
            }
            rb.byteSize = (rb.byteSize + 15) & ~std::size_t(15);

            result.uniformBlocks.push_back(std::move(rb));
            } // end for sortedUBOs
        } // end UBO block

        // Push-constant blocks (default-block uniforms from OpenGL).
        for (auto& pc : resources.push_constant_buffers) {
            ShaderReflection::ResourceBinding rb;
            rb.glBinding = 0;
            rb.metalBinding = bindings.uniformBufferBase;
            rb.name = pc.name;
            const auto& type = compiler.get_type(pc.base_type_id);
            rb.byteSize = compiler.get_declared_struct_size(type);
            rb.containsFp64 = spirvTypeUsesFp64(compiler, type);

            // Enumerate default-block members recursively. GLSL default
            // uniforms can include structs and arrays-of-structs; GL exposes
            // the flattened leaves via glGetUniformLocation, e.g.
            // `s[0].field`, not the top-level struct object.
            std::function<void(const spirv_cross::SPIRType&,
                               const std::string&,
                               std::size_t)> flattenDefaultMembers;
            flattenDefaultMembers =
                [&](const spirv_cross::SPIRType& parentType,
                    const std::string& prefix,
                    std::size_t baseOffset) {
                for (std::uint32_t mi = 0;
                     mi < parentType.member_types.size(); ++mi) {
                    const auto& memberType =
                        compiler.get_type(parentType.member_types[mi]);
                    const std::string memberName =
                        compiler.get_member_name(parentType.self, mi);
                    const std::size_t memberOffset = baseOffset +
                        compiler.type_struct_member_offset(parentType, mi);
                    const std::string qualifiedName = prefix.empty()
                        ? memberName : (prefix + "." + memberName);

                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        memberType.columns == 1 && memberType.array.empty()) {
                        flattenDefaultMembers(memberType, qualifiedName,
                                              memberOffset);
                        continue;
                    }
                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        !memberType.array.empty() && memberType.array[0] > 0) {
                        const std::size_t elemStride =
                            compiler.get_declared_struct_member_size(
                                parentType, mi) / memberType.array[0];
                        for (std::uint32_t ai = 0; ai < memberType.array[0];
                             ++ai) {
                            flattenDefaultMembers(
                                memberType,
                                qualifiedName + "[" + std::to_string(ai) + "]",
                                memberOffset + ai * elemStride);
                        }
                        continue;
                    }

                    if (!memberType.array.empty() &&
                        memberType.array.size() > 1 &&
                        memberType.basetype != spirv_cross::SPIRType::Struct) {
                        const std::uint32_t innermostDim =
                            memberType.array[0];
                        GLint baseArrayStride = 0;
                        try {
                            baseArrayStride = static_cast<GLint>(
                                compiler.type_struct_member_array_stride(parentType, mi));
                        } catch (...) {}
                        if (baseArrayStride <= 0 &&
                            compiler.has_member_decoration(
                                parentType.self, mi,
                                spv::DecorationArrayStride)) {
                            baseArrayStride = static_cast<GLint>(
                                compiler.get_member_decoration(
                                    parentType.self, mi,
                                    spv::DecorationArrayStride));
                        }
                        std::uint32_t totalCombos = 1;
                        for (std::size_t d = 1; d < memberType.array.size();
                             ++d) {
                            totalCombos *=
                                memberType.array[d] > 0 ? memberType.array[d] : 1;
                        }
                        const std::size_t memberTotalSize =
                            compiler.get_declared_struct_member_size(parentType, mi);
                        const std::size_t perEntryStride =
                            totalCombos > 0 && memberTotalSize > 0
                                ? memberTotalSize / totalCombos
                                : static_cast<std::size_t>(baseArrayStride);
                        const GLint innerArrayStride =
                            innermostDim > 0 && perEntryStride > 0
                                ? static_cast<GLint>(perEntryStride / innermostDim)
                                : baseArrayStride;
                        for (std::uint32_t combo = 0; combo < totalCombos;
                             ++combo) {
                            std::string subscript;
                            std::uint32_t remain = combo;
                            std::vector<std::uint32_t> indices;
                            for (std::size_t d = 1;
                                 d < memberType.array.size(); ++d) {
                                const std::uint32_t dimSize =
                                    memberType.array[d] > 0
                                        ? memberType.array[d] : 1;
                                indices.push_back(remain % dimSize);
                                remain /= dimSize;
                            }
                            for (auto it = indices.rbegin();
                                 it != indices.rend(); ++it) {
                                subscript += "[" + std::to_string(*it) + "]";
                            }

                            ShaderReflection::UniformMember member;
                            member.name = qualifiedName + subscript;
                            member.offset = memberOffset +
                                combo * perEntryStride;
                            member.size = perEntryStride;
                            member.type = spirvBaseTypeToGL(memberType);
                            member.containsFp64 =
                                spirvTypeUsesFp64(compiler, memberType);
                            rb.containsFp64 =
                                rb.containsFp64 || member.containsFp64;
                            member.isArray = true;
                            member.arraySize = innermostDim;
                            member.arrayStride = innerArrayStride;
                            if (memberType.columns > 1) {
                                member.isRowMajor =
                                    compiler.has_member_decoration(
                                        parentType.self, mi,
                                        spv::DecorationRowMajor);
                            }
                            if (compiler.has_member_decoration(
                                    parentType.self, mi,
                                    spv::DecorationMatrixStride)) {
                                member.matrixStride = static_cast<GLint>(
                                    compiler.get_member_decoration(
                                        parentType.self, mi,
                                        spv::DecorationMatrixStride));
                            }
                            rb.members.push_back(std::move(member));
                        }
                        continue;
                    }

                    ShaderReflection::UniformMember member;
                    member.name = qualifiedName;
                    member.offset = memberOffset;
                    member.size =
                        compiler.get_declared_struct_member_size(parentType, mi);
                    member.type = spirvBaseTypeToGL(memberType);
                    member.containsFp64 =
                        spirvTypeUsesFp64(compiler, memberType);
                    rb.containsFp64 = rb.containsFp64 || member.containsFp64;
                    if (!memberType.array.empty() && memberType.array[0] > 0) {
                        member.isArray = true;
                        member.arraySize = memberType.array[0];
                    }
                    if (compiler.has_member_decoration(
                            parentType.self, mi,
                            spv::DecorationArrayStride)) {
                        member.arrayStride = static_cast<GLint>(
                            compiler.get_member_decoration(
                                parentType.self, mi,
                                spv::DecorationArrayStride));
                        if (member.arraySize > 0 && member.arrayStride > 0) {
                            member.size = std::max<std::size_t>(
                                member.size,
                                static_cast<std::size_t>(member.arrayStride) *
                                    static_cast<std::size_t>(member.arraySize));
                        }
                    }
                    if (memberType.columns > 1) {
                        member.isRowMajor = compiler.has_member_decoration(
                            parentType.self, mi, spv::DecorationRowMajor);
                    }
                    if (compiler.has_member_decoration(
                            parentType.self, mi,
                            spv::DecorationMatrixStride)) {
                        member.matrixStride = static_cast<GLint>(
                            compiler.get_member_decoration(
                                parentType.self, mi,
                                spv::DecorationMatrixStride));
                    }
                    rb.members.push_back(std::move(member));
                }
            };
            flattenDefaultMembers(type, "", 0);
            for (const auto& member : rb.members) {
                rb.byteSize = std::max<std::size_t>(
                    rb.byteSize, member.offset + member.size);
            }

            result.uniformBlocks.push_back(std::move(rb));
        }

        // Sampled images.
        //
        // Step 7-3 follow-up: under argument_buffers mode, reflection's
        // metalBinding doubles as the argbuf `[[id(N)]]` slot so the
        // Metal-side bind code uses it directly without resource-type-
        // specific translation. The values here must match the
        // `msl_texture` / `msl_sampler` set by the translator's
        // `add_msl_resource_binding` calls (see the phase-7-2
        // consolidation comment in spirvToMSL):
        //
        //   sampled_images: msl_texture = 2*glBinding, sampler = +1
        //   storage_images: msl_texture = 128 + glBinding
        //   SSBOs:          msl_buffer  = 192 + glBinding
        //   UBOs:           msl_buffer  = 16 + seq  (same as direct)
        //
        // Direct-binding mode keeps the existing textureBase /
        // storageBufferBase sequential assignment so baseline Metal
        // slot layout is unchanged.
        //
        // Lifetime invariant: `APPGL_ENABLE_ARGUMENT_BUFFERS` is read
        // once per reflect() call, mirroring the equivalent check in
        // spirvToMSL(). Both run at glLinkProgram time (for a given
        // program) and nothing downstream re-reads the env var, so as
        // long as the env is set before linkProgram (which is how the
        // gate is used — set once at process start), reflection and
        // translation always agree. If the env var were toggled mid-
        // process, new programs would pick up the new mode; already-
        // linked programs retain their old mode until relinked.
        const bool useArgBufReflection = options.forceArgumentBuffers ||
            (std::getenv("APPGL_ENABLE_ARGUMENT_BUFFERS") != nullptr);
        // Sprint 8 B Cluster F F1 Day 5 (CKPT77): mirror spirvToMSL's
        // sequential allocator for the direct-binding path so the
        // reflected `metalBinding` matches the MSL-emitted
        // `[[texture(N)]]` slot. Sort by (glBinding, id) and walk a
        // running counter that advances by each entry's array size.
        // See the matching block in spirvToMSL above for the full
        // rationale. Argument-buffer mode keeps its 2*glBinding mapping.
        //
        // Day 9 (CKPT81): unified counter with storage-images so both
        // share Metal's per-stage texture slot pool (Apple Silicon
        // 31-cap). Walks sampled first, then storage, in lockstep with
        // spirvToMSL's `unifiedNextTextureSlot`.
        std::uint32_t unifiedNextTextureSlotR = bindings.textureBase;
        {
            struct SampledRefR {
                std::uint32_t glBinding;
                std::uint32_t id;
                std::uint32_t arraySize;
                spirv_cross::Resource* res;
            };
            std::vector<SampledRefR> sortedSampled;
            for (auto& img : resources.sampled_images) {
                if (isBindlessDescriptorTable(compiler, img)) {
                    continue;
                }
                SampledRefR r;
                r.glBinding = compiler.get_decoration(img.id, spv::DecorationBinding);
                r.id = img.id;
                const auto& imgType = compiler.get_type(img.type_id);
                // Every dimension counts: an array of arrays of resources is
                // one flattened array on the Metal side.
                r.arraySize = appglResourceArrayElementCount(compiler, imgType);
                r.res = &img;
                sortedSampled.push_back(r);
            }
            std::sort(sortedSampled.begin(), sortedSampled.end(),
                      [](const SampledRefR& a, const SampledRefR& b) {
                          if (a.glBinding != b.glBinding) return a.glBinding < b.glBinding;
                          return a.id < b.id;
                      });
            for (auto& entry : sortedSampled) {
                ShaderReflection::ResourceBinding rb;
                rb.glBinding = entry.glBinding;
                rb.uniformLocation =
                    compiler.has_decoration(entry.res->id, spv::DecorationLocation)
                        ? static_cast<GLint>(compiler.get_decoration(entry.res->id, spv::DecorationLocation))
                        : -1;
                rb.arraySize = entry.arraySize;
                const auto& sampledType = compiler.get_type(entry.res->type_id);
                rb.glType = sampledImageUniformTypeForType(compiler, sampledType);
                if (useArgBufReflection) {
                    rb.metalBinding = 2 * entry.glBinding;
                } else {
                    rb.metalBinding = unifiedNextTextureSlotR;
                    unifiedNextTextureSlotR += entry.arraySize;
                }
                rb.name = entry.res->name;
                result.sampledTextures.push_back(std::move(rb));
            }
        }

        // Storage images (imageLoad/imageStore targets). Distinct from
        // sampled textures because the GL binding model differs: storage
        // images are bound via glBindImageTexture(unit, tex, …), not via
        // a sampler uniform that names a texture unit. Dispatch-time
        // binding resolution iterates this list separately and looks up
        // imageBindings[glBinding] rather than a uniform value.
        //
        // Phase 7 cleanup (a): filter to ACTIVE storage images only.
        // A declared-but-unused `uniform image2D` would stay in
        // `resources.storage_images` but SPIRV-Cross's dead-code pass
        // drops it from the emitted MSL, so Metal's argument-encoder
        // reflection doesn't see it either. Pushing the inactive
        // binding into the GL-side list gave `ComputeDispatchInfo::
        // textures` entries whose `metalSlot` was outside the
        // encoder's enumerated index range, triggering
        //   "index (N) is outside of the valid index range [M, M]"
        // on `compute_shader.pipeline-post-fs` (shared GLSL source
        // with a #define-toggled input-image use, so the pre-fs
        // compile drops g_input_image but retains its declaration).
        auto activeStorageImages = compiler.get_active_interface_variables();
        auto storageImageAccesses =
            storageImageAccessVariables(spirv, wordCount, resources.storage_images);
        {
            // Mirror the (glBinding, id) sort used by spirvToMSL so
            // reflection's `metalBinding` lines up with each image's
            // MSL-declared `[[texture(N)]]` exactly. The sequential-
            // allocation path below depends on seeing the images in
            // the same deterministic order. See the phase-7
            // consolidation comment in spirvToMSL for the full
            // rationale — summary: (1) disjoint from sampled
            // textures via `storageImageBase`, (2) sequentially
            // packed so two images sharing a glBinding land at
            // distinct Metal slots, (3) runtime resolves via the
            // original `glBinding` (read from SPIR-V here) + any
            // glUniform1i override, not via `metalBinding`.
            struct StorageImgRef {
                std::uint32_t glBinding;
                std::uint32_t id;
                std::uint32_t arraySize = 1;
                bool multisample = false;
                bool multisampleArray = false;
                GLenum storageTarget = 0;
                GLenum glType = GL_IMAGE_2D;
                bool sparseRead = false;
                bool sparseWrite = false;
                bool nonWritable = false;
                bool nonReadable = false;
                bool containsFp64 = false;
                spirv_cross::Resource* res;
            };
            std::vector<StorageImgRef> sortedStorageImages;
            for (auto& img : resources.storage_images) {
                if (activeStorageImages.find(img.id) == activeStorageImages.end())
                    continue;
                if (isBindlessDescriptorTable(compiler, img))
                    continue;
                StorageImgRef r;
                r.glBinding = compiler.get_decoration(img.id, spv::DecorationBinding);
                r.id = img.id;
                const auto& varType = compiler.get_type(img.type_id);
                const auto& baseType = compiler.get_type(img.base_type_id);
                // Every dimension counts, as the allocators count them.
                r.arraySize = appglResourceArrayElementCount(compiler, varType);
                const auto& imageType =
                    varType.basetype == spirv_cross::SPIRType::Image
                        ? varType : baseType;
                r.multisample =
                    imageType.basetype == spirv_cross::SPIRType::Image &&
                    imageType.image.ms &&
                    imageType.image.dim == spv::Dim2D &&
                    imageType.image.sampled == 2;
                r.multisampleArray = r.multisample && imageType.image.arrayed;
                r.storageTarget = storageImageTargetForType(imageType);
                r.glType = storageImageUniformTypeForType(compiler, imageType);
                r.nonWritable =
                    compiler.has_decoration(img.id, spv::DecorationNonWritable);
                r.nonReadable =
                    compiler.has_decoration(img.id, spv::DecorationNonReadable);
                r.containsFp64 = spirvTypeUsesFp64(compiler, imageType);
                r.sparseRead =
                    storageImageAccesses.reads.find(img.id) !=
                        storageImageAccesses.reads.end() &&
                    sparseStorageImageSidecarTarget(r.storageTarget);
                r.sparseWrite =
                    storageImageAccesses.writes.find(img.id) !=
                        storageImageAccesses.writes.end() &&
                    sparseStorageImageSidecarTarget(r.storageTarget);
                r.res = &img;
                sortedStorageImages.push_back(r);
            }
            std::sort(sortedStorageImages.begin(), sortedStorageImages.end(),
                      [](const StorageImgRef& a, const StorageImgRef& b) {
                          if (a.glBinding != b.glBinding) return a.glBinding < b.glBinding;
                          return a.id < b.id;
                      });
            std::uint32_t nextArgBufStorageImageSlotR = 0;
            for (std::size_t i = 0; i < sortedStorageImages.size(); ++i) {
                const auto& entry = sortedStorageImages[i];
                ShaderReflection::ResourceBinding rb;
                // Preserve the ORIGINAL glBinding — runtime uses it
                // (plus any glUniform1i override) to pick the GL
                // image unit. metalBinding is the synthetic Metal
                // slot chosen by our sequential allocator.
                rb.glBinding = entry.glBinding;
                rb.uniformLocation =
                    compiler.has_decoration(entry.res->id, spv::DecorationLocation)
                        ? static_cast<GLint>(compiler.get_decoration(entry.res->id, spv::DecorationLocation))
                        : -1;
                rb.glType = entry.glType;
                rb.arraySize = entry.arraySize;
                if (useArgBufReflection) {
                    rb.metalBinding = 128 + nextArgBufStorageImageSlotR;
                    rb.metalAtomicBufferBinding =
                        bindings.storageImageAtomicBufferBase + static_cast<std::uint32_t>(i);
                    nextArgBufStorageImageSlotR += std::max<std::uint32_t>(
                        entry.arraySize, 1u);
                } else {
                    // CKPT81: shared pool with sampled images.
                    rb.metalBinding = unifiedNextTextureSlotR;
                    rb.metalAtomicBufferBinding =
                        bindings.storageImageAtomicBufferBase + static_cast<std::uint32_t>(i);
                    // As spirvToMSL allocates: an array takes one slot per
                    // element.
                    unifiedNextTextureSlotR +=
                        std::max<std::uint32_t>(entry.arraySize, 1u);
                }
                rb.name = entry.res->name;
                rb.multisampleStorageImage = entry.multisample;
                rb.multisampleStorageImageArray = entry.multisampleArray;
                rb.storageImageTarget = entry.storageTarget;
                rb.storageImageNonWritable = entry.nonWritable;
                rb.storageImageNonReadable = entry.nonReadable;
                rb.storageImageRestrict =
                    compiler.has_decoration(entry.id, spv::DecorationRestrict);
                rb.sparseStorageImageRead = entry.sparseRead;
                rb.sparseStorageImageWrite = entry.sparseWrite;
                rb.containsFp64 = entry.containsFp64;
                result.storageImages.push_back(std::move(rb));
            }
        }

        // Shader-storage buffer objects (GL 4.3+). Metal side: SSBOs live
        // in buffer slots above UBOs. Sequential allocation in glBinding-
        // sorted order, matching spirvToMSL's MSLResourceBinding setup
        // — a shader with `layout(binding=7)` gets Metal slot
        // storageBufferBase+1 (2nd in sorted order) even though the GL
        // binding is 7, because Metal only has 31 buffer slots total.
        //
        // First: collect and sort SSBOs by glBinding to match spirvToMSL.
        std::vector<std::pair<std::uint32_t, spirv_cross::Resource*>> sortedSSBOs;
        auto ssboActive = compiler.get_active_interface_variables();
        auto ssboAccesses =
            storageBufferAccessVariables(spirv, wordCount, resources.storage_buffers);
        for (auto& ssbo : resources.storage_buffers) {
            if (isAtomicCounterStorageBuffer(ssbo)) continue;
            sortedSSBOs.emplace_back(
                compiler.get_decoration(ssbo.id, spv::DecorationBinding), &ssbo);
        }
        std::sort(sortedSSBOs.begin(), sortedSSBOs.end(),
                  [](auto& a, auto& b) { return a.first < b.first; });
        std::uint32_t nextSSBOSlot = bindings.storageBufferBase;
        for (auto& ssboEntry : sortedSSBOs) {
            auto& ssbo = *ssboEntry.second;
            ShaderReflection::ResourceBinding rb;
            rb.glBinding = ssboEntry.first;
            {
                const auto& varType = compiler.get_type(ssbo.type_id);
                if (!varType.array.empty()) {
                    std::uint32_t count = 1;
                    for (const auto dim : varType.array) {
                        count *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                    }
                    rb.blockArraySize = count;
                    // Every dimension, outermost first (SPIRV-Cross lists the
                    // innermost first), so a two-dimensional block array names its
                    // instances the way the link and the draw lookups do.
                    for (std::size_t dimIndex = varType.array.size(); dimIndex > 0; --dimIndex) {
                        const auto dim = varType.array[dimIndex - 1];
                        rb.blockArrayDimensions.push_back(
                            dim > 0 ? static_cast<std::uint32_t>(dim) : 1u);
                    }
                }
            }
            const std::uint32_t slotSpan =
                rb.blockArraySize > 0 ? rb.blockArraySize : 1u;
            // Sprint 8 B Cluster F F1 Day 2 (CKPT74): track explicit
            // binding for SSBO block-array consecutive semantics.
            rb.hasExplicitBinding =
                compiler.has_decoration(ssbo.id, spv::DecorationBinding);
            // Step 7-3 follow-up: argbuf reflection mirror — see the
            // sampled_images block above for the full rationale. SSBOs
            // under argbuf live at [[id(192 + glBinding)]] inside
            // spvDescriptorSetBuffer0.
            if (useArgBufReflection) {
                rb.metalBinding = 192 + rb.glBinding;
            } else {
                rb.metalBinding = nextSSBOSlot;
                nextSSBOSlot += slotSpan;
            }
            rb.active = (ssboActive.find(ssbo.id) != ssboActive.end());
            rb.storageBufferWritten =
                ssboAccesses.writes.find(ssbo.id) != ssboAccesses.writes.end();
            const auto& ssboType = compiler.get_type(ssbo.base_type_id);
            rb.containsFp64 = spirvTypeUsesFp64(compiler, ssboType);
            const std::string typeName = compiler.get_name(ssboType.self);
            rb.name = typeName.empty() ? ssbo.name : typeName;
            rb.hasInstanceName = (!typeName.empty() && ssbo.name != typeName);
            // Block-array dimension: `buffer B { ... } e[2];` → 2.
            // Parallel to the UBO reflection path above. Drives the
            // per-instance block-entry expansion in mergeStorageBlocks and
            // reserves consecutive Metal slots matching SPIRV-Cross MSL.
            // byteSize is the block's BUFFER_DATA_SIZE (GL 4.6 section
            // 7.3.1.1): when the final member is an array with no declared
            // size, the minimum buffer size is computed as if the array held
            // one element, so one array stride of that member is counted.
            // It is not the size of the store a draw binds.
            try {
                rb.byteSize = compiler.get_declared_struct_size_runtime_array(ssboType, 1);
            } catch (...) {
                rb.byteSize = 0;
            }
            // Recursively flatten struct members. GL 4.6 §7.3.1.1:
            // each scalar/vector/matrix leaf is a separate buffer
            // variable. For `buffer B { UU a[3]; mat4 b; }`, UU
            // containing `U a;` containing `vec4 b;`, the flat
            // output contains "a[0].a.b", "a[0].a.c", etc. alongside
            // "b". CTS `program_interface_query.ssb-types` exercises
            // the nested case.
            // `topLevelArraySize` plumbed through recursion so every
            // nested leaf reports the GL 4.6 §7.3.1
            // GL_TOP_LEVEL_ARRAY_SIZE of its outermost block member.
            // Default 1 (scalar top). Set when we enter an array-of-
            // struct at the TOP LEVEL only (isTopLevel=true) so that
            // deeper arrays don't overwrite it.
            std::function<void(const spirv_cross::SPIRType&, const std::string&, std::size_t, GLint, GLint, bool)>
                flattenSSBO = [&](const spirv_cross::SPIRType& parentType,
                                   const std::string& prefix,
                                   std::size_t baseOffset,
                                   GLint topLevelArraySize,
                                   GLint topLevelArrayStride,
                                   bool isTopLevel) {
                for (std::uint32_t mi = 0; mi < parentType.member_types.size(); ++mi) {
                    const auto& memberType = compiler.get_type(parentType.member_types[mi]);
                    std::string memberName = compiler.get_member_name(parentType.self, mi);
                    std::size_t memberOffset = baseOffset;
                    try {
                        memberOffset += compiler.type_struct_member_offset(parentType, mi);
                    } catch (...) { /* unbounded-tail member — stays at baseOffset */ }

                    // SPIRV-Cross stores `type.array` innermost-first
                    // per OpTypeArray nesting. For GLSL `vec4 a[5][4][3]`
                    // the array is [3, 4, 5] — array[0] is the innermost
                    // dim (3), array.back() is the outermost (5).
                    const bool hasArr = !memberType.array.empty();
                    const std::uint32_t innermostDim = hasArr
                        ? memberType.array[0] : 0;
                    const std::uint32_t outermostDim = hasArr
                        ? memberType.array.back() : 0;
                    GLint reflectedArrayStride = 0;
                    if (hasArr) {
                        try {
                            reflectedArrayStride = static_cast<GLint>(
                                compiler.type_struct_member_array_stride(parentType, mi));
                        } catch (...) {}
                        if (reflectedArrayStride <= 0 &&
                            compiler.has_member_decoration(parentType.self, mi,
                                spv::DecorationArrayStride)) {
                            reflectedArrayStride = static_cast<GLint>(
                                compiler.get_member_decoration(parentType.self, mi,
                                    spv::DecorationArrayStride));
                        }
                    }

                    // Compute this member's effective top-level size:
                    // - at the top level, it's the member's own
                    //   outermost array dim (or 1 if not an array).
                    // - unbounded top-level arrays of scalars/vectors
                    //   (`data[]`) still report a top-level array size of 1;
                    //   the member's GL_ARRAY_SIZE below remains 0 to
                    //   represent the runtime array.
                    // - unbounded top-level arrays of structs (`s[]`) keep 0,
                    //   and nested leaves inherit that unsized top-level.
                    // - below the top level, inherit the incoming value.
                    GLint effTopLevel = topLevelArraySize;
                    GLint effTopLevelStride = topLevelArrayStride;
                    if (isTopLevel) {
                        if (!hasArr) {
                            effTopLevel = 1;
                            effTopLevelStride = 0;
                        } else if (outermostDim > 0) {
                            effTopLevel = static_cast<GLint>(outermostDim);
                            effTopLevelStride = reflectedArrayStride;
                        } else if (memberType.basetype == spirv_cross::SPIRType::Struct) {
                            effTopLevel = 0;  // unsized top-level struct array
                            effTopLevelStride = reflectedArrayStride;
                        } else {
                            effTopLevel = 1;  // runtime array, top-level member count
                            effTopLevelStride = reflectedArrayStride;
                        }
                    }

                    // Recurse into nested struct members.
                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        memberType.columns == 1 && memberType.array.empty()) {
                        std::string childPrefix = prefix.empty()
                            ? memberName : (prefix + "." + memberName);
                        flattenSSBO(memberType, childPrefix, memberOffset,
                                    effTopLevel, effTopLevelStride, false);
                        continue;
                    }
                    // Recurse into arrays of structs. SSBO buffer-variable
                    // enumeration exposes only the first element of an array
                    // member, including unsized tails (`s[]`), then recurses
                    // into that element's aggregate leaves.
                    if (memberType.basetype == spirv_cross::SPIRType::Struct &&
                        !memberType.array.empty()) {
                        std::string elemPrefix =
                            (prefix.empty() ? memberName : (prefix + "." + memberName)) + "[0]";
                        flattenSSBO(memberType, elemPrefix, memberOffset,
                                    effTopLevel, effTopLevelStride, false);
                        continue;
                    }

                    // Multi-dim array of non-struct (e.g. `vec4 a[5][4][3]`).
                    // GL 4.6 §7.3.1: expand all outer dims into separate
                    // entries, keep ONLY the innermost as the entry's
                    // arraySize. For `vec4 a[5][4][3]` (SPIR-V array =
                    // [3, 4, 5]): emit 5*4=20 entries named "a[i][j]"
                    // with arraySize=3, topLevelArraySize=5.
                    if (hasArr && memberType.array.size() > 1 &&
                        memberType.basetype != spirv_cross::SPIRType::Struct) {
                        // Outer dims are array[1..end-1] in SPIR-V order;
                        // walk them in reverse so we emit names in
                        // GLSL subscript order (outermost first).
                        GLint baseArrayStride = reflectedArrayStride;
                        // Total product of outer dims (dims above array[0]).
                        std::uint32_t totalCombos = 1;
                        for (std::size_t d = 1; d < memberType.array.size(); ++d) {
                            totalCombos *= (memberType.array[d] > 0 ? memberType.array[d] : 1);
                        }
                        // Total byte size of the whole multi-dim member
                        // — used to compute GL_TOP_LEVEL_ARRAY_STRIDE
                        // (bytes between outermost elements = total / outerDim).
                        std::size_t memberTotalSize = 0;
                        try {
                            memberTotalSize = compiler.get_declared_struct_member_size(parentType, mi);
                        } catch (...) {}
                        // Per-entry stride for offset bookkeeping: each
                        // flattened member represents one innermost array
                        // slice, while topLevelArrayStride below keeps the
                        // distance between outermost elements.
                        const GLint perEntryStride =
                            totalCombos > 0 && memberTotalSize > 0
                                ? static_cast<GLint>(memberTotalSize / totalCombos)
                                : baseArrayStride;
                        const GLint innerArrayStride =
                            innermostDim > 0 && perEntryStride > 0
                                ? perEntryStride / static_cast<GLint>(innermostDim)
                                : baseArrayStride;
                        GLint tlStride = 0;
                        if (outermostDim > 0 && memberTotalSize > 0) {
                            tlStride = static_cast<GLint>(memberTotalSize / outermostDim);
                        } else if (baseArrayStride > 0) {
                            tlStride = baseArrayStride;
                        }
                        for (std::uint32_t combo = 0; combo < totalCombos; ++combo) {
                            // Decompose `combo` into per-dim indices.
                            // combo layout: least-significant = innermost
                            // outer dim (array[1]). Reverse to get
                            // outermost-first subscript.
                            std::string subscript;
                            std::uint32_t remain = combo;
                            // Walk from innermost-outer (array[1]) up to
                            // outermost (array.back()). At each step
                            // capture the index modulo that dim.
                            std::vector<std::uint32_t> indices;
                            for (std::size_t d = 1; d < memberType.array.size(); ++d) {
                                const std::uint32_t dimSize =
                                    memberType.array[d] > 0 ? memberType.array[d] : 1;
                                indices.push_back(remain % dimSize);
                                remain /= dimSize;
                            }
                            // indices are innermost-outer first; reverse
                            // to outermost-first for GLSL "[i][j]..." order.
                            for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
                                subscript += "[" + std::to_string(*it) + "]";
                            }

                            ShaderReflection::UniformMember member;
                            member.name = (prefix.empty()
                                ? memberName : (prefix + "." + memberName)) + subscript;
                            member.offset = memberOffset + combo * perEntryStride;
                            member.size = perEntryStride;
                            member.type = spirvBaseTypeToGL(memberType);
                            member.containsFp64 = spirvTypeUsesFp64(compiler, memberType);
                            rb.containsFp64 = rb.containsFp64 || member.containsFp64;
                            member.topLevelArraySize = effTopLevel;
                            member.topLevelArrayStride = tlStride;
                            member.isArray = true;
                            member.arraySize = innermostDim;  // 0 for unbounded
                            member.arrayStride = innerArrayStride;
                            // Row-major decoration (matrix of array).
                            if (memberType.columns > 1) {
                                member.isRowMajor = compiler.has_member_decoration(
                                    parentType.self, mi, spv::DecorationRowMajor);
                            }
                            if (compiler.has_member_decoration(parentType.self, mi,
                                    spv::DecorationMatrixStride)) {
                                member.matrixStride = static_cast<GLint>(
                                    compiler.get_member_decoration(parentType.self, mi,
                                        spv::DecorationMatrixStride));
                            }
                            rb.members.push_back(std::move(member));
                        }
                        continue;
                    }

                    ShaderReflection::UniformMember member;
                    member.name = prefix.empty()
                        ? memberName : (prefix + "." + memberName);
                    member.offset = memberOffset;
                    try {
                        member.size = compiler.get_declared_struct_member_size(parentType, mi);
                    } catch (...) {
                        member.size = 0;  // unbounded tail
                    }
                    member.type = spirvBaseTypeToGL(memberType);
                    member.containsFp64 = spirvTypeUsesFp64(compiler, memberType);
                    rb.containsFp64 = rb.containsFp64 || member.containsFp64;
                    member.topLevelArraySize = effTopLevel;
                    member.topLevelArrayStride = effTopLevelStride;
                    // Row-major decoration (matrix members only).
                    if (memberType.columns > 1) {
                        member.isRowMajor = compiler.has_member_decoration(
                            parentType.self, mi, spv::DecorationRowMajor);
                    }
                    if (hasArr) {
                        member.isArray = true;
                        member.arraySize = innermostDim;  // 0 for unbounded
                    }
                    if (compiler.has_member_decoration(parentType.self, mi,
                            spv::DecorationArrayStride)) {
                        member.arrayStride = static_cast<GLint>(
                            compiler.get_member_decoration(parentType.self, mi,
                                spv::DecorationArrayStride));
                        // Single-dim top-level array member (e.g.
                        // `vec4 data[]` or `vec4 data[N]`): top-level
                        // stride equals the member's array stride.
                        if (isTopLevel) {
                            member.topLevelArrayStride = member.arrayStride;
                        }
                    }
                    if (hasArr && member.arrayStride == 0) {
                        member.arrayStride = reflectedArrayStride;
                    }
                    if (hasArr && member.arraySize > 0 &&
                        member.arrayStride == 0 && member.size > 0) {
                        member.arrayStride = static_cast<GLint>(
                            member.size / static_cast<std::size_t>(member.arraySize));
                    }
                    if (compiler.has_member_decoration(parentType.self, mi,
                            spv::DecorationMatrixStride)) {
                        member.matrixStride = static_cast<GLint>(
                            compiler.get_member_decoration(parentType.self, mi,
                                spv::DecorationMatrixStride));
                    }
                    rb.members.push_back(std::move(member));
                }
            };
            flattenSSBO(ssboType, "", 0, 1, 0, true);
            for (const auto& member : rb.members) {
                if (member.size == 0) {
                    continue;
                }
                rb.byteSize = std::max(
                    rb.byteSize,
                    member.offset + member.size);
            }
            rb.byteSize = (rb.byteSize + 15) & ~std::size_t(15);
            result.storageBuffers.push_back(std::move(rb));
        }

        // The stores and atomic operations of the module: the scan of the
        // storage buffers covers the counter blocks too, and a binary module's
        // counters in the AtomicCounter storage class count as written.
        result.writesBuffersOrImages =
            !ssboAccesses.writes.empty() ||
            !ssboAccesses.floatAtomics.empty() ||
            !storageImageAccesses.writes.empty() ||
            !storageImageAccesses.atomics.empty() ||
            !storageImageAccesses.passed.empty() ||
            !resources.atomic_counters.empty();

        // The coverage input of a fragment stage: the Input variable decorated
        // SampleMask, read by an instruction its entry point reaches. A module
        // whose instructions cannot be walked keeps the flag clear and the rest
        // of its reflection.
        if (compiler.get_execution_model() == spv::ExecutionModelFragment) {
            try {
                compiler.update_active_builtins();
                result.readsSampleMaskInput = compiler.has_active_builtin(
                    spv::BuiltInSampleMask, spv::StorageClassInput);
            } catch (...) {
                result.readsSampleMaskInput = false;
            }
            // GL_INTEL_conservative_rasterization: SPIR-V has no execution
            // mode for layout(inner_coverage) in; the front end names it in a
            // source-extension string of the fragment module.
            result.declaresInnerCoverage = spirvNamesInnerCoverage(spirv, wordCount);
        }

        // ARB_gl_spirv atomic counters: a binary module declares them in the
        // AtomicCounter storage class with Binding and Offset decorations.
        for (auto& counter : resources.atomic_counters) {
            ShaderReflection::ResourceBinding rb;
            rb.glBinding = compiler.has_decoration(counter.id, spv::DecorationBinding)
                ? compiler.get_decoration(counter.id, spv::DecorationBinding) : 0u;
            rb.hasExplicitBinding = compiler.has_decoration(counter.id, spv::DecorationBinding);
            rb.atomicCounterOffset = compiler.has_decoration(counter.id, spv::DecorationOffset)
                ? static_cast<GLint>(compiler.get_decoration(counter.id, spv::DecorationOffset)) : 0;
            rb.glType = GL_UNSIGNED_INT_ATOMIC_COUNTER;
            rb.name = counter.name;
            std::uint32_t flat = 1;
            try {
                const auto& counterType = compiler.get_type(counter.type_id);
                // spirv-cross lists array dimensions innermost first.
                for (std::size_t i = counterType.array.size(); i-- > 0;) {
                    const std::uint32_t dim = counterType.array[i] > 0 ? counterType.array[i] : 1u;
                    rb.arrayDims.push_back(dim);
                    flat *= dim;
                }
            } catch (...) {
            }
            rb.arraySize = flat;
            result.atomicCounters.push_back(std::move(rb));
        }

        // A counter block — glslang's lowering of GL-flavoured GLSL, or
        // lowerAtomicCounterVariables' of a binary module — lists one counter
        // per member; the link builds the UNIFORM / ATOMIC_COUNTER_BUFFER
        // entries of binary stages from these.
        for (auto& block : resources.storage_buffers) {
            std::uint32_t blockBinding = 0;
            bool isCounterBlock = atomicCounterBlockBindingFromName(block.name, blockBinding);
            if (!isCounterBlock) {
                try {
                    isCounterBlock = atomicCounterBlockBindingFromName(
                        compiler.get_name(compiler.get_type(block.base_type_id).self),
                        blockBinding);
                } catch (...) {
                }
            }
            if (!isCounterBlock) continue;
            try {
                const auto& blockType = compiler.get_type(block.base_type_id);
                for (std::uint32_t m = 0; m < blockType.member_types.size(); ++m) {
                    ShaderReflection::ResourceBinding rb;
                    rb.glBinding = blockBinding;
                    rb.hasExplicitBinding = true;
                    rb.atomicCounterOffset =
                        compiler.has_member_decoration(blockType.self, m, spv::DecorationOffset)
                            ? static_cast<GLint>(compiler.get_member_decoration(
                                  blockType.self, m, spv::DecorationOffset))
                            : 0;
                    rb.glType = GL_UNSIGNED_INT_ATOMIC_COUNTER;
                    rb.name = compiler.get_member_name(blockType.self, m);
                    const auto& memberType = compiler.get_type(blockType.member_types[m]);
                    std::uint32_t flat = 1;
                    for (std::size_t i = memberType.array.size(); i-- > 0;) {
                        const std::uint32_t dim = memberType.array[i] > 0 ? memberType.array[i] : 1u;
                        rb.arrayDims.push_back(dim);
                        flat *= dim;
                    }
                    rb.arraySize = flat;
                    result.atomicCounters.push_back(std::move(rb));
                }
            } catch (...) {
            }
        }

        // Check for gl_PointSize usage.
        for (auto& builtin : resources.stage_outputs) {
            if (compiler.has_decoration(builtin.id, spv::DecorationBuiltIn)) {
                auto builtinType = static_cast<spv::BuiltIn>(compiler.get_decoration(builtin.id, spv::DecorationBuiltIn));
                if (builtinType == spv::BuiltInPointSize) {
                    result.usesPointSize = true;
                }
                continue;
            }
            try {
                const auto& outType = compiler.get_type(builtin.type_id);
                if (outType.basetype == spirv_cross::SPIRType::Struct) {
                    bool builtinBlock = false;
                    for (std::uint32_t m = 0; m < outType.member_types.size(); ++m) {
                        if (compiler.has_member_decoration(outType.self, m, spv::DecorationBuiltIn)) { builtinBlock = true; break; }
                    }
                    if (builtinBlock) continue;
                }
                ShaderReflection::StageOutput out;
                out.name = builtin.name;
                out.glType = spirvBaseTypeToGL(outType);
                std::uint32_t flat = 1;
                for (const auto dim : outType.array) flat *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                out.arraySize = flat;
                out.isArray = !outType.array.empty();
                out.location = compiler.has_decoration(builtin.id, spv::DecorationLocation)
                    ? static_cast<GLint>(compiler.get_decoration(builtin.id, spv::DecorationLocation)) : -1;
                out.index = compiler.has_decoration(builtin.id, spv::DecorationIndex)
                    ? static_cast<GLint>(compiler.get_decoration(builtin.id, spv::DecorationIndex)) : 0;
                result.stageOutputs.push_back(std::move(out));
            } catch (...) {
            }
        }

        if (log != nullptr) {
            *log = "ok";
        }
    } catch (const spirv_cross::CompilerError& e) {
        if (log != nullptr) {
            *log = std::string("SPIRV-Cross reflection error: ") + e.what();
        }
    }
    return result;
}

ComputeExecutionModes extractComputeModes(const std::uint32_t* spirv, std::size_t wordCount) {
    ComputeExecutionModes modes;
    if (!spirv || wordCount < 5) return modes;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        // Extract local_size_x/y/z from ExecutionModeLocalSize — the only
        // reliable source for compute-shader thread group dimensions on
        // the Metal side. glslang emits this decoration for every compute
        // shader; if it somehow isn't present, the (1,1,1) defaults
        // above keep dispatchThreadgroups from receiving a zero size.
        const auto& bitset = compiler.get_execution_mode_bitset();
        if (bitset.get(spv::ExecutionModeLocalSize)) {
            modes.localSizeX = std::max<std::uint32_t>(1,
                compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 0));
            modes.localSizeY = std::max<std::uint32_t>(1,
                compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 1));
            modes.localSizeZ = std::max<std::uint32_t>(1,
                compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 2));
        }
        if (bitset.get(spv::ExecutionModeDerivativeGroupQuadsNV)) {
            modes.derivativeGroup = 1;
        } else if (bitset.get(spv::ExecutionModeDerivativeGroupLinearNV)) {
            modes.derivativeGroup = 2;
        }
    } catch (...) {}
    return modes;
}

namespace {

// The size and alignment of a type by the layout rules MeshStageModes states.
// False for a type those rules do not size.
bool meshStageMslLayoutOfType(const spirv_cross::Compiler& compiler,
                              const spirv_cross::SPIRType& type,
                              std::uint64_t& size, std::uint64_t& alignment) {
    if (type.pointer) {
        return false;
    }
    if (!type.array.empty()) {
        const bool literal = type.array_size_literal.empty() ||
                             type.array_size_literal.back();
        const std::uint32_t length = type.array.back();
        if (!literal || length == 0) {
            return false;
        }
        spirv_cross::SPIRType element = type;
        element.array.pop_back();
        if (!element.array_size_literal.empty()) {
            element.array_size_literal.pop_back();
        }
        std::uint64_t elementSize = 0;
        std::uint64_t elementAlignment = 1;
        if (!meshStageMslLayoutOfType(compiler, element, elementSize, elementAlignment)) {
            return false;
        }
        const std::uint64_t stride =
            (elementSize + elementAlignment - 1) / elementAlignment * elementAlignment;
        size = stride * length;
        alignment = elementAlignment;
        return true;
    }
    if (type.basetype == spirv_cross::SPIRType::Struct) {
        std::uint64_t offset = 0;
        std::uint64_t widest = 1;
        for (const auto memberTypeId : type.member_types) {
            std::uint64_t memberSize = 0;
            std::uint64_t memberAlignment = 1;
            if (!meshStageMslLayoutOfType(compiler, compiler.get_type(memberTypeId),
                                          memberSize, memberAlignment)) {
                return false;
            }
            offset = (offset + memberAlignment - 1) / memberAlignment * memberAlignment;
            offset += memberSize;
            widest = std::max(widest, memberAlignment);
        }
        size = (offset + widest - 1) / widest * widest;
        alignment = widest;
        return true;
    }
    std::uint64_t scalar = 0;
    switch (type.basetype) {
        case spirv_cross::SPIRType::Boolean:
        case spirv_cross::SPIRType::SByte:
        case spirv_cross::SPIRType::UByte:
            scalar = 1;
            break;
        case spirv_cross::SPIRType::Short:
        case spirv_cross::SPIRType::UShort:
        case spirv_cross::SPIRType::Half:
            scalar = 2;
            break;
        case spirv_cross::SPIRType::Int:
        case spirv_cross::SPIRType::UInt:
        case spirv_cross::SPIRType::Float:
            scalar = 4;
            break;
        case spirv_cross::SPIRType::Int64:
        case spirv_cross::SPIRType::UInt64:
        case spirv_cross::SPIRType::Double:
            scalar = 8;
            break;
        default:
            return false;
    }
    const std::uint64_t components =
        type.vecsize == 3 ? 4u : std::max<std::uint32_t>(type.vecsize, 1u);
    const std::uint64_t column = scalar * components;
    size = column * std::max<std::uint32_t>(type.columns, 1u);
    alignment = column;
    return true;
}

}  // namespace

MeshStageModes extractMeshStageModes(const std::uint32_t* spirv, std::size_t wordCount) {
    MeshStageModes modes;
    if (!spirv || wordCount < 5) return modes;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        const auto& bitset = compiler.get_execution_mode_bitset();
        if (bitset.get(spv::ExecutionModeLocalSize)) {
            modes.localSizeX = std::max<std::uint32_t>(1,
                compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 0));
            modes.localSizeY = std::max<std::uint32_t>(1,
                compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 1));
            modes.localSizeZ = std::max<std::uint32_t>(1,
                compiler.get_execution_mode_argument(spv::ExecutionModeLocalSize, 2));
        }
        if (bitset.get(spv::ExecutionModeOutputVertices)) {
            modes.maxVertices =
                compiler.get_execution_mode_argument(spv::ExecutionModeOutputVertices);
        }
        if (bitset.get(spv::ExecutionModeOutputPrimitivesEXT)) {
            modes.maxPrimitives =
                compiler.get_execution_mode_argument(spv::ExecutionModeOutputPrimitivesEXT);
        }
        if (bitset.get(spv::ExecutionModeOutputTrianglesEXT)) {
            modes.outputType = GL_TRIANGLES;
        } else if (bitset.get(spv::ExecutionModeOutputLinesEXT)) {
            modes.outputType = GL_LINES;
        } else {
            modes.outputType = GL_POINTS;
        }
        // The payload and shared variables are module-scope variables, so
        // every one of them precedes the module's first function.
        std::size_t at = 5;
        while (at < wordCount) {
            const std::uint32_t length = spirv[at] >> 16;
            const std::uint32_t opcode = spirv[at] & 0xffffu;
            if (length == 0 || at + length > wordCount ||
                opcode == static_cast<std::uint32_t>(spv::OpFunction)) {
                break;
            }
            if (opcode == static_cast<std::uint32_t>(spv::OpVariable) && length >= 4) {
                const std::uint32_t storage = spirv[at + 3];
                const bool payload = storage ==
                    static_cast<std::uint32_t>(spv::StorageClassTaskPayloadWorkgroupEXT);
                const bool shared = storage ==
                    static_cast<std::uint32_t>(spv::StorageClassWorkgroup);
                if (payload || shared) {
                    const auto& pointerType =
                        compiler.get_type(spirv_cross::TypeID(spirv[at + 1]));
                    const auto& valueType = pointerType.pointer
                        ? compiler.get_type(pointerType.parent_type)
                        : pointerType;
                    std::uint64_t size = 0;
                    std::uint64_t alignment = 1;
                    if (!meshStageMslLayoutOfType(compiler, valueType, size, alignment)) {
                        modes.sizesKnown = false;
                    } else if (payload) {
                        modes.payloadBytes += size;
                    } else {
                        modes.sharedBytes += size;
                    }
                }
            }
            at += length;
        }
    } catch (...) {
        modes.sizesKnown = false;
    }
    return modes;
}

std::vector<std::uint32_t> spirvPlacedInterfaceLocations(const std::uint32_t* spirv,
                                                         std::size_t wordCount,
                                                         bool outputs) {
    std::vector<std::uint32_t> placed;
    if (spirv == nullptr || wordCount < 5) {
        return placed;
    }
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        // The locations a type takes: an array its length times its element's,
        // a structure the sum of its members', a 64-bit vector of three or four
        // components two per column, anything else one per column.
        std::function<std::uint32_t(const spirv_cross::SPIRType&)> span =
            [&](const spirv_cross::SPIRType& type) -> std::uint32_t {
            if (!type.array.empty()) {
                spirv_cross::SPIRType element = type;
                element.array.pop_back();
                if (!element.array_size_literal.empty()) {
                    element.array_size_literal.pop_back();
                }
                const bool literal = type.array_size_literal.empty()
                    ? true
                    : type.array_size_literal.back();
                const std::uint32_t length =
                    literal && type.array.back() > 0 ? type.array.back() : 1u;
                return length * span(element);
            }
            if (type.basetype == spirv_cross::SPIRType::Struct) {
                std::uint32_t total = 0;
                for (const auto member : type.member_types) {
                    total += span(compiler.get_type(member));
                }
                return total > 0u ? total : 1u;
            }
            const bool is64 = type.basetype == spirv_cross::SPIRType::Double ||
                              type.basetype == spirv_cross::SPIRType::Int64 ||
                              type.basetype == spirv_cross::SPIRType::UInt64;
            const std::uint32_t perColumn = is64 && type.vecsize > 2u ? 2u : 1u;
            return (type.columns > 0u ? type.columns : 1u) * perColumn;
        };
        auto take = [&placed](std::uint32_t first, std::uint32_t count) {
            for (std::uint32_t k = 0; k < count; ++k) {
                placed.push_back(first + k);
            }
        };
        const spirv_cross::ShaderResources resources = compiler.get_shader_resources();
        const auto& variables = outputs ? resources.stage_outputs : resources.stage_inputs;
        for (const auto& variable : variables) {
            if (compiler.has_decoration(variable.id, spv::DecorationBuiltIn)) {
                continue;
            }
            const spirv_cross::SPIRType& type = compiler.get_type(variable.type_id);
            if (compiler.has_decoration(variable.id, spv::DecorationLocation)) {
                take(compiler.get_decoration(variable.id, spv::DecorationLocation), span(type));
                continue;
            }
            const spirv_cross::SPIRType& block = compiler.get_type(variable.base_type_id);
            if (block.basetype != spirv_cross::SPIRType::Struct) {
                continue;
            }
            for (std::uint32_t m = 0; m < block.member_types.size(); ++m) {
                if (compiler.has_member_decoration(block.self, m, spv::DecorationBuiltIn) ||
                    !compiler.has_member_decoration(block.self, m, spv::DecorationLocation)) {
                    continue;
                }
                take(compiler.get_member_decoration(block.self, m, spv::DecorationLocation),
                     span(compiler.get_type(block.member_types[m])));
            }
        }
    } catch (...) {
        placed.clear();
    }
    std::sort(placed.begin(), placed.end());
    placed.erase(std::unique(placed.begin(), placed.end()), placed.end());
    return placed;
}

namespace {

// One user varying of the vertex shader's outputs or of the evaluation
// shader's per-vertex inputs, as the forwarding control shader below needs
// it: the GLSL type text of one vertex's value (the evaluation side's
// per-vertex dimension removed), and the layout qualifiers to repeat.
struct ForwardingVarying {
    std::string name;       // the variable's name; a block's instance name
    std::string blockName;  // a block's type name; empty for a variable
    std::string members;    // a block's member declarations
    std::string type;       // a variable's type, arrays included
    bool hasLocation = false;
    std::uint32_t location = 0;
    bool lacksAnyLocation = false;  // neither the variable nor a member has one
};

// GLSL text of a scalar, vector or matrix of 32-bit float, int or uint;
// empty for anything else (64-bit, boolean, 16-bit and opaque types are left
// to the plain pass-through).
std::string forwardingScalarVectorMatrix(const spirv_cross::SPIRType& type) {
    if (type.width != 32 || type.vecsize < 1 || type.vecsize > 4 ||
        type.columns < 1 || type.columns > 4) {
        return std::string();
    }
    const char* scalar = nullptr;
    const char* prefix = nullptr;
    switch (type.basetype) {
        case spirv_cross::SPIRType::Float: scalar = "float"; prefix = "vec"; break;
        case spirv_cross::SPIRType::Int: scalar = "int"; prefix = "ivec"; break;
        case spirv_cross::SPIRType::UInt: scalar = "uint"; prefix = "uvec"; break;
        default: return std::string();
    }
    if (type.columns > 1) {
        if (type.basetype != spirv_cross::SPIRType::Float || type.vecsize < 2) {
            return std::string();
        }
        return type.columns == type.vecsize
            ? "mat" + std::to_string(type.columns)
            : "mat" + std::to_string(type.columns) + "x" + std::to_string(type.vecsize);
    }
    return type.vecsize == 1 ? std::string(scalar)
                             : std::string(prefix) + std::to_string(type.vecsize);
}

// "T name[a][b]" for a scalar, vector or matrix type or an array of one with
// literal sizes; `dropOutermost` removes the evaluation stage's per-vertex
// dimension. False for any other type.
bool forwardingDeclarator(const spirv_cross::Compiler& compiler, std::uint32_t typeId,
                          bool dropOutermost, std::string& base, std::string& dims) {
    const spirv_cross::SPIRType& type = compiler.get_type(typeId);
    if (type.pointer || type.basetype == spirv_cross::SPIRType::Struct) {
        return false;
    }
    std::size_t count = type.array.size();
    if (dropOutermost) {
        if (count == 0) {
            return false;
        }
        --count;
    }
    dims.clear();
    // SPIRV-Cross keeps the outermost dimension last; GLSL writes it first.
    for (std::size_t i = count; i-- > 0;) {
        if (i < type.array_size_literal.size() && !type.array_size_literal[i]) {
            return false;
        }
        if (type.array[i] == 0) {
            return false;
        }
        dims += "[" + std::to_string(type.array[i]) + "]";
    }
    base = forwardingScalarVectorMatrix(type);
    return !base.empty();
}

// The per-vertex built-in block both kernels' records carry when it is
// active: gl_Position, gl_PointSize and a one-element gl_ClipDistance, in that
// order (the members the pass-through control shader's own blocks have).
bool forwardingIsDefaultPerVertexBlock(const spirv_cross::Compiler& compiler,
                                       const spirv_cross::SPIRType& block) {
    static const spv::BuiltIn kMembers[] = {
        spv::BuiltInPosition, spv::BuiltInPointSize, spv::BuiltInClipDistance};
    if (block.member_types.size() != 3) {
        return false;
    }
    for (std::uint32_t m = 0; m < 3; ++m) {
        if (!compiler.has_member_decoration(block.self, m, spv::DecorationBuiltIn) ||
            compiler.get_member_decoration(block.self, m, spv::DecorationBuiltIn) != kMembers[m]) {
            return false;
        }
    }
    const spirv_cross::SPIRType& clip = compiler.get_type(block.member_types[2]);
    return clip.array.size() == 1 && clip.array[0] == 1;
}

bool forwardingIsBuiltIn(const spirv_cross::Compiler& compiler, std::uint32_t varId) {
    if (compiler.has_decoration(varId, spv::DecorationBuiltIn)) {
        return true;
    }
    const spirv_cross::SPIRType& type = compiler.get_type_from_variable(varId);
    return type.basetype == spirv_cross::SPIRType::Struct && !type.member_types.empty() &&
           compiler.has_member_decoration(type.self, 0, spv::DecorationBuiltIn);
}

// The user varyings of one side: the vertex shader's outputs, or the
// evaluation shader's per-vertex inputs (`patch` inputs are not per vertex
// and are left out). False when one of them is outside the forms written
// here, or when the evaluation shader declares a per-vertex input its body
// does not read (that layout is not paired by the control kernel's
// consumption split).
bool forwardingVaryings(const spirv_cross::Compiler& compiler, bool evaluationInputs,
                        std::vector<ForwardingVarying>& out, bool& perVertexActive,
                        std::string& why) {
    perVertexActive = false;
    const spv::StorageClass storage =
        evaluationInputs ? spv::StorageClassInput : spv::StorageClassOutput;
    const auto active = compiler.get_active_interface_variables();
    const auto entryPoints = compiler.get_entry_points_and_stages();
    if (entryPoints.size() != 1) {
        why = "not one entry point";
        return false;
    }
    const spirv_cross::SPIREntryPoint& entry =
        compiler.get_entry_point(entryPoints.front().name, entryPoints.front().execution_model);
    for (const spirv_cross::VariableID varId : entry.interface_variables) {
        if (compiler.get_storage_class(varId) != storage) {
            continue;
        }
        if (forwardingIsBuiltIn(compiler, varId)) {
            if (active.count(varId) == 0) {
                continue;
            }
            const spirv_cross::SPIRType& ptr = compiler.get_type_from_variable(varId);
            const spirv_cross::SPIRType& data = compiler.get_type(ptr.parent_type);
            const bool block = data.basetype == spirv_cross::SPIRType::Struct ||
                               (!data.array.empty() &&
                                compiler.get_type(data.parent_type).basetype ==
                                    spirv_cross::SPIRType::Struct);
            if (block) {
                const spirv_cross::SPIRType& blockType =
                    data.array.empty() ? data : compiler.get_type(data.parent_type);
                if (!forwardingIsDefaultPerVertexBlock(compiler, blockType)) {
                    why = "a per-vertex built-in block other than the default one";
                    return false;
                }
                perVertexActive = true;
            } else if (!evaluationInputs) {
                // gl_Layer, gl_ViewportIndex and the like take a place in the
                // vertex kernel's record that the control kernel would not.
                why = "a vertex output built-in outside the per-vertex block";
                return false;
            }
            continue;
        }
        if (compiler.has_decoration(varId, spv::DecorationPatch)) {
            if (evaluationInputs) {
                continue;
            }
            why = "a vertex output carries patch";
            return false;
        }
        if (compiler.has_decoration(varId, spv::DecorationComponent)) {
            why = "a component qualifier";
            return false;
        }
        if (evaluationInputs && active.count(varId) == 0) {
            why = "an evaluation input the body does not read";
            return false;
        }
        ForwardingVarying v;
        v.name = compiler.get_name(varId);
        if (v.name.empty() || v.name.compare(0, 12, "appgl_tcs_in") == 0) {
            why = "a nameless or reserved name";
            return false;
        }
        v.hasLocation = compiler.has_decoration(varId, spv::DecorationLocation);
        if (v.hasLocation) {
            v.location = compiler.get_decoration(varId, spv::DecorationLocation);
        }
        // A variable's type is a pointer; its pointee is the data type.
        const std::uint32_t typeId = compiler.get_type_from_variable(varId).parent_type;
        const spirv_cross::SPIRType& varType = compiler.get_type(typeId);
        const spirv_cross::SPIRType* blockType = &varType;
        if (evaluationInputs) {
            if (varType.array.empty()) {
                why = "a per-vertex input that is not an array";
                return false;
            }
            blockType = &compiler.get_type(varType.parent_type);
        }
        if (blockType->basetype == spirv_cross::SPIRType::Struct) {
            if (!compiler.has_decoration(blockType->self, spv::DecorationBlock) ||
                (evaluationInputs && blockType->array.size() + 1 != varType.array.size()) ||
                (!evaluationInputs && !varType.array.empty())) {
                why = "a structure or an array of blocks";
                return false;
            }
            v.blockName = compiler.get_name(blockType->self);
            if (v.blockName.empty()) {
                why = "a nameless block";
                return false;
            }
            bool anyMemberLocation = false;
            for (std::uint32_t m = 0; m < blockType->member_types.size(); ++m) {
                if (compiler.has_member_decoration(blockType->self, m, spv::DecorationComponent) ||
                    compiler.has_member_decoration(blockType->self, m, spv::DecorationBuiltIn) ||
                    compiler.has_member_decoration(blockType->self, m, spv::DecorationPatch)) {
                    why = "a block member with a component, built-in or patch qualifier";
                    return false;
                }
                std::string base, dims;
                if (!forwardingDeclarator(compiler, blockType->member_types[m], false, base, dims)) {
                    why = "a block member outside the forms written here";
                    return false;
                }
                const std::string memberName = compiler.get_member_name(blockType->self, m);
                if (memberName.empty()) {
                    why = "a nameless block member";
                    return false;
                }
                std::string qualifier;
                if (compiler.has_member_decoration(blockType->self, m, spv::DecorationLocation)) {
                    anyMemberLocation = true;
                    qualifier = "layout(location = " +
                        std::to_string(compiler.get_member_decoration(
                            blockType->self, m, spv::DecorationLocation)) + ") ";
                }
                v.members += "    " + qualifier + base + " " + memberName + dims + ";\n";
            }
            v.lacksAnyLocation = !v.hasLocation && !anyMemberLocation;
        } else {
            std::string base, dims;
            if (!forwardingDeclarator(compiler, typeId, evaluationInputs, base, dims)) {
                why = "a varying outside the forms written here";
                return false;
            }
            v.type = base + dims;
            v.lacksAnyLocation = !v.hasLocation;
        }
        out.push_back(std::move(v));
    }
    return true;
}

}  // namespace

std::string synthesizeForwardingTessControlSource(const std::uint32_t* vsSpirv, std::size_t vsWords,
                                                  const std::uint32_t* tesSpirv, std::size_t tesWords,
                                                  std::string* reason) {
    std::string why;
    std::string source;
    try {
        if (vsSpirv == nullptr || vsWords < 5 || tesSpirv == nullptr || tesWords < 5) {
            why = "no module";
        } else {
            spirv_cross::Compiler vs(vsSpirv, vsWords);
            spirv_cross::Compiler tes(tesSpirv, tesWords);
            std::vector<ForwardingVarying> outputs;
            std::vector<ForwardingVarying> inputs;
            bool vsPerVertex = false;
            bool tesPerVertex = false;
            if (forwardingVaryings(vs, false, outputs, vsPerVertex, why) &&
                forwardingVaryings(tes, true, inputs, tesPerVertex, why)) {
                if (inputs.empty()) {
                    why = "no per-vertex user input";
                } else if (inputs.size() != outputs.size()) {
                    why = "the vertex outputs and the evaluation inputs do not pair one to one";
                }
                // Every vertex output takes its place in the kernels' records by
                // location; one placed by none is ordered only when it is alone.
                for (const ForwardingVarying& o : outputs) {
                    if (why.empty() && o.lacksAnyLocation && outputs.size() != 1) {
                        why = "a vertex output without a location beside another";
                    }
                }
                std::string declarations;
                std::string copies;
                std::vector<bool> used(outputs.size(), false);
                for (std::size_t k = 0; why.empty() && k < inputs.size(); ++k) {
                    const ForwardingVarying& in = inputs[k];
                    // Section 7.4.1: a block pairs by its block name, a variable
                    // by its name; the types must be the same.
                    std::size_t match = outputs.size();
                    for (std::size_t j = 0; j < outputs.size(); ++j) {
                        const ForwardingVarying& o = outputs[j];
                        const bool same = in.blockName.empty()
                            ? (o.blockName.empty() && o.name == in.name)
                            : (o.blockName == in.blockName);
                        if (same) {
                            match = j;
                            break;
                        }
                    }
                    if (match == outputs.size() || used[match]) {
                        why = "an evaluation input without its vertex output";
                        break;
                    }
                    const ForwardingVarying& o = outputs[match];
                    if (o.type != in.type || o.members != in.members) {
                        why = "a vertex output whose type differs from its evaluation input";
                        break;
                    }
                    used[match] = true;
                    const std::string from = "appgl_tcs_in" + std::to_string(k);
                    auto layout = [](const ForwardingVarying& v) {
                        return v.hasLocation
                            ? "layout(location = " + std::to_string(v.location) + ") "
                            : std::string();
                    };
                    if (in.blockName.empty()) {
                        const std::size_t bracket = in.type.find('[');
                        const std::string base = in.type.substr(0, bracket);
                        const std::string dims =
                            bracket == std::string::npos ? std::string() : in.type.substr(bracket);
                        declarations += layout(o) + "in " + base + " " + from + "[]" + dims + ";\n";
                        declarations += layout(in) + "out " + base + " " + in.name + "[]" + dims + ";\n";
                        copies += "        " + in.name + "[gl_InvocationID] = " + from +
                                  "[gl_InvocationID];\n";
                    } else {
                        declarations += layout(o) + "in " + in.blockName + " {\n" + o.members +
                                        "} " + from + "[];\n";
                        declarations += layout(in) + "out " + in.blockName + " {\n" + in.members +
                                        "} " + in.name + "[];\n";
                        std::size_t at = 0;
                        while (at < in.members.size()) {
                            const std::size_t end = in.members.find(";\n", at);
                            std::string line = in.members.substr(at, end - at);
                            const std::size_t bracket = line.find('[');
                            line = line.substr(0, bracket);
                            const std::string member = line.substr(line.rfind(' ') + 1);
                            copies += "        " + in.name + "[gl_InvocationID]." + member + " = " +
                                      from + "[gl_InvocationID]." + member + ";\n";
                            at = end + 2;
                        }
                    }
                }
                if (why.empty()) {
                    // Each kernel record holds the per-vertex built-ins exactly
                    // when its stage uses them: read gl_in only when the vertex
                    // shader writes the block, write gl_out only when the
                    // evaluation shader reads it. Section 11.2.3.1 leaves an
                    // input no earlier stage writes undefined.
                    std::string position;
                    if (vsPerVertex && tesPerVertex) {
                        position = "        gl_out[gl_InvocationID].gl_Position = "
                                   "gl_in[gl_InvocationID].gl_Position;\n";
                    } else if (vsPerVertex) {
                        position = "        vec4 appgl_tcs_position = "
                                   "gl_in[gl_InvocationID].gl_Position;\n";
                    } else if (tesPerVertex) {
                        position = "        gl_out[gl_InvocationID].gl_Position = vec4(0.0);\n";
                    }
                    source =
                        "#version 450 core\n"
                        "layout (vertices = 32) out;\n" +
                        declarations +
                        "void main() {\n"
                        "    if (gl_InvocationID < gl_PatchVerticesIn) {\n" +
                        position +
                        copies +
                        "    }\n"
                        "    if (gl_InvocationID == 0) {\n"
                        "        gl_TessLevelOuter[0] = 1.0;\n"
                        "        gl_TessLevelOuter[1] = 1.0;\n"
                        "        gl_TessLevelOuter[2] = 1.0;\n"
                        "        gl_TessLevelOuter[3] = 1.0;\n"
                        "        gl_TessLevelInner[0] = 1.0;\n"
                        "        gl_TessLevelInner[1] = 1.0;\n"
                        "    }\n"
                        "}\n";
                }
            }
        }
    } catch (const std::exception& e) {
        why = std::string("module not parsed: ") + e.what();
        source.clear();
    }
    if (reason != nullptr) {
        *reason = source.empty() ? why : std::string();
    }
    return source;
}

TessellationModes extractTessellationModes(const std::uint32_t* spirv, std::size_t wordCount) {
    TessellationModes modes;
    if (!spirv || wordCount < 5) return modes;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        auto& bitset = compiler.get_execution_mode_bitset();

        // TCS: output vertices
        if (bitset.get(spv::ExecutionModeOutputVertices)) {
            modes.outputVertices = static_cast<int>(
                compiler.get_execution_mode_argument(spv::ExecutionModeOutputVertices));
        }

        // TES: primitive mode
        if (bitset.get(spv::ExecutionModeTriangles))
            modes.genMode = GL_TRIANGLES;
        else if (bitset.get(spv::ExecutionModeQuads))
            modes.genMode = GL_QUADS;
        else if (bitset.get(spv::ExecutionModeIsolines))
            modes.genMode = GL_ISOLINES;

        // TES: spacing
        if (bitset.get(spv::ExecutionModeSpacingEqual))
            modes.genSpacing = GL_EQUAL;
        else if (bitset.get(spv::ExecutionModeSpacingFractionalEven))
            modes.genSpacing = GL_FRACTIONAL_EVEN;
        else if (bitset.get(spv::ExecutionModeSpacingFractionalOdd))
            modes.genSpacing = GL_FRACTIONAL_ODD;

        // TES: vertex ordering
        if (bitset.get(spv::ExecutionModeVertexOrderCw))
            modes.genVertexOrder = GL_CW;
        else
            modes.genVertexOrder = GL_CCW;

        // TES: point mode
        modes.pointMode = bitset.get(spv::ExecutionModePointMode);
    } catch (...) {}
    return modes;
}

namespace {

constexpr std::uint64_t kSaturatedComponentCount =
    std::numeric_limits<std::uint64_t>::max();

std::uint64_t saturatingComponentProduct(std::uint64_t lhs, std::uint64_t rhs) {
    if (lhs == 0 || rhs == 0) return 0;
    if (lhs > kSaturatedComponentCount / rhs) return kSaturatedComponentCount;
    return lhs * rhs;
}

std::uint64_t saturatingComponentSum(std::uint64_t lhs, std::uint64_t rhs) {
    if (lhs > kSaturatedComponentCount - rhs) return kSaturatedComponentCount;
    return lhs + rhs;
}

// The components a variable of this type takes in a stage interface or in a
// default uniform block: one per component of a scalar, vector or matrix,
// two for a 64-bit component, times the elements of each array dimension (a
// dimension sized by a specialization constant takes the constant's value),
// summed over the members of a structure or block, built-in members left
// out. Saturates instead of wrapping.
std::uint64_t interfaceTypeComponentCount(const spirv_cross::Compiler& compiler,
                                          std::uint32_t typeId) {
    const spirv_cross::SPIRType& type = compiler.get_type(typeId);
    std::uint64_t elements = 1;
    for (std::size_t i = 0; i < type.array.size(); ++i) {
        std::uint64_t extent = type.array[i];
        if (i < type.array_size_literal.size() &&
            !type.array_size_literal[i]) {
            extent = compiler.get_constant(type.array[i]).scalar();
        }
        elements = saturatingComponentProduct(elements, extent);
    }

    std::uint64_t components = 0;
    if (type.basetype == spirv_cross::SPIRType::Struct) {
        for (std::uint32_t i = 0; i < type.member_types.size(); ++i) {
            if (compiler.has_member_decoration(
                    type.self, i, spv::DecorationBuiltIn)) {
                continue;
            }
            components = saturatingComponentSum(
                components,
                interfaceTypeComponentCount(compiler, type.member_types[i]));
        }
    } else {
        const std::uint64_t scalarSlots =
            std::max<std::uint64_t>(1, (type.width + 31u) / 32u);
        components = saturatingComponentProduct(
            scalarSlots, std::max<std::uint64_t>(1, type.vecsize));
        components = saturatingComponentProduct(
            components, std::max<std::uint64_t>(1, type.columns));
    }
    return saturatingComponentProduct(components, elements);
}

}  // namespace

StageOutputComponentCount ShaderTranslator::reflectStageOutputComponentCount(
    const std::uint32_t* spirv, std::size_t wordCount) const
{
    StageOutputComponentCount out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        const auto resources = compiler.get_shader_resources();
        for (const auto& resource : resources.stage_outputs) {
            if (compiler.has_decoration(resource.id,
                                        spv::DecorationBuiltIn)) {
                continue;
            }
            out.userComponents = saturatingComponentSum(
                out.userComponents,
                interfaceTypeComponentCount(compiler, resource.type_id));
        }
        out.valid = true;
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

StageOutputStreams ShaderTranslator::reflectOutputStreams(
    const std::uint32_t* spirv, std::size_t wordCount) const
{
    StageOutputStreams out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        const auto resources = compiler.get_shader_resources();
        auto add = [&](const std::string& name, std::uint32_t stream) {
            if (!name.empty()) {
                out.outputs.push_back({name, stream});
            }
        };
        for (const auto& resource : resources.stage_outputs) {
            const std::uint32_t variableStream =
                compiler.has_decoration(resource.id, spv::DecorationStream)
                    ? compiler.get_decoration(resource.id, spv::DecorationStream)
                    : 0u;
            const std::string& variableName = compiler.get_name(resource.id);
            const spirv_cross::SPIRType& type =
                compiler.get_type(resource.base_type_id);
            if (type.basetype != spirv_cross::SPIRType::Struct ||
                !compiler.has_decoration(type.self, spv::DecorationBlock)) {
                add(variableName, variableStream);
                continue;
            }
            const std::string& blockName = compiler.get_name(type.self);
            for (std::uint32_t member = 0;
                 member < static_cast<std::uint32_t>(type.member_types.size());
                 ++member) {
                const std::uint32_t stream =
                    compiler.has_member_decoration(type.self, member,
                                                   spv::DecorationStream)
                        ? compiler.get_member_decoration(type.self, member,
                                                         spv::DecorationStream)
                        : variableStream;
                const std::string& memberName =
                    compiler.get_member_name(type.self, member);
                if (memberName.empty()) {
                    continue;
                }
                if (!blockName.empty()) {
                    add(blockName + "." + memberName, stream);
                }
                if (variableName.empty()) {
                    add(memberName, stream);
                }
            }
        }
        out.valid = true;
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

StageVariableComponents ShaderTranslator::reflectStageInputComponents(
    const std::uint32_t* spirv, std::size_t wordCount,
    const TranslatorOptions& options) const
{
    StageVariableComponents out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        applySpirvModuleOptions(compiler, options);
        // Only the inputs some instruction of the entry point reaches: an
        // input that is declared and never read takes nothing.
        const auto read = compiler.get_active_interface_variables();
        const auto resources = compiler.get_shader_resources(read);
        for (const auto& resource : resources.stage_inputs) {
            if (compiler.has_decoration(resource.id,
                                        spv::DecorationBuiltIn)) {
                continue;
            }
            out.variables.push_back(
                {resource.name,
                 interfaceTypeComponentCount(compiler, resource.type_id)});
        }
        out.valid = true;
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

StageVariableComponents ShaderTranslator::reflectStageOutputComponents(
    const std::uint32_t* spirv, std::size_t wordCount,
    const TranslatorOptions& options) const
{
    StageVariableComponents out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        applySpirvModuleOptions(compiler, options);
        // Only the outputs some instruction of the entry point reaches: an
        // output that is declared and never written is not active.
        const auto written = compiler.get_active_interface_variables();
        const auto resources = compiler.get_shader_resources(written);
        for (const auto& resource : resources.stage_outputs) {
            if (compiler.has_decoration(resource.id,
                                        spv::DecorationBuiltIn)) {
                continue;
            }
            out.variables.push_back(
                {resource.name,
                 interfaceTypeComponentCount(compiler, resource.type_id)});
        }
        out.valid = true;
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

StageVariableComponents ShaderTranslator::reflectDefaultUniformComponents(
    const std::uint32_t* spirv, std::size_t wordCount) const
{
    StageVariableComponents out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        const auto resources = compiler.get_shader_resources();
        for (const auto& block : resources.uniform_buffers) {
            if (!isDefaultUniformBlockResource(compiler, block)) {
                continue;
            }
            const spirv_cross::SPIRType& blockType =
                compiler.get_type(block.base_type_id);
            // One range per member some access chain of the entry point
            // reaches; a member that is only declared takes no space.
            for (const auto& range : compiler.get_active_buffer_ranges(block.id)) {
                if (range.index >= blockType.member_types.size()) {
                    continue;
                }
                out.variables.push_back(
                    {compiler.get_member_name(blockType.self, range.index),
                     interfaceTypeComponentCount(
                         compiler, blockType.member_types[range.index])});
            }
        }
        out.valid = true;
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

ClipCullDistanceCounts ShaderTranslator::reflectClipCullDistances(
    const std::uint32_t* spirv, std::size_t wordCount) const
{
    ClipCullDistanceCounts out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::Compiler compiler(spirv, wordCount);
        compiler.update_active_builtins();
        const auto resources = compiler.get_shader_resources();
        // The elements of one array: a variable's, or a block member's (the
        // per-vertex array of a gl_in or gl_out block is not the member's).
        auto elements = [&](const spirv_cross::BuiltInResource& builtin,
                            spv::StorageClass storage) -> std::uint32_t {
            const spirv_cross::SPIRType& type =
                compiler.get_type(builtin.value_type_id);
            if (type.array.empty() || type.array_size_literal.empty() ||
                !type.array_size_literal.back()) {
                return 0;
            }
            const std::uint32_t length = type.array.back();
            if (length > 1 ||
                compiler.has_active_builtin(builtin.builtin, storage)) {
                return length;
            }
            return 0;
        };
        for (const auto& builtin : resources.builtin_inputs) {
            if (builtin.builtin == spv::BuiltInClipDistance) {
                out.inputClip = std::max(
                    out.inputClip, elements(builtin, spv::StorageClassInput));
            } else if (builtin.builtin == spv::BuiltInCullDistance) {
                out.inputCull = std::max(
                    out.inputCull, elements(builtin, spv::StorageClassInput));
            }
        }
        for (const auto& builtin : resources.builtin_outputs) {
            if (builtin.builtin == spv::BuiltInClipDistance) {
                out.outputClip = std::max(
                    out.outputClip, elements(builtin, spv::StorageClassOutput));
            } else if (builtin.builtin == spv::BuiltInCullDistance) {
                out.outputCull = std::max(
                    out.outputCull, elements(builtin, spv::StorageClassOutput));
            }
        }
        out.valid = true;
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

// Phase 6 [metal-tess-TF]: reflect the TES output struct layout under
// the same SPIRV-Cross options that the TES-as-compute MSL translation
// uses. Returns member names + byte offsets so the transform-feedback
// writer can locate each GL-declared TF varying by name in the emitted
// `main0_out` struct and copy the per-vertex bytes to the bound TF
// buffer.
//
// As of `6feb2fa` (third_party: SPIRV-Cross MSL introspection helper),
// SPIRV-Cross exposes `CompilerMSL::get_msl_interface_layout(...)`
// returning the canonical member list that the compiler actually emits.
// This replaces the hand-rolled reconstruction (~225 lines previously)
// with a direct query — eliminates the whole class of "AppGL mirrors
// SPIRV-Cross logic and silently decays as patches evolve" bugs that
// surfaced in T4C as the 32B-per-vertex stride drift on
// data_pass_through-class shapes.
StageOutputLayout ShaderTranslator::reflectStageOutputLayout(
    const std::uint32_t* spirv, std::size_t wordCount,
    const TranslatorOptions& options) const
{
    StageOutputLayout out;
    if (spirv == nullptr || wordCount < 5) return out;
    try {
        spirv_cross::CompilerMSL compiler(spirv, wordCount);
        applySpirvModuleOptions(compiler, options);
        // Mirror the MSL options the TES-as-compute translation uses,
        // so the helper reports the exact layout the kernel writes.
        spirv_cross::CompilerMSL::Options mslOpts = compiler.get_msl_options();
        mslOpts.set_msl_version(2, 2);
        const auto execModel = compiler.get_execution_model();
        const bool isTessEval = (execModel == spv::ExecutionModelTessellationEvaluation);
        const bool isVertex = (execModel == spv::ExecutionModelVertex);
        if (options.forceTessellation && isTessEval) {
            mslOpts.raw_buffer_tese_input = true;
            mslOpts.tess_domain_origin_lower_left = true;
        }
        if (options.forceTessEvalAsCompute && isTessEval) {
            mslOpts.tess_evaluation_as_compute = true;
            mslOpts.capture_output_to_buffer = true;
        }
        // Sprint 15 Q3-Option-B Phase 2 [metal-tf-vs]: mirror the
        // VS-as-compute MSL options here so the reflected output
        // struct layout matches the kernel-emitted output buffer's
        // per-vertex stride byte-for-byte. Without this gate, an
        // identical SPIR-V would be reflected as a conventional
        // `vertex` MSL output (returned struct) which can have
        // different padding from the `kernel` form (capture-to-
        // buffer struct), and the per-varying byte-offsets we
        // resolve at link time would not match the runtime layout.
        if (options.forceVertexForTessellation && isVertex) {
            mslOpts.vertex_for_tessellation = true;
            mslOpts.capture_output_to_buffer = true;
        }
        compiler.set_msl_options(mslOpts);
        // Compile to materialize the emitted struct in SPIRV-Cross's
        // internals. We discard the text — only the post-compile
        // reflection state matters.
        (void)compiler.compile();

        // Single-call query for the actual emitted main0_out layout.
        // SPIRV-Cross knows what it wrote; we mirror, not re-derive.
        const spirv_cross::MSLInterfaceLayout layout =
            compiler.get_msl_interface_layout(spv::StorageClassOutput, /*patch=*/false);
        if (layout.members.empty()) return out;

        // Translate MSLInterfaceMember → StageOutputLayout::Member.
        // The helper provides MSL-padded offset/size; we additionally
        // compute glPackedBytes (tight GL packing: vec3=12B, no pad)
        // for the TF writer's GL-side buffer copy.
        out.members.reserve(layout.members.size());
        for (const auto& m : layout.members) {
            StageOutputLayout::Member dst;
            dst.name = m.name;
            dst.offset = m.offset;
            dst.size = m.size;
            dst.isBuiltIn = m.is_builtin;
            dst.builtIn = static_cast<std::uint32_t>(m.builtin);
            // GL-tight byte size: scalar * vecsize * columns * max(array_size, 1).
            // (vec3 in MSL is padded to 16 bytes; in GL TF it's 12.)
            const std::size_t scalarBytes = (m.bit_width + 7) / 8;
            const std::size_t vec = m.vecsize > 0 ? m.vecsize : 1;
            const std::size_t cols = m.columns > 0 ? m.columns : 1;
            const std::size_t arr = m.array_size > 0 ? m.array_size : 1;
            dst.glPackedBytes = scalarBytes * vec * cols * arr;
            switch (m.base_type) {
                case spirv_cross::SPIRType::Boolean:
                case spirv_cross::SPIRType::SByte:
                case spirv_cross::SPIRType::Short:
                case spirv_cross::SPIRType::Int:
                case spirv_cross::SPIRType::Int64:
                    dst.baseType = 1;
                    break;
                case spirv_cross::SPIRType::UByte:
                case spirv_cross::SPIRType::UShort:
                case spirv_cross::SPIRType::UInt:
                case spirv_cross::SPIRType::UInt64:
                    dst.baseType = 2;
                    break;
                default:
                    dst.baseType = 0;
                    break;
            }
            out.members.push_back(std::move(dst));
        }
        out.structSize = layout.struct_size;

        if (std::getenv("APPGL_TRACE_TESS")) {
            std::fprintf(stderr,
                "[APPGL] reflectStageOutputLayout: structSize=%zu members=%zu (helper)\n",
                out.structSize, out.members.size());
            for (const auto& m : out.members) {
                std::fprintf(stderr,
                    "[APPGL]   member '%s' offset=%zu size=%zu baseType=%u builtin=%d\n",
                    m.name.c_str(), m.offset, m.size,
                    static_cast<unsigned>(m.baseType),
                    m.isBuiltIn ? (int)m.builtIn : -1);
            }
        }
    } catch (const std::exception&) {
        out = {};
    } catch (...) {
        out = {};
    }
    return out;
}

}  // namespace appgl

#else  // !APPGL_HAS_SHADER_COMPILER

namespace appgl {

void setShaderBuiltInSampleLimits(int maxSamples, int maxImageSamples) {
    // Without the front end no shader is compiled, so none reads them.
    (void)maxSamples;
    (void)maxImageSamples;
}

void ShaderTranslator::setIncludeEnvironment(const ShaderIncludeResolver* resolver,
                                             std::vector<std::string> searchPaths) {
    includeResolver_ = resolver;
    includeSearchPaths_ = std::move(searchPaths);
}

std::vector<std::uint32_t> ShaderTranslator::compileGLSL(std::string_view source, GLenum stage, int version, std::string* log,
                                                        int sourceVersion,
                                                        std::vector<UniformInitialValue>* initialValues) const {
    (void)sourceVersion;
    if (initialValues != nullptr) {
        initialValues->clear();
    }
    (void)source;
    (void)stage;
    (void)version;
    if (log != nullptr) {
        *log = "Shader translator dependencies are vendored; GLSL compilation is not enabled in the bootstrap build yet.";
    }
    return {};
}

bool ShaderTranslator::validateGLSLStagePair(
    std::string_view producerSource, GLenum producerStage,
    std::string_view consumerSource, GLenum consumerStage,
    int version, std::string* log, int producerSourceVersion,
    int consumerSourceVersion) const {
    (void)producerSourceVersion;
    (void)consumerSourceVersion;
    (void)producerSource;
    (void)producerStage;
    (void)consumerSource;
    (void)consumerStage;
    (void)version;
    if (log != nullptr) {
        *log = "Cross-stage GLSL linking is not enabled in the bootstrap build yet.";
    }
    return true;
}

LinkedStagePairSpirv ShaderTranslator::compileGLSLStagePair(
    std::string_view producerSource, GLenum producerStage,
    std::string_view fragmentSource, int version, std::string* log,
    int producerSourceVersion, int fragmentSourceVersion) const {
    (void)producerSourceVersion;
    (void)fragmentSourceVersion;
    (void)producerSource;
    (void)producerStage;
    (void)fragmentSource;
    (void)version;
    if (log != nullptr) {
        *log = "Cross-stage GLSL linking is not enabled in the bootstrap build yet.";
    }
    return {};
}

std::vector<std::uint32_t> ShaderTranslator::compileGLSLStageProgram(
    const std::vector<std::string>& sources, GLenum stage, int version,
    std::string* log, int sourceVersion) const {
    (void)sources;
    (void)stage;
    (void)version;
    if (log != nullptr) {
        *log = "Same-stage GLSL linking is not enabled in the bootstrap build yet.";
    }
    return {};
}

std::string ShaderTranslator::spirvToMSL(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log) const {
    (void)spirv;
    (void)wordCount;
    (void)bindings;
    if (log != nullptr) {
        *log = "SPIR-V to MSL translation is not enabled in the bootstrap build yet.";
    }
    return {};
}

LinkedProgramSpirv ShaderTranslator::compileGLSLProgram(
    std::string_view vertexSource, std::string_view fragmentSource,
    int version, std::string* log, int vertexSourceVersion,
    int fragmentSourceVersion) const {
    (void)vertexSourceVersion;
    (void)fragmentSourceVersion;
    (void)vertexSource;
    (void)fragmentSource;
    (void)version;
    if (log != nullptr) {
        *log = "Cross-stage GLSL link is not enabled in the bootstrap build yet.";
    }
    return {};
}

ShaderReflection ShaderTranslator::reflect(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log) const {
    return reflect(spirv, wordCount, bindings, log, TranslatorOptions{});
}

ShaderReflection ShaderTranslator::reflect(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log, const TranslatorOptions&) const {
    (void)spirv;
    (void)wordCount;
    (void)bindings;
    if (log != nullptr) {
        *log = "Shader reflection is not enabled in the bootstrap build yet.";
    }
    return {};
}

StageOutputLayout ShaderTranslator::reflectStageOutputLayout(
    const std::uint32_t*, std::size_t, const TranslatorOptions&) const
{
    return {};
}

StageOutputComponentCount ShaderTranslator::reflectStageOutputComponentCount(
    const std::uint32_t*, std::size_t) const
{
    return {};
}

StageOutputStreams ShaderTranslator::reflectOutputStreams(
    const std::uint32_t*, std::size_t) const
{
    return {};
}

StageVariableComponents ShaderTranslator::reflectStageInputComponents(
    const std::uint32_t*, std::size_t, const TranslatorOptions&) const
{
    return {};
}

StageVariableComponents ShaderTranslator::reflectStageOutputComponents(
    const std::uint32_t*, std::size_t, const TranslatorOptions&) const
{
    return {};
}

StageVariableComponents ShaderTranslator::reflectDefaultUniformComponents(
    const std::uint32_t*, std::size_t) const
{
    return {};
}

ClipCullDistanceCounts ShaderTranslator::reflectClipCullDistances(
    const std::uint32_t*, std::size_t) const
{
    return {};
}

std::string synthesizeForwardingTessControlSource(const std::uint32_t*, std::size_t,
                                                  const std::uint32_t*, std::size_t,
                                                  std::string* reason) {
    if (reason != nullptr) {
        *reason = "no shader compiler";
    }
    return std::string();
}

TessellationModes extractTessellationModes(const std::uint32_t*, std::size_t) {
    return {};
}

std::vector<std::uint32_t> spirvPlacedInterfaceLocations(const std::uint32_t*, std::size_t, bool) {
    return {};
}

ComputeExecutionModes extractComputeModes(const std::uint32_t*, std::size_t) {
    return {};
}

MeshStageModes extractMeshStageModes(const std::uint32_t*, std::size_t) {
    return {};
}

}  // namespace appgl

#endif  // APPGL_HAS_SHADER_COMPILER
