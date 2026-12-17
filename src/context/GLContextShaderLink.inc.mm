// This file is textually included by GLContextShader.inc.mm. Do not compile it directly.
// It contains the GLContext shader-link method body split out for navigation only.

namespace {

// ─── Link-time default-block uniform activity, read off the SPIR-V ───
//
// GL 4.6 §7.6 makes activity a property the LINKER decides, and §7.3.1.1
// makes the UNIFORM-interface index and the active uniform index the same
// space. AppGL used to decide activity by grepping the attached GLSL for
// the uniform's name at QUERY time, which is wrong on both counts: the
// linker's flattened names (`l[0].b[0].d[0]`) never appear in the source,
// and attaching a further shader to an already-linked program changed the
// answer after the fact.
//
// The linked module already carries the decision exactly. glslang packs
// every default-block uniform into one `_DefaultUniforms` Block, one
// member per declaration, and emits an OpAccessChain into the member slot
// at each use. A member no access chain reaches is not accessed; the
// constant second index of the chains that do reach an array member is
// the highest element the shader can touch, which is what GetActiveUniform
// must report as `size` (GL 2.1 §2.15.3, carried forward: "the highest
// array element index used, plus one").
struct DefaultBlockUniformUsage {
    // Members that appear in some stage's `_DefaultUniforms`. A name that
    // is not here was not resolvable and must be treated as active.
    std::unordered_set<std::string> declared;
    // Members some stage's SPIR-V actually reaches.
    std::unordered_set<std::string> referenced;
    // Highest constant element index + 1, per referenced member. -1 means
    // "indexed dynamically / reached whole" -- the declared extent stands.
    // A name absent from this map was never subscripted.
    std::unordered_map<std::string, GLint> constantExtent;
};

void scanDefaultBlockUniformUsage(
    const std::vector<std::uint32_t>& spirv,
    DefaultBlockUniformUsage& usage) {
    constexpr std::uint32_t kMagic = 0x07230203u;
    if (spirv.size() < 5 || spirv[0] != kMagic) {
        return;
    }
    constexpr std::uint16_t kOpName = 5;
    constexpr std::uint16_t kOpMemberName = 6;
    constexpr std::uint16_t kOpTypeArray = 28;
    constexpr std::uint16_t kOpTypeStruct = 30;
    constexpr std::uint16_t kOpTypePointer = 32;
    constexpr std::uint16_t kOpConstant = 43;
    constexpr std::uint16_t kOpFunctionCall = 57;
    constexpr std::uint16_t kOpVariable = 59;
    constexpr std::uint16_t kOpLoad = 61;
    constexpr std::uint16_t kOpCopyMemory = 63;
    constexpr std::uint16_t kOpAccessChain = 65;
    constexpr std::uint16_t kOpInBoundsAccessChain = 66;
    constexpr std::uint16_t kOpPtrAccessChain = 67;
    constexpr std::uint32_t kStorageClassUniform = 2;

    std::unordered_map<std::uint32_t, std::string> names;
    std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::string>> memberNames;
    // pointer type id -> (storage class, pointee type id)
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> pointerTypes;
    std::unordered_set<std::uint32_t> structTypes;
    std::unordered_set<std::uint32_t> arrayTypes;
    // struct type id -> member index -> member type id
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> structMembers;
    std::unordered_map<std::uint32_t, GLint> intConstants;
    // variable id -> pointer type id
    std::unordered_map<std::uint32_t, std::uint32_t> variableTypes;

    auto readString = [&](std::size_t at, std::size_t end) -> std::string {
        std::string out;
        for (std::size_t w = at; w < end; ++w) {
            const std::uint32_t word = spirv[w];
            for (int b = 0; b < 4; ++b) {
                const char c = static_cast<char>((word >> (8 * b)) & 0xFFu);
                if (c == '\0') return out;
                out.push_back(c);
            }
        }
        return out;
    };

    // Pass 1 — declarations.
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > spirv.size()) break;
        switch (opcode) {
            case kOpName:
                if (wc >= 3) names[spirv[pc + 1]] = readString(pc + 2, pc + wc);
                break;
            case kOpMemberName:
                if (wc >= 4) {
                    memberNames[spirv[pc + 1]][spirv[pc + 2]] =
                        readString(pc + 3, pc + wc);
                }
                break;
            case kOpTypePointer:
                if (wc >= 4) pointerTypes[spirv[pc + 1]] = { spirv[pc + 2], spirv[pc + 3] };
                break;
            case kOpTypeStruct:
                if (wc >= 2) {
                    structTypes.insert(spirv[pc + 1]);
                    auto& members = structMembers[spirv[pc + 1]];
                    for (std::uint16_t i = 2; i < wc; ++i) members.push_back(spirv[pc + i]);
                }
                break;
            case kOpTypeArray:
                if (wc >= 2) arrayTypes.insert(spirv[pc + 1]);
                break;
            case kOpConstant:
                // Only 32-bit scalar constants matter as array subscripts.
                if (wc == 4) intConstants[spirv[pc + 2]] = static_cast<GLint>(spirv[pc + 3]);
                break;
            case kOpVariable:
                if (wc >= 4) variableTypes[spirv[pc + 2]] = spirv[pc + 1];
                break;
            default:
                break;
        }
        pc += wc;
    }

    // Locate the `_DefaultUniforms` block variable.
    std::uint32_t blockVar = 0;
    std::uint32_t blockStruct = 0;
    for (const auto& [varId, ptrTypeId] : variableTypes) {
        auto ptr = pointerTypes.find(ptrTypeId);
        if (ptr == pointerTypes.end()) continue;
        if (ptr->second.first != kStorageClassUniform) continue;
        const std::uint32_t pointee = ptr->second.second;
        if (structTypes.count(pointee) == 0) continue;
        auto nameIt = names.find(pointee);
        if (nameIt == names.end() || nameIt->second != "_DefaultUniforms") continue;
        blockVar = varId;
        blockStruct = pointee;
        break;
    }
    if (blockVar == 0) {
        return;
    }

    auto memberNameAt = [&](std::uint32_t index) -> const std::string* {
        auto sIt = memberNames.find(blockStruct);
        if (sIt == memberNames.end()) return nullptr;
        auto mIt = sIt->second.find(index);
        if (mIt == sIt->second.end()) return nullptr;
        return &mIt->second;
    };
    auto memberIsArray = [&](std::uint32_t index) -> bool {
        auto sIt = structMembers.find(blockStruct);
        if (sIt == structMembers.end() || index >= sIt->second.size()) return false;
        return arrayTypes.count(sIt->second[index]) != 0;
    };

    {
        auto sIt = memberNames.find(blockStruct);
        if (sIt != memberNames.end()) {
            for (const auto& [idx, name] : sIt->second) {
                (void)idx;
                if (!name.empty()) usage.declared.insert(name);
            }
        }
    }

    auto markWholeMember = [&](const std::string& name) {
        usage.referenced.insert(name);
        usage.constantExtent[name] = -1;   // declared extent stands
    };
    auto markEverything = [&]() {
        auto sIt = memberNames.find(blockStruct);
        if (sIt == memberNames.end()) return;
        for (const auto& [idx, name] : sIt->second) {
            (void)idx;
            if (!name.empty()) markWholeMember(name);
        }
    };

    // Pass 2 — uses.
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > spirv.size()) break;
        if (opcode == kOpAccessChain || opcode == kOpInBoundsAccessChain ||
            opcode == kOpPtrAccessChain) {
            // <result type> <result> <base> <index...>
            if (wc >= 5 && spirv[pc + 3] == blockVar) {
                // OpPtrAccessChain's first index walks the base pointer
                // itself; the member selector is the one after it.
                const std::uint16_t firstIndexWord =
                    (opcode == kOpPtrAccessChain) ? 5 : 4;
                if (wc > firstIndexWord) {
                    auto cIt = intConstants.find(spirv[pc + firstIndexWord]);
                    if (cIt == intConstants.end() || cIt->second < 0) {
                        // Member selected dynamically -- cannot narrow.
                        markEverything();
                    } else {
                        const std::uint32_t memberIdx =
                            static_cast<std::uint32_t>(cIt->second);
                        const std::string* name = memberNameAt(memberIdx);
                        if (name == nullptr || name->empty()) {
                            markEverything();
                        } else if (!memberIsArray(memberIdx) ||
                                   wc <= firstIndexWord + 1) {
                            markWholeMember(*name);
                        } else {
                            auto eIt = intConstants.find(spirv[pc + firstIndexWord + 1]);
                            usage.referenced.insert(*name);
                            auto extentIt = usage.constantExtent.find(*name);
                            if (eIt == intConstants.end() || eIt->second < 0) {
                                usage.constantExtent[*name] = -1;  // dynamic subscript
                            } else if (extentIt == usage.constantExtent.end()) {
                                usage.constantExtent[*name] = eIt->second + 1;
                            } else if (extentIt->second > 0) {
                                extentIt->second =
                                    std::max<GLint>(extentIt->second, eIt->second + 1);
                            }
                        }
                    }
                } else {
                    markEverything();
                }
            }
        } else if (opcode == kOpLoad || opcode == kOpCopyMemory ||
                   opcode == kOpFunctionCall) {
            // The whole block reaching a load / copy / call argument is
            // not something glslang emits from GLSL, but if it ever does
            // the safe reading is "everything is live". Only these three
            // opcodes are checked on purpose: OpEntryPoint also names the
            // variable from SPIR-V 1.4 on, and that is a declaration.
            for (std::uint16_t i = 1; i < wc; ++i) {
                if (spirv[pc + i] == blockVar) { markEverything(); break; }
            }
        }
        pc += wc;
    }
}

// The active samplers of one stage's module, for the link's limits. GL 4.6
// section 7.11 (GL 2.1 section 2.15.3): "Active samplers are samplers
// actually being used in a program object. ... If it determines that the
// count of active samplers exceeds the allowable limits, then the link fails
// (these limits can be different for different types of shaders). Each
// active sampler variable counts against the limit, even if multiple samplers
// refer to the same texture image unit."
//
// The sampler variables are the variables of the UniformConstant storage
// class whose type holds sampled images (the GLSL sampler types), alone, in
// an array or in a structure. One that no instruction of a function names is
// not used and counts nothing. A used one-dimensional array of samplers
// counts one more than the highest constant index its access chains name
// (the size GL 2.1 section 2.15.3 reports for an active array: "the highest
// array element index used, plus one"), and every element once any use
// indexes it with a value that is not a constant or takes it whole (a load,
// a copy, a call argument). Any other variable counts every sampler it holds
// once used. An array length the module does not give as a constant counts
// as one.
std::uint64_t countActiveSamplerSlots(const std::uint32_t* spirv,
                                      std::size_t wordCount) {
    constexpr std::uint32_t kMagic = 0x07230203u;
    if (spirv == nullptr || wordCount < 5 || spirv[0] != kMagic) {
        return 0;
    }
    constexpr std::uint16_t kOpTypeSampledImage = 27;
    constexpr std::uint16_t kOpTypeArray = 28;
    constexpr std::uint16_t kOpTypeRuntimeArray = 29;
    constexpr std::uint16_t kOpTypeStruct = 30;
    constexpr std::uint16_t kOpTypePointer = 32;
    constexpr std::uint16_t kOpConstant = 43;
    constexpr std::uint16_t kOpFunction = 54;
    constexpr std::uint16_t kOpFunctionEnd = 56;
    constexpr std::uint16_t kOpFunctionCall = 57;
    constexpr std::uint16_t kOpVariable = 59;
    constexpr std::uint16_t kOpImageTexelPointer = 60;
    constexpr std::uint16_t kOpLoad = 61;
    constexpr std::uint16_t kOpCopyMemory = 63;
    constexpr std::uint16_t kOpAccessChain = 65;
    constexpr std::uint16_t kOpInBoundsAccessChain = 66;
    constexpr std::uint16_t kOpPtrAccessChain = 67;
    constexpr std::uint16_t kOpCopyObject = 83;
    constexpr std::uint32_t kStorageClassUniformConstant = 0;
    constexpr std::uint64_t kSaturate = std::uint64_t{1} << 40;

    std::unordered_set<std::uint32_t> sampledImageTypes;
    // array type -> (element type, length constant; 0 for a runtime array)
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> arrayTypes;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> structMembers;
    // UniformConstant pointer type -> pointee type
    std::unordered_map<std::uint32_t, std::uint32_t> pointerPointees;
    std::unordered_map<std::uint32_t, std::uint32_t> intConstants;
    // UniformConstant variable -> its type
    std::unordered_map<std::uint32_t, std::uint32_t> variableTypes;

    for (std::size_t pc = 5; pc < wordCount;) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > wordCount) break;
        switch (opcode) {
            case kOpTypeSampledImage:
                if (wc >= 3) sampledImageTypes.insert(spirv[pc + 1]);
                break;
            case kOpTypeArray:
                if (wc >= 4) arrayTypes[spirv[pc + 1]] = { spirv[pc + 2], spirv[pc + 3] };
                break;
            case kOpTypeRuntimeArray:
                if (wc >= 3) arrayTypes[spirv[pc + 1]] = { spirv[pc + 2], 0u };
                break;
            case kOpTypeStruct:
                if (wc >= 2) {
                    auto& members = structMembers[spirv[pc + 1]];
                    for (std::uint16_t i = 2; i < wc; ++i) members.push_back(spirv[pc + i]);
                }
                break;
            case kOpTypePointer:
                if (wc >= 4 && spirv[pc + 2] == kStorageClassUniformConstant) {
                    pointerPointees[spirv[pc + 1]] = spirv[pc + 3];
                }
                break;
            case kOpConstant:
                if (wc == 4) intConstants[spirv[pc + 2]] = spirv[pc + 3];
                break;
            case kOpVariable:
                if (wc >= 4 && spirv[pc + 3] == kStorageClassUniformConstant) {
                    auto pointee = pointerPointees.find(spirv[pc + 1]);
                    if (pointee != pointerPointees.end()) {
                        variableTypes[spirv[pc + 2]] = pointee->second;
                    }
                }
                break;
            default:
                break;
        }
        pc += wc;
    }
    if (sampledImageTypes.empty() || variableTypes.empty()) {
        return 0;
    }

    // The sampled images a type holds, every element of every array counted.
    std::function<std::uint64_t(std::uint32_t, int)> samplersIn =
        [&](std::uint32_t type, int depth) -> std::uint64_t {
        if (depth > 64) return 0;
        if (sampledImageTypes.count(type) != 0) return 1;
        auto array = arrayTypes.find(type);
        if (array != arrayTypes.end()) {
            const std::uint64_t inner = samplersIn(array->second.first, depth + 1);
            if (inner == 0) return 0;
            auto length = intConstants.find(array->second.second);
            const std::uint64_t count =
                (length != intConstants.end() && length->second > 0) ? length->second : 1;
            return std::min(inner * count, kSaturate);
        }
        auto members = structMembers.find(type);
        if (members != structMembers.end()) {
            std::uint64_t sum = 0;
            for (const std::uint32_t member : members->second) {
                sum = std::min(sum + samplersIn(member, depth + 1), kSaturate);
            }
            return sum;
        }
        return 0;
    };

    struct SamplerVariable {
        std::uint64_t all = 0;       // every sampler the variable holds
        std::uint64_t length = 0;    // a one-dimensional array of samplers: its length
        bool narrowable = false;
        bool used = false;
        bool whole = false;          // indexed with a non-constant or taken whole
        std::uint64_t extent = 0;    // highest constant index + 1
    };
    std::unordered_map<std::uint32_t, SamplerVariable> samplerVariables;
    for (const auto& [variable, type] : variableTypes) {
        const std::uint64_t all = samplersIn(type, 0);
        if (all == 0) continue;
        SamplerVariable entry;
        entry.all = all;
        auto array = arrayTypes.find(type);
        if (array != arrayTypes.end() && sampledImageTypes.count(array->second.first) != 0) {
            entry.narrowable = true;
            entry.length = all;
        }
        samplerVariables.emplace(variable, entry);
    }
    if (samplerVariables.empty()) {
        return 0;
    }

    auto useWhole = [&](std::uint32_t id) {
        auto it = samplerVariables.find(id);
        if (it == samplerVariables.end()) return;
        it->second.used = true;
        it->second.whole = true;
    };
    bool inFunction = false;
    for (std::size_t pc = 5; pc < wordCount;) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > wordCount) break;
        if (opcode == kOpFunction) {
            inFunction = true;
        } else if (opcode == kOpFunctionEnd) {
            inFunction = false;
        } else if (inFunction) {
            switch (opcode) {
                case kOpAccessChain:
                case kOpInBoundsAccessChain: {
                    // <result type> <result> <base> <index...>
                    if (wc < 4) break;
                    auto it = samplerVariables.find(spirv[pc + 3]);
                    if (it == samplerVariables.end()) break;
                    it->second.used = true;
                    if (!it->second.narrowable || wc < 5) {
                        it->second.whole = true;
                        break;
                    }
                    auto index = intConstants.find(spirv[pc + 4]);
                    if (index == intConstants.end() ||
                        static_cast<std::int32_t>(index->second) < 0) {
                        it->second.whole = true;
                    } else {
                        it->second.extent = std::max<std::uint64_t>(
                            it->second.extent, std::uint64_t{index->second} + 1);
                    }
                    break;
                }
                case kOpPtrAccessChain:
                case kOpLoad:
                case kOpCopyObject:
                case kOpImageTexelPointer:
                    if (wc >= 4) useWhole(spirv[pc + 3]);
                    break;
                case kOpCopyMemory:
                    if (wc >= 3) {
                        useWhole(spirv[pc + 1]);
                        useWhole(spirv[pc + 2]);
                    }
                    break;
                case kOpFunctionCall:
                    for (std::uint16_t i = 4; i < wc; ++i) useWhole(spirv[pc + i]);
                    break;
                default:
                    break;
            }
        }
        pc += wc;
    }

    std::uint64_t total = 0;
    for (const auto& [variable, entry] : samplerVariables) {
        (void)variable;
        if (!entry.used) continue;
        const std::uint64_t count = (entry.narrowable && !entry.whole && entry.extent > 0)
            ? std::min(entry.extent, entry.length)
            : entry.all;
        total = std::min(total + count, kSaturate);
    }
    return total;
}

// GL_NV_viewport_array2 (section 13.6.1 of the OpenGL 4.3 compatibility
// profile, and section 7.1 of the shading language, as the extension edits
// them): a primitive whose last vertex processing stage writes
// gl_ViewportMask[] is emitted to every viewport whose bit is set; a shader
// assigns gl_ViewportIndex or gl_ViewportMask[], never both; a gl_Layer
// redeclared viewport_relative is offset by the index of the viewport each
// copy is emitted to, and is a link error in a shader that writes neither.
// What a stage's module uses of these, for the link to decide. A built-in
// counts as used when a function of the module names the variable decorated
// BuiltIn ViewportMaskNV or ViewportIndex, or reaches the member so decorated
// through an access chain (the tessellation control stage's gl_out[]): the
// front end leaves the extension's block members in the module of every
// shader that enables it, written or not. A gl_Layer decorated
// ViewportRelativeNV counts as declared: the front end decorates it only
// where a shader redeclares it so.
struct ViewportArray2Use {
    bool viewportMask = false;
    bool viewportIndex = false;
    bool relativeLayer = false;
};

ViewportArray2Use viewportArray2Use(const std::uint32_t* spirv,
                                    std::size_t wordCount) {
    ViewportArray2Use use;
    constexpr std::uint32_t kMagic = 0x07230203u;
    if (spirv == nullptr || wordCount < 5 || spirv[0] != kMagic) {
        return use;
    }
    constexpr std::uint16_t kOpTypeArray = 28;
    constexpr std::uint16_t kOpTypeRuntimeArray = 29;
    constexpr std::uint16_t kOpTypePointer = 32;
    constexpr std::uint16_t kOpConstant = 43;
    constexpr std::uint16_t kOpFunction = 54;
    constexpr std::uint16_t kOpFunctionEnd = 56;
    constexpr std::uint16_t kOpFunctionCall = 57;
    constexpr std::uint16_t kOpVariable = 59;
    constexpr std::uint16_t kOpLoad = 61;
    constexpr std::uint16_t kOpStore = 62;
    constexpr std::uint16_t kOpCopyMemory = 63;
    constexpr std::uint16_t kOpAccessChain = 65;
    constexpr std::uint16_t kOpInBoundsAccessChain = 66;
    constexpr std::uint16_t kOpPtrAccessChain = 67;
    constexpr std::uint16_t kOpDecorate = 71;
    constexpr std::uint16_t kOpMemberDecorate = 72;
    constexpr std::uint32_t kDecorationBuiltIn = 11;
    constexpr std::uint32_t kDecorationViewportRelativeNV = 5252;
    constexpr std::uint32_t kBuiltInViewportIndex = 10;
    constexpr std::uint32_t kBuiltInViewportMaskNV = 5253;

    // One entry a built-in: [0] gl_ViewportMask[], [1] gl_ViewportIndex.
    struct BuiltInUse {
        std::uint32_t builtIn = 0;
        std::unordered_set<std::uint32_t> variables;
        // struct type -> its members decorated with the built-in
        std::unordered_map<std::uint32_t, std::unordered_set<std::uint32_t>> members;
        // Pointers to a structure with such a member, and to an array of it.
        std::unordered_map<std::uint32_t, std::uint32_t> structPointers;
        std::unordered_map<std::uint32_t, std::uint32_t> structArrayPointers;
        bool used = false;
    };
    BuiltInUse builtIns[2];
    builtIns[0].builtIn = kBuiltInViewportMaskNV;
    builtIns[1].builtIn = kBuiltInViewportIndex;
    std::unordered_map<std::uint32_t, std::uint32_t> arrayElements;
    std::unordered_map<std::uint32_t, std::uint32_t> pointerPointees;
    std::unordered_map<std::uint32_t, std::uint32_t> intConstants;
    std::unordered_map<std::uint32_t, std::uint32_t> variableTypes;
    for (std::size_t pc = 5; pc < wordCount;) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > wordCount) break;
        switch (opcode) {
            case kOpDecorate:
                // <target> <decoration> <literal...>
                if (wc >= 3 && spirv[pc + 2] == kDecorationViewportRelativeNV) {
                    use.relativeLayer = true;
                } else if (wc >= 4 && spirv[pc + 2] == kDecorationBuiltIn) {
                    for (BuiltInUse& b : builtIns) {
                        if (spirv[pc + 3] == b.builtIn) b.variables.insert(spirv[pc + 1]);
                    }
                }
                break;
            case kOpMemberDecorate:
                // <struct type> <member> <decoration> <literal...>
                if (wc >= 4 && spirv[pc + 3] == kDecorationViewportRelativeNV) {
                    use.relativeLayer = true;
                } else if (wc >= 5 && spirv[pc + 3] == kDecorationBuiltIn) {
                    for (BuiltInUse& b : builtIns) {
                        if (spirv[pc + 4] == b.builtIn) {
                            b.members[spirv[pc + 1]].insert(spirv[pc + 2]);
                        }
                    }
                }
                break;
            case kOpTypeArray:
            case kOpTypeRuntimeArray:
                if (wc >= 3) arrayElements[spirv[pc + 1]] = spirv[pc + 2];
                break;
            case kOpTypePointer:
                if (wc >= 4) pointerPointees[spirv[pc + 1]] = spirv[pc + 3];
                break;
            case kOpConstant:
                if (wc == 4) intConstants[spirv[pc + 2]] = spirv[pc + 3];
                break;
            case kOpVariable:
                if (wc >= 4) {
                    auto pointee = pointerPointees.find(spirv[pc + 1]);
                    if (pointee != pointerPointees.end()) {
                        variableTypes[spirv[pc + 2]] = pointee->second;
                    }
                }
                break;
            default:
                break;
        }
        pc += wc;
    }
    bool anyDeclared = false;
    for (BuiltInUse& b : builtIns) {
        if (b.variables.empty() && b.members.empty()) continue;
        anyDeclared = true;
        for (const auto& [variable, type] : variableTypes) {
            if (b.members.count(type) != 0) {
                b.structPointers[variable] = type;
                continue;
            }
            auto element = arrayElements.find(type);
            if (element != arrayElements.end() && b.members.count(element->second) != 0) {
                b.structArrayPointers[variable] = element->second;
            }
        }
    }
    if (!anyDeclared) {
        return use;
    }
    auto names = [](const BuiltInUse& b, std::uint32_t id) {
        return b.variables.count(id) != 0 || b.structPointers.count(id) != 0 ||
               b.structArrayPointers.count(id) != 0;
    };
    auto memberIs = [&intConstants](const BuiltInUse& b, std::uint32_t structType,
                                    std::uint32_t indexId) {
        auto index = intConstants.find(indexId);
        if (index == intConstants.end()) return true;
        auto members = b.members.find(structType);
        return members != b.members.end() && members->second.count(index->second) != 0;
    };

    bool inFunction = false;
    for (std::size_t pc = 5; pc < wordCount;) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > wordCount) break;
        if (opcode == kOpFunction) {
            inFunction = true;
        } else if (opcode == kOpFunctionEnd) {
            inFunction = false;
        } else if (inFunction) {
            for (BuiltInUse& b : builtIns) {
                if (b.used) continue;
                switch (opcode) {
                    case kOpAccessChain:
                    case kOpInBoundsAccessChain: {
                        // <result type> <result> <base> <index...>
                        if (wc < 4) break;
                        const std::uint32_t base = spirv[pc + 3];
                        if (b.variables.count(base) != 0) {
                            b.used = true;
                            break;
                        }
                        auto structBase = b.structPointers.find(base);
                        if (structBase != b.structPointers.end()) {
                            if (wc < 5 || memberIs(b, structBase->second, spirv[pc + 4])) {
                                b.used = true;
                            }
                            break;
                        }
                        auto arrayBase = b.structArrayPointers.find(base);
                        if (arrayBase != b.structArrayPointers.end()) {
                            if (wc == 5) {
                                b.structPointers[spirv[pc + 2]] = arrayBase->second;
                            } else if (wc < 5 || memberIs(b, arrayBase->second, spirv[pc + 5])) {
                                b.used = true;
                            }
                        }
                        break;
                    }
                    case kOpPtrAccessChain:
                    case kOpLoad:
                        if (wc >= 4 && names(b, spirv[pc + 3])) b.used = true;
                        break;
                    case kOpStore:
                        if (wc >= 3 && names(b, spirv[pc + 1])) b.used = true;
                        break;
                    case kOpCopyMemory:
                        if (wc >= 3 && (names(b, spirv[pc + 1]) || names(b, spirv[pc + 2]))) {
                            b.used = true;
                        }
                        break;
                    case kOpFunctionCall:
                        for (std::uint16_t i = 4; i < wc; ++i) {
                            if (names(b, spirv[pc + i])) b.used = true;
                        }
                        break;
                    default:
                        break;
                }
            }
        }
        pc += wc;
    }
    use.viewportMask = builtIns[0].used;
    use.viewportIndex = builtIns[1].used;
    return use;
}

// ─── Uniforms the implementation declares in a program's source ───
//
// Several rewrites declare uniforms of their own in the text a program is
// compiled from. The compatibility rewrite declares one `appgl_*` uniform
// for each piece of built-in uniform state a shader reads (matrices,
// lights, materials, fog, ...) and for state it needs itself (the enabled
// clip planes, the two-sided colour and colour clamp selectors); the
// draw-parameter rewrite declares `_appgl_DrawID`, `_appgl_BaseVertex` and
// `_appgl_BaseInstance`; the subroutine rewrite declares one
// `_appgl_sub_<name>` selector per subroutine uniform. None of them is a
// uniform the program declared, so none belongs to the program's UNIFORM
// interface (GL 4.6 section 7.3.1) under such a name.
//
// The shading language reserves the `gl_` prefix and nothing else, so a
// program may declare a uniform with one of these names itself. A name is
// therefore the implementation's only while the application's own source
// does not spell it; linkProgram collects the spelled ones.
bool isImplementationUniformName(const std::string& name) {
    return name.compare(0, 6, "appgl_") == 0 ||
           name.compare(0, 11, "_appgl_sub_") == 0 ||
           name == "_appgl_DrawID" || name == "_appgl_BaseVertex" ||
           name == "_appgl_BaseInstance";
}

bool isGlslIdentifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

// True when `code`, a source with its comments masked, spells `identifier`
// as a whole identifier.
bool codeSpellsIdentifier(const std::string& code,
                          const std::string& identifier) {
    std::size_t pos = 0;
    while ((pos = code.find(identifier, pos)) != std::string::npos) {
        const std::size_t end = pos + identifier.size();
        if ((pos == 0 || !isGlslIdentifierChar(code[pos - 1])) &&
            (end >= code.size() || !isGlslIdentifierChar(code[end]))) {
            return true;
        }
        pos = end;
    }
    return false;
}

// Adds every identifier of `code`, a source with its comments masked, that
// isImplementationUniformName() accepts.
void collectImplementationNamesSpelled(
    const std::string& code,
    std::unordered_set<std::string>& names) {
    std::size_t pos = 0;
    while ((pos = code.find("appgl_", pos)) != std::string::npos) {
        std::size_t begin = pos;
        while (begin > 0 && isGlslIdentifierChar(code[begin - 1])) {
            --begin;
        }
        std::size_t end = pos;
        while (end < code.size() && isGlslIdentifierChar(code[end])) {
            ++end;
        }
        std::string identifier = code.substr(begin, end - begin);
        if (isImplementationUniformName(identifier)) {
            names.insert(std::move(identifier));
        }
        pos = end;
    }
}

// The names GL gives the built-in uniform state an implementation uniform
// stands for; empty when the uniform carries state of the implementation's
// own. A program that reads built-in uniform state has that state as an
// active uniform under its GL name (GL 2.1 section 2.15.3: "The returned
// uniform name can be the name of built-in uniform state as well") and
// without a location (GL 4.6 section 7.3.1.1: built-in uniforms have an
// effective location of -1).
//
// `applicationCode` is the application's source, comments masked. The
// members of the built-in structures are declared one uniform per member,
// and the arrays of structures one array per member; `elementMember`
// reports that case, where the name returned is the member of element 0.
std::vector<std::string> builtInUniformNamesFor(
    const GLProgramUniformInfo& uniform,
    const std::vector<std::string>& applicationCode,
    bool& elementMember) {
    elementMember = false;
    if (uniform.name.compare(0, 6, "appgl_") != 0) {
        return {};
    }
    const std::string state = uniform.name.substr(6);
    static const char* const kMatrices[] = {
        "ModelViewMatrix", "ProjectionMatrix", "ModelViewProjectionMatrix",
        "ModelViewMatrixInverse", "ProjectionMatrixInverse",
        "ModelViewProjectionMatrixInverse"};
    for (const char* matrix : kMatrices) {
        if (state != matrix) {
            continue;
        }
        // The transposed matrices have no uniform of their own: a shader
        // that reads one reads the matrix above through transpose(). Each
        // spelling the program uses is built-in state it reads.
        std::vector<std::string> names;
        for (const char* suffix : {"", "Transpose"}) {
            const std::string spelled = "gl_" + state + suffix;
            for (const std::string& code : applicationCode) {
                if (codeSpellsIdentifier(code, spelled)) {
                    names.push_back(spelled);
                    break;
                }
            }
        }
        if (names.empty()) {
            // Read through ftransform(), or under a name the preprocessor
            // assembled.
            names.push_back("gl_" + state);
        }
        return names;
    }
    static const char* const kPlain[] = {
        "NormalMatrix", "NormalScale", "TextureMatrix",
        "TextureMatrixInverse", "TextureMatrixTranspose",
        "TextureMatrixInverseTranspose", "TextureEnvColor",
        "EyePlaneS", "EyePlaneT", "EyePlaneR", "EyePlaneQ",
        "ObjectPlaneS", "ObjectPlaneT", "ObjectPlaneR", "ObjectPlaneQ"};
    for (const char* plain : kPlain) {
        if (state == plain) {
            return {"gl_" + state};
        }
    }
    if (state == "LegacyClipPlanes") {
        return {"gl_ClipPlane"};
    }
    static const char* const kStructures[] = {
        "DepthRange", "Point", "Fog", "LightModel", "LightSource",
        "FrontMaterial", "BackMaterial",
        "FrontLightModelProduct", "BackLightModelProduct",
        "FrontLightProduct", "BackLightProduct"};
    for (const char* structure : kStructures) {
        const std::size_t length = std::strlen(structure);
        if (state.size() <= length ||
            state.compare(0, length, structure) != 0 ||
            std::isupper(static_cast<unsigned char>(state[length])) == 0) {
            continue;
        }
        std::string member = state.substr(length);
        member[0] = static_cast<char>(
            std::tolower(static_cast<unsigned char>(member[0])));
        elementMember = uniform.isArray;
        return {std::string("gl_") + structure +
                (uniform.isArray ? "[0]." : ".") + member};
    }
    return {};
}

// ── ARB_gl_spirv: default-block structs holding opaque members ───────
// A sampler member the split below hoists out of a default-block struct
// uniform into one array of samplers. GL lists the member as one uniform
// for each element of the arrays that enclose it, holding the member's own
// elements, and its resources as one for each outer element of the
// member's own arrays (GL 4.6 core section 7.3.1.1), at the locations the
// struct's layout gives them; the link registers both from here.
struct SpirvHoistedOpaqueLeaf {
    std::string variableName;   // the hoisted array's name
    struct Uniform {
        std::string name;       // the path, a subscript for each enclosing array
        GLint location = -1;
        GLint arraySize = 1;    // the member's own elements
        std::vector<GLint> arrayDimensions;  // its own dimensions, when two or more
        bool isArray = false;
    };
    std::vector<Uniform> uniforms;
    struct Resource {
        std::string name;       // empty when the module does not name the path
        GLint location = -1;
        GLint arraySize = 1;
        bool isArray = false;
    };
    std::vector<Resource> resources;
};

// GL treats every member of a uniform struct as a uniform of its own: the
// member path names it ("s.tex", "s.green_offset") and the struct's location
// plus the member's ordinal locates it. A sampler or image member is a
// resource, not bytes, so it can live neither in the synthetic block the
// repack below builds nor in a Metal struct: a module declaring such a
// struct reached SPIRV-Cross as one UniformConstant struct with a texture
// inside and the stage never compiled. Split such a uniform first into one
// UniformConstant variable per member leaf (named by its member path when
// the module names the uniform and its members, located at the struct's
// location plus the leaf's ordinal), with every access chain re-based onto
// its leaf; the plain leaves then repack like any bare uniform and the
// opaque ones bind like any sampler or image. A struct that holds an array,
// or is reached through one, is split the same way when it carries a
// Location (every uniform of a binary module does: ARB_gl_spirv issue 23).
// Its leaves take consecutive locations member by member and element by
// element (GLSL 4.60 section 4.4.3), so a leaf under an enclosing array has
// locations interleaved with the other members', which one Location on one
// variable cannot carry. A sampler member under an enclosing array, or an
// array of arrays of samplers, becomes what the GLSL front end hoists out
// of such a struct: ONE array of samplers over the enclosing arrays and its
// own, indexed by the access chain's own indices (constant or not), named
// by its path with each array's size in place of its subscript
// ("s.si[2][2].tex"); the GL uniforms it stands for and their locations go
// to *hoistedLeaves for the link. Any other leaf under an enclosing array
// leaves the uniform as it is. A uniform used other than through access
// chains that reach a leaf is left alone. Returns true when the module
// changed.
bool splitSpirvOpaqueStructUniforms(std::vector<std::uint32_t>& spirv,
                                    std::vector<SpirvHoistedOpaqueLeaf>* hoistedLeaves = nullptr) {
    constexpr std::uint32_t kMagic = 0x07230203u;
    if (spirv.size() < 5 || spirv[0] != kMagic) return false;

    constexpr std::uint16_t kOpName = 5;
    constexpr std::uint16_t kOpMemberName = 6;
    constexpr std::uint16_t kOpEntryPoint = 15;
    constexpr std::uint16_t kOpTypeImage = 25;
    constexpr std::uint16_t kOpTypeSampler = 26;
    constexpr std::uint16_t kOpTypeSampledImage = 27;
    constexpr std::uint16_t kOpTypeArray = 28;
    constexpr std::uint16_t kOpTypeRuntimeArray = 29;
    constexpr std::uint16_t kOpTypeStruct = 30;
    constexpr std::uint16_t kOpTypePointer = 32;
    constexpr std::uint16_t kOpConstant = 43;
    constexpr std::uint16_t kOpFunction = 54;
    constexpr std::uint16_t kOpFunctionCall = 57;
    constexpr std::uint16_t kOpVariable = 59;
    constexpr std::uint16_t kOpImageTexelPointer = 60;
    constexpr std::uint16_t kOpLoad = 61;
    constexpr std::uint16_t kOpStore = 62;
    constexpr std::uint16_t kOpCopyMemory = 63;
    constexpr std::uint16_t kOpCopyMemorySized = 64;
    constexpr std::uint16_t kOpAccessChain = 65;
    constexpr std::uint16_t kOpInBoundsAccessChain = 66;
    constexpr std::uint16_t kOpPtrAccessChain = 67;
    constexpr std::uint16_t kOpInBoundsPtrAccessChain = 70;
    constexpr std::uint16_t kOpDecorate = 71;
    constexpr std::uint16_t kOpGroupDecorate = 74;
    constexpr std::uint16_t kOpCopyObject = 83;
    constexpr std::uint16_t kOpPhi = 245;
    constexpr std::uint16_t kOpSelect = 169;
    constexpr std::uint16_t kOpReturnValue = 254;
    constexpr std::uint16_t kOpDecorateId = 332;
    constexpr std::uint32_t kStorageUniformConstant = 0;
    constexpr std::uint32_t kDecorationLocation = 30;

    struct TypeInfo {
        std::uint16_t opcode = 0;
        std::vector<std::uint32_t> operands;  // words after the result id
    };
    std::unordered_map<std::uint32_t, TypeInfo> types;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> pointerFor;  // (storage, pointee) -> type
    std::unordered_map<std::uint32_t, std::uint32_t> pointeeOf;                    // pointer type -> pointee
    std::unordered_map<std::uint32_t, std::uint32_t> intConstants;                 // id -> value (32-bit)
    std::unordered_map<std::uint32_t, std::string> names;
    std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::string>> memberNames;
    std::unordered_map<std::uint32_t, GLint> locations;
    std::vector<std::uint32_t> uniformConstantVars;
    std::unordered_map<std::uint32_t, std::uint32_t> varPointerType;
    std::unordered_set<std::uint32_t> initialized;
    const std::uint32_t version = spirv[1];

    auto readString = [&](std::size_t at, std::size_t end) {
        std::string out;
        for (std::size_t w = at; w < end; ++w) {
            const std::uint32_t word = spirv[w];
            for (int b = 0; b < 4; ++b) {
                const char c = static_cast<char>((word >> (8 * b)) & 0xFFu);
                if (c == '\0') return out;
                out.push_back(c);
            }
        }
        return out;
    };

    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint16_t opcode = static_cast<std::uint16_t>(spirv[pc] & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(spirv[pc] >> 16);
        if (wc == 0 || pc + wc > spirv.size()) return false;
        if (opcode == kOpFunction) break;
        switch (opcode) {
            case kOpName:
                if (wc >= 3) names[spirv[pc + 1]] = readString(pc + 2, pc + wc);
                break;
            case kOpMemberName:
                if (wc >= 4) memberNames[spirv[pc + 1]][spirv[pc + 2]] = readString(pc + 3, pc + wc);
                break;
            case kOpTypeImage:
            case kOpTypeSampler:
            case kOpTypeSampledImage:
            case kOpTypeArray:
            case kOpTypeRuntimeArray:
            case kOpTypeStruct: {
                TypeInfo info;
                info.opcode = opcode;
                for (std::uint16_t i = 2; i < wc; ++i) info.operands.push_back(spirv[pc + i]);
                types[spirv[pc + 1]] = std::move(info);
                break;
            }
            case kOpTypePointer:
                if (wc >= 4) {
                    pointerFor.emplace(std::make_pair(spirv[pc + 2], spirv[pc + 3]), spirv[pc + 1]);
                    pointeeOf[spirv[pc + 1]] = spirv[pc + 3];
                }
                break;
            case kOpConstant:
                if (wc == 4) intConstants[spirv[pc + 2]] = spirv[pc + 3];
                break;
            case kOpVariable:
                if (wc >= 4 && spirv[pc + 3] == kStorageUniformConstant) {
                    uniformConstantVars.push_back(spirv[pc + 2]);
                    varPointerType[spirv[pc + 2]] = spirv[pc + 1];
                    if (wc >= 5) initialized.insert(spirv[pc + 2]);
                }
                break;
            case kOpDecorate:
                if (wc >= 4 && spirv[pc + 2] == kDecorationLocation)
                    locations[spirv[pc + 1]] = static_cast<GLint>(spirv[pc + 3]);
                break;
            default:
                break;
        }
        pc += wc;
    }

    std::function<bool(std::uint32_t)> holdsOpaque = [&](std::uint32_t id) -> bool {
        auto it = types.find(id);
        if (it == types.end()) return false;
        switch (it->second.opcode) {
            case kOpTypeImage:
            case kOpTypeSampler:
            case kOpTypeSampledImage:
                return true;
            case kOpTypeArray:
            case kOpTypeRuntimeArray:
                return holdsOpaque(it->second.operands[0]);
            case kOpTypeStruct:
                for (std::uint32_t m : it->second.operands)
                    if (holdsOpaque(m)) return true;
                return false;
            default:
                return false;
        }
    };
    std::function<bool(std::uint32_t)> holdsArray = [&](std::uint32_t id) -> bool {
        auto it = types.find(id);
        if (it == types.end()) return false;
        if (it->second.opcode == kOpTypeArray || it->second.opcode == kOpTypeRuntimeArray) return true;
        if (it->second.opcode == kOpTypeStruct)
            for (std::uint32_t m : it->second.operands)
                if (holdsArray(m)) return true;
        return false;
    };

    struct Leaf {
        std::vector<std::uint32_t> path;  // member indices from the struct
        std::uint32_t type = 0;
        std::string name;                 // empty: the module names nothing on the path
        GLint location = -1;
        std::uint32_t var = 0;            // the new variable
        std::uint32_t pointerType = 0;
        // The array types that enclose the member (arrays of structures on
        // its path, the uniform's own among them), outermost first; the new
        // variable is an array of `type` over them (`varType`).
        std::vector<std::uint32_t> enclosing;
        std::uint32_t varType = 0;
        bool hoisted = false;             // one array of samplers: `record` holds its uniforms
        SpirvHoistedOpaqueLeaf record;
    };
    std::function<void(std::uint32_t, std::vector<std::uint32_t>&, const std::string&, std::vector<Leaf>&)> collect =
        [&](std::uint32_t typeId, std::vector<std::uint32_t>& path, const std::string& name, std::vector<Leaf>& out) {
            auto it = types.find(typeId);
            if (it != types.end() && it->second.opcode == kOpTypeStruct) {
                for (std::uint32_t m = 0; m < it->second.operands.size(); ++m) {
                    std::string memberName;
                    auto sIt = memberNames.find(typeId);
                    if (sIt != memberNames.end()) {
                        auto mIt = sIt->second.find(m);
                        if (mIt != sIt->second.end()) memberName = mIt->second;
                    }
                    path.push_back(m);
                    collect(it->second.operands[m], path,
                            (!name.empty() && !memberName.empty()) ? name + "." + memberName : std::string(), out);
                    path.pop_back();
                }
                return;
            }
            Leaf leaf;
            leaf.path = path;
            leaf.type = typeId;
            leaf.name = name;
            leaf.varType = typeId;
            out.push_back(std::move(leaf));
        };

    // A struct that holds an array or is reached through one. The length of
    // an array type (0 when it is not a constant) and the locations a type
    // takes: one for each innermost member or element (0: a length that is
    // not a constant, or a runtime array).
    auto arrayLength = [&](std::uint32_t arrayType) -> std::uint32_t {
        auto it = types.find(arrayType);
        if (it == types.end() || it->second.opcode != kOpTypeArray || it->second.operands.size() < 2) return 0;
        auto cIt = intConstants.find(it->second.operands[1]);
        return cIt != intConstants.end() ? cIt->second : 0;
    };
    std::function<std::uint32_t(std::uint32_t)> locationCount = [&](std::uint32_t id) -> std::uint32_t {
        auto it = types.find(id);
        if (it == types.end()) return 1;
        if (it->second.opcode == kOpTypeArray) return arrayLength(id) * locationCount(it->second.operands[0]);
        if (it->second.opcode == kOpTypeRuntimeArray) return 0;
        if (it->second.opcode != kOpTypeStruct) return 1;
        std::uint32_t n = 0;
        for (std::uint32_t m : it->second.operands) {
            const std::uint32_t k = locationCount(m);
            if (k == 0) return 0;
            n += k;
        }
        return n;
    };
    auto innermost = [&](std::uint32_t id, std::vector<GLint>* dims) {
        for (auto it = types.find(id); it != types.end() && it->second.opcode == kOpTypeArray; it = types.find(id)) {
            if (dims) dims->push_back(static_cast<GLint>(arrayLength(id)));
            id = it->second.operands[0];
        }
        return id;
    };
    auto isStruct = [&](std::uint32_t id) {
        auto it = types.find(id);
        return it != types.end() && it->second.opcode == kOpTypeStruct;
    };
    // Visits every occurrence of every leaf, depth first, element by element:
    // `location` is where the type starts, `enclosing` the enclosing arrays,
    // and the four names the path so far as GL spells it (empty once a name
    // is missing) and as the split spells it when the module names nothing,
    // each with array sizes (the hoisted array's name) and with subscripts
    // (this occurrence's). false: a shape left as it is.
    std::function<bool(std::uint32_t, GLint, std::vector<std::uint32_t>&, std::vector<std::uint32_t>&,
                       const std::string&, const std::string&, const std::string&, const std::string&,
                       std::vector<Leaf>&)> visitUnderArrays =
        [&](std::uint32_t typeId, GLint location, std::vector<std::uint32_t>& path,
            std::vector<std::uint32_t>& enclosing, const std::string& glSized, const std::string& glElement,
            const std::string& ownSized, const std::string& ownElement, std::vector<Leaf>& out) -> bool {
            auto it = types.find(typeId);
            if (it != types.end() && it->second.opcode == kOpTypeRuntimeArray) return false;
            if (it != types.end() && it->second.opcode == kOpTypeArray && isStruct(innermost(typeId, nullptr))) {
                const std::uint32_t length = arrayLength(typeId);
                const std::uint32_t stride = locationCount(it->second.operands[0]);
                if (length == 0 || stride == 0) return false;
                const std::string size = "[" + std::to_string(length) + "]";
                enclosing.push_back(typeId);
                for (std::uint32_t e = 0; e < length; ++e) {
                    const std::string sub = "[" + std::to_string(e) + "]";
                    if (!visitUnderArrays(it->second.operands[0], location + static_cast<GLint>(e * stride), path,
                                          enclosing, glSized.empty() ? glSized : glSized + size,
                                          glElement.empty() ? glElement : glElement + sub, ownSized + size,
                                          ownElement + sub, out))
                        return false;
                }
                enclosing.pop_back();
                return true;
            }
            if (it != types.end() && it->second.opcode == kOpTypeStruct) {
                GLint offset = 0;
                for (std::uint32_t m = 0; m < it->second.operands.size(); ++m) {
                    std::string memberName;
                    auto sIt = memberNames.find(typeId);
                    if (sIt != memberNames.end()) {
                        auto mIt = sIt->second.find(m);
                        if (mIt != sIt->second.end()) memberName = mIt->second;
                    }
                    const bool named = !glSized.empty() && !memberName.empty();
                    const std::string own = "._" + std::to_string(m);
                    path.push_back(m);
                    const bool ok = visitUnderArrays(
                        it->second.operands[m], location + offset, path, enclosing,
                        named ? glSized + "." + memberName : std::string(),
                        named ? glElement + "." + memberName : std::string(), ownSized + own, ownElement + own, out);
                    path.pop_back();
                    const std::uint32_t taken = locationCount(it->second.operands[m]);
                    if (!ok || taken == 0) return false;
                    offset += static_cast<GLint>(taken);
                }
                return true;
            }
            // A leaf: the member with its own arrays, if it has any.
            std::vector<GLint> own;
            const std::uint32_t base = innermost(typeId, &own);
            for (GLint d : own)
                if (d <= 0) return false;
            auto bIt = types.find(base);
            const bool sampler = bIt != types.end() && bIt->second.opcode == kOpTypeSampledImage;
            const bool hoisted = !enclosing.empty() || (sampler && own.size() >= 2);
            if (hoisted && !sampler) return false;
            Leaf* leaf = nullptr;
            for (Leaf& l : out)
                if (l.path == path) leaf = &l;
            if (leaf == nullptr) {
                Leaf fresh;
                fresh.path = path;
                fresh.type = typeId;
                fresh.varType = typeId;
                fresh.enclosing = enclosing;
                fresh.hoisted = hoisted;
                fresh.location = location;
                std::string sizes;
                for (GLint d : own) sizes += "[" + std::to_string(d) + "]";
                fresh.name = !hoisted ? glElement : (!glSized.empty() ? glSized + sizes : ownSized + sizes);
                fresh.record.variableName = fresh.name;
                out.push_back(std::move(fresh));
                leaf = &out.back();
            }
            if (!hoisted) return true;
            GLint count = 1;
            for (GLint d : own) count *= d;
            SpirvHoistedOpaqueLeaf::Uniform uniform;
            uniform.name = !glElement.empty() ? glElement : ownElement;
            uniform.location = location;
            uniform.arraySize = count;
            if (own.size() >= 2) uniform.arrayDimensions = own;
            uniform.isArray = !own.empty();
            leaf->record.uniforms.push_back(uniform);
            // A resource for each outer element of the member's own arrays,
            // holding the innermost one (GL 4.6 core section 7.3.1.1).
            const GLint inner = own.empty() ? 1 : own.back();
            for (GLint outer = 0; outer < count / inner; ++outer) {
                SpirvHoistedOpaqueLeaf::Resource resource;
                if (!glElement.empty()) {
                    std::string subscripts;
                    for (std::size_t d = 0, rest = static_cast<std::size_t>(outer); d + 1 < own.size(); ++d) {
                        GLint stride = 1;
                        for (std::size_t k = d + 1; k + 1 < own.size(); ++k) stride *= own[k];
                        subscripts += "[" + std::to_string(rest / static_cast<std::size_t>(stride)) + "]";
                        rest %= static_cast<std::size_t>(stride);
                    }
                    resource.name = glElement + subscripts + (own.empty() ? "" : "[0]");
                }
                resource.location = location + outer * inner;
                resource.arraySize = inner;
                resource.isArray = !own.empty();
                leaf->record.resources.push_back(std::move(resource));
            }
            return true;
        };

    std::map<std::uint32_t, std::vector<Leaf>> split;  // variable -> leaves, in declaration order
    std::map<std::uint32_t, std::uint32_t> rootOf;     // variable -> its pointee
    for (std::uint32_t var : uniformConstantVars) {
        auto pIt = pointeeOf.find(varPointerType[var]);
        if (pIt == pointeeOf.end() || initialized.count(var)) continue;
        if (!isStruct(innermost(pIt->second, nullptr)) || !holdsOpaque(pIt->second)) continue;
        std::vector<Leaf> leaves;
        std::vector<std::uint32_t> path;
        auto nIt = names.find(var);
        const std::string varName = nIt != names.end() ? nIt->second : std::string();
        auto lIt = locations.find(var);
        if (!holdsArray(pIt->second)) {
            collect(pIt->second, path, varName, leaves);
            for (std::size_t k = 0; k < leaves.size(); ++k)
                leaves[k].location = lIt != locations.end() ? lIt->second + static_cast<GLint>(k) : -1;
        } else {
            std::vector<std::uint32_t> enclosing;
            const std::string own = "_opaque" + (lIt != locations.end() ? std::to_string(lIt->second) : std::string());
            if (lIt == locations.end() ||
                !visitUnderArrays(pIt->second, lIt->second, path, enclosing, varName, varName, own, own, leaves))
                continue;
        }
        rootOf.emplace(var, pIt->second);
        split.emplace(var, std::move(leaves));
    }
    if (split.empty()) return false;

    // The leaf an access chain on a split variable reaches, how many of its
    // indices that took, and the indices among them that select an element
    // of an enclosing array (nullptr: the chain stops above a leaf, or
    // selects a struct member with a non-constant).
    auto leafOf = [&](const std::vector<Leaf>& leaves, std::uint32_t root, std::size_t at, std::size_t end,
                      std::size_t& consumed, std::vector<std::uint32_t>& elements) -> const Leaf* {
        std::vector<std::uint32_t> path;
        elements.clear();
        std::uint32_t typeId = root;
        for (std::size_t w = at; w < end; ++w) {
            auto tIt = types.find(typeId);
            if (tIt != types.end() && tIt->second.opcode == kOpTypeArray) {
                elements.push_back(spirv[w]);
                typeId = tIt->second.operands[0];
                continue;
            }
            auto cIt = intConstants.find(spirv[w]);
            if (tIt == types.end() || tIt->second.opcode != kOpTypeStruct || cIt == intConstants.end() ||
                cIt->second >= tIt->second.operands.size())
                return nullptr;
            path.push_back(cIt->second);
            typeId = tIt->second.operands[cIt->second];
            for (const Leaf& leaf : leaves) {
                if (leaf.path == path) {
                    consumed = w - at + 1;
                    return &leaf;
                }
            }
        }
        return nullptr;
    };

    // Every use must be an access chain that reaches a leaf. A pointer to the
    // uniform can appear only in these operand positions.
    bool inFunctions = false;
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint16_t opcode = static_cast<std::uint16_t>(spirv[pc] & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(spirv[pc] >> 16);
        if (opcode == kOpFunction) inFunctions = true;
        auto refuse = [&](std::size_t from, std::size_t to, std::size_t step) {
            for (std::size_t w = pc + from; w < pc + to && w < pc + wc; w += step)
                split.erase(spirv[w]);
        };
        if (!inFunctions) {
            if (opcode == kOpDecorateId || opcode == kOpGroupDecorate) refuse(1, wc, 1);
        } else if (opcode == kOpAccessChain || opcode == kOpInBoundsAccessChain) {
            auto sIt = wc >= 4 ? split.find(spirv[pc + 3]) : split.end();
            std::size_t consumed = 0;
            std::vector<std::uint32_t> elements;
            if (sIt != split.end() &&
                leafOf(sIt->second, rootOf[sIt->first], pc + 4, pc + wc, consumed, elements) == nullptr)
                split.erase(sIt);
        } else if (opcode == kOpLoad || opcode == kOpCopyObject || opcode == kOpImageTexelPointer ||
                   opcode == kOpPtrAccessChain || opcode == kOpInBoundsPtrAccessChain) {
            refuse(3, 4, 1);
        } else if (opcode == kOpStore || opcode == kOpCopyMemory || opcode == kOpCopyMemorySized) {
            refuse(1, 3, 1);
        } else if (opcode == kOpFunctionCall) {
            refuse(4, wc, 1);
        } else if (opcode == kOpPhi) {
            refuse(3, wc, 2);
        } else if (opcode == kOpSelect) {
            refuse(4, 6, 1);
        } else if (opcode == kOpReturnValue) {
            refuse(1, 2, 1);
        }
        pc += wc;
    }
    if (split.empty()) return false;

    std::uint32_t nextId = spirv[3];
    std::vector<std::pair<std::uint32_t, std::uint32_t>> newPointers;  // (id, pointee)
    // A hoisted leaf's array over its enclosing arrays: each level an array
    // type of the same length as the enclosing one, an existing one when the
    // module declares it.
    std::vector<std::array<std::uint32_t, 3>> newArrays;  // (id, element, length)
    auto arrayOf = [&](std::uint32_t element, std::uint32_t lengthId) {
        std::uint32_t declared = 0;
        for (const auto& [id, info] : types)
            if (info.opcode == kOpTypeArray && info.operands.size() >= 2 && info.operands[0] == element &&
                info.operands[1] == lengthId && (declared == 0 || id < declared))
                declared = id;
        if (declared != 0) return declared;
        for (const auto& a : newArrays)
            if (a[1] == element && a[2] == lengthId) return a[0];
        newArrays.push_back({nextId++, element, lengthId});
        return newArrays.back()[0];
    };
    for (auto& [var, leaves] : split) {
        for (Leaf& leaf : leaves) {
            leaf.var = nextId++;
            for (std::size_t k = leaf.enclosing.size(); k > 0; --k)
                leaf.varType = arrayOf(leaf.varType, types[leaf.enclosing[k - 1]].operands[1]);
            auto pIt = pointerFor.find(std::make_pair(kStorageUniformConstant, leaf.varType));
            if (pIt == pointerFor.end()) {
                pIt = pointerFor.emplace(std::make_pair(kStorageUniformConstant, leaf.varType), nextId++).first;
                newPointers.emplace_back(pIt->second, leaf.varType);
            }
            leaf.pointerType = pIt->second;
            if (leaf.hoisted && hoistedLeaves != nullptr) hoistedLeaves->push_back(leaf.record);
        }
    }

    std::vector<std::uint32_t> out;
    out.reserve(spirv.size() + 16 * split.size());
    out.insert(out.end(), spirv.begin(), spirv.begin() + 5);
    out[3] = nextId;
    auto emitVec = [&](std::uint16_t opcode, const std::vector<std::uint32_t>& words) {
        out.push_back(static_cast<std::uint32_t>((words.size() + 1) << 16) | opcode);
        out.insert(out.end(), words.begin(), words.end());
    };
    auto packString = [](const std::string& s, std::vector<std::uint32_t>& words) {
        std::uint32_t word = 0;
        int b = 0;
        for (char c : s) {
            word |= static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << (8 * b);
            if (++b == 4) {
                words.push_back(word);
                word = 0;
                b = 0;
            }
        }
        words.push_back(word);  // includes the terminator
    };
    std::unordered_set<std::uint32_t> namesEmitted, locationsEmitted;
    bool globalsEmitted = false;
    bool hoistedNamesEmitted = false;
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint16_t opcode = static_cast<std::uint16_t>(spirv[pc] & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(spirv[pc] >> 16);
        const std::vector<std::uint32_t> operands(spirv.begin() + pc + 1, spirv.begin() + pc + wc);
        pc += wc;
        // A hoisted leaf is named whether or not the module names its
        // uniform: the names go in before the debug section ends (before an
        // OpModuleProcessed, an annotation or anything later).
        if (!hoistedNamesEmitted && opcode != 0 && (opcode < 2 || opcode > 7) && opcode != 10 &&
            opcode != 11 && (opcode < 14 || opcode > 17) && opcode != 331) {
            hoistedNamesEmitted = true;
            for (const auto& [var, leaves] : split)
                for (const Leaf& leaf : leaves) {
                    if (!leaf.hoisted) continue;
                    std::vector<std::uint32_t> words{leaf.var};
                    packString(leaf.name, words);
                    emitVec(kOpName, words);
                }
        }
        if (opcode == kOpFunction && !globalsEmitted) {
            globalsEmitted = true;
            for (const auto& a : newArrays)
                emitVec(kOpTypeArray, {a[0], a[1], a[2]});
            for (const auto& [id, pointee] : newPointers)
                emitVec(kOpTypePointer, {id, kStorageUniformConstant, pointee});
            for (const auto& [var, leaves] : split)
                for (const Leaf& leaf : leaves)
                    emitVec(kOpVariable, {leaf.pointerType, leaf.var, kStorageUniformConstant});
        }
        if (opcode == kOpEntryPoint) {
            std::vector<std::uint32_t> words;
            std::size_t w = 0;
            words.push_back(operands[w++]);  // execution model
            words.push_back(operands[w++]);  // entry point
            while (w < operands.size()) {    // name literal, up to its terminator
                const std::uint32_t word = operands[w++];
                words.push_back(word);
                if ((word & 0xFF000000u) == 0 || (word & 0x00FF0000u) == 0 ||
                    (word & 0x0000FF00u) == 0 || (word & 0x000000FFu) == 0)
                    break;
            }
            for (; w < operands.size(); ++w) {
                auto sIt = split.find(operands[w]);
                if (sIt == split.end()) {
                    words.push_back(operands[w]);
                } else if (version >= 0x00010400u) {
                    for (const Leaf& leaf : sIt->second) words.push_back(leaf.var);
                }
            }
            emitVec(kOpEntryPoint, words);
            continue;
        }
        if (opcode == kOpName && !operands.empty() && split.count(operands[0])) {
            if (namesEmitted.insert(operands[0]).second) {
                for (const Leaf& leaf : split[operands[0]]) {
                    if (leaf.name.empty() || leaf.hoisted) continue;
                    std::vector<std::uint32_t> words{leaf.var};
                    packString(leaf.name, words);
                    emitVec(kOpName, words);
                }
            }
            continue;
        }
        if (opcode == kOpDecorate && !operands.empty() && split.count(operands[0])) {
            if (locationsEmitted.insert(operands[0]).second) {
                // A hoisted leaf's locations are its record's, not one Location.
                for (const Leaf& leaf : split[operands[0]])
                    if (leaf.location >= 0 && !leaf.hoisted)
                        emitVec(kOpDecorate, {leaf.var, kDecorationLocation, static_cast<std::uint32_t>(leaf.location)});
            }
            continue;  // the struct's own decorations retire with it
        }
        if (opcode == kOpVariable && operands.size() >= 3 && split.count(operands[1])) continue;
        if ((opcode == kOpAccessChain || opcode == kOpInBoundsAccessChain) && operands.size() >= 3 &&
            split.count(operands[2])) {
            std::size_t consumed = 0;
            std::vector<std::uint32_t> elements;
            const Leaf* leaf = leafOf(split[operands[2]], rootOf[operands[2]], pc - wc + 4, pc, consumed, elements);
            // The enclosing arrays' elements index the hoisted array first,
            // then whatever the chain takes inside the leaf.
            std::vector<std::uint32_t> words{operands[0], operands[1], leaf->var};
            words.insert(words.end(), elements.begin(), elements.end());
            words.insert(words.end(), operands.begin() + 3 + consumed, operands.end());
            emitVec(opcode, words);
            continue;
        }
        emitVec(opcode, operands);
    }
    spirv = std::move(out);
    return true;
}

// ── ARB_gl_spirv: draw-parameter built-ins of a binary module ────────
// GL 4.6 section 11.1.3.9: gl_BaseVertex is the baseVertex argument of the
// drawing command and zero when the command has none; gl_DrawID is the
// index of the draw within a MultiDraw* command and zero otherwise.
// Appendix C (table C.1) admits the SPIR-V decorations BaseVertex and
// DrawIndex for the two. Metal supplies neither value: its base-vertex
// input is the first vertex of a non-indexed draw (GL's `first`, where GL
// wants zero) and, for an indexed draw, whatever base the encoder kept
// after expanding or re-basing the indices, and it has no draw index at
// all. GLSL sources therefore read both from uniforms the draw path writes
// before every draw. Give a binary module the same supply: an input
// variable carrying one of the two decorations becomes a bare default-block
// uniform of the name the draw path looks up, and the repack below lays it
// out beside the module's own uniforms. BaseInstance stays on Metal's
// base-instance input, which is the GL value.

// The uniform that stands in for a built-in input; nullptr for every
// built-in other than the two.
const char* spirvDrawParameterUniformName(std::uint32_t builtIn) {
    constexpr std::uint32_t kBuiltInBaseVertex = 4424;
    constexpr std::uint32_t kBuiltInDrawIndex = 4426;
    switch (builtIn) {
        case kBuiltInBaseVertex: return "_appgl_BaseVertex";
        case kBuiltInDrawIndex: return "_appgl_DrawID";
        default: return nullptr;
    }
}

bool isSpirvDrawParameterUniformName(const std::string& name) {
    return name == "_appgl_BaseVertex" || name == "_appgl_DrawID";
}

// Scope: one scalar 32-bit integer variable per built-in, read only
// through OpLoad; a variable of any other shape is left as it is. Returns
// true when the module changed.
bool lowerSpirvDrawParameterBuiltIns(std::vector<std::uint32_t>& spirv) {
    constexpr std::uint32_t kMagic = 0x07230203u;
    if (spirv.size() < 5 || spirv[0] != kMagic) return false;

    constexpr std::uint16_t kOpName = 5;
    constexpr std::uint16_t kOpExtInst = 12;
    constexpr std::uint16_t kOpEntryPoint = 15;
    constexpr std::uint16_t kOpTypeInt = 21;
    constexpr std::uint16_t kOpTypePointer = 32;
    constexpr std::uint16_t kOpFunction = 54;
    constexpr std::uint16_t kOpFunctionCall = 57;
    constexpr std::uint16_t kOpVariable = 59;
    constexpr std::uint16_t kOpImageTexelPointer = 60;
    constexpr std::uint16_t kOpStore = 62;
    constexpr std::uint16_t kOpCopyMemory = 63;
    constexpr std::uint16_t kOpCopyMemorySized = 64;
    constexpr std::uint16_t kOpAccessChain = 65;
    constexpr std::uint16_t kOpInBoundsAccessChain = 66;
    constexpr std::uint16_t kOpPtrAccessChain = 67;
    constexpr std::uint16_t kOpInBoundsPtrAccessChain = 70;
    constexpr std::uint16_t kOpDecorate = 71;
    constexpr std::uint16_t kOpGroupMemberDecorate = 75;
    constexpr std::uint16_t kOpCopyObject = 83;
    constexpr std::uint16_t kOpSelect = 169;
    constexpr std::uint16_t kOpPhi = 245;
    constexpr std::uint16_t kOpReturnValue = 254;
    constexpr std::uint32_t kStorageUniformConstant = 0;
    constexpr std::uint32_t kStorageInput = 1;
    constexpr std::uint32_t kDecorationBuiltIn = 11;

    struct Lowered {
        std::uint32_t builtIn = 0;
        std::uint32_t pointee = 0;        // the variable's integer type
        std::uint32_t pointerType = 0;    // UniformConstant pointer to it
        bool declarePointerType = false;  // emitted right before the variable
        bool named = false;               // the module carries an OpName for it
    };
    std::unordered_set<std::uint32_t> int32Types;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>
        pointerTypes;                                             // id -> (storage, pointee)
    std::unordered_map<std::uint32_t, std::uint32_t> uniformPointerFor;  // pointee -> pointer type
    std::unordered_map<std::uint32_t, std::uint32_t> builtInOf;   // decorated id -> BuiltIn
    std::unordered_set<std::uint32_t> namedIds;
    std::map<std::uint32_t, Lowered> lowered;                     // variable -> its uniform
    std::vector<std::uint32_t> declarationOrder;
    const std::uint32_t version = spirv[1];

    // Declarations. Names and annotations precede the types and variables
    // they refer to, so a variable's built-in is known when the variable is
    // reached, and so is every UniformConstant pointer type it could reuse.
    std::size_t pc = 5;
    while (pc < spirv.size()) {
        const std::uint16_t opcode = static_cast<std::uint16_t>(spirv[pc] & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(spirv[pc] >> 16);
        if (wc == 0 || pc + wc > spirv.size()) return false;
        if (opcode == kOpFunction) break;
        switch (opcode) {
            case kOpName:
                if (wc >= 3) namedIds.insert(spirv[pc + 1]);
                break;
            case kOpDecorate:
                if (wc >= 4 && spirv[pc + 2] == kDecorationBuiltIn &&
                    spirvDrawParameterUniformName(spirv[pc + 3]) != nullptr) {
                    builtInOf[spirv[pc + 1]] = spirv[pc + 3];
                }
                break;
            case kOpTypeInt:
                if (wc >= 4 && spirv[pc + 2] == 32) int32Types.insert(spirv[pc + 1]);
                break;
            case kOpTypePointer:
                if (wc >= 4) {
                    pointerTypes[spirv[pc + 1]] = {spirv[pc + 2], spirv[pc + 3]};
                    if (spirv[pc + 2] == kStorageUniformConstant)
                        uniformPointerFor.emplace(spirv[pc + 3], spirv[pc + 1]);
                }
                break;
            case kOpVariable: {
                // Four words: an input carries no initializer to move.
                auto bIt = wc == 4 ? builtInOf.find(spirv[pc + 2]) : builtInOf.end();
                if (bIt == builtInOf.end() || spirv[pc + 3] != kStorageInput) break;
                auto pIt = pointerTypes.find(spirv[pc + 1]);
                if (pIt == pointerTypes.end() || pIt->second.first != kStorageInput ||
                    int32Types.count(pIt->second.second) == 0) {
                    break;
                }
                Lowered entry;
                entry.builtIn = bIt->second;
                entry.pointee = pIt->second.second;
                auto uIt = uniformPointerFor.find(entry.pointee);
                if (uIt != uniformPointerFor.end()) entry.pointerType = uIt->second;
                entry.named = namedIds.count(spirv[pc + 2]) != 0;
                lowered.emplace(spirv[pc + 2], entry);
                declarationOrder.push_back(spirv[pc + 2]);
                break;
            }
            default:
                break;
        }
        pc += wc;
    }
    // One variable per built-in: two would repack into two block members of
    // one name.
    {
        std::map<std::uint32_t, int> variablesPerBuiltIn;
        for (const auto& [var, entry] : lowered) ++variablesPerBuiltIn[entry.builtIn];
        for (auto it = lowered.begin(); it != lowered.end();) {
            it = variablesPerBuiltIn[it->second.builtIn] > 1 ? lowered.erase(it) : std::next(it);
        }
    }
    if (lowered.empty()) return false;

    // Function bodies. Every use must be the pointer operand of an OpLoad;
    // a pointer to the variable can appear only in these other positions.
    while (pc < spirv.size()) {
        const std::uint16_t opcode = static_cast<std::uint16_t>(spirv[pc] & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(spirv[pc] >> 16);
        if (wc == 0 || pc + wc > spirv.size()) return false;
        auto refuse = [&](std::size_t from, std::size_t to, std::size_t step) {
            for (std::size_t w = pc + from; w < pc + to && w < pc + wc; w += step)
                lowered.erase(spirv[w]);
        };
        if (opcode == kOpAccessChain || opcode == kOpInBoundsAccessChain ||
            opcode == kOpPtrAccessChain || opcode == kOpInBoundsPtrAccessChain ||
            opcode == kOpCopyObject || opcode == kOpImageTexelPointer) {
            refuse(3, 4, 1);
        } else if (opcode == kOpStore || opcode == kOpCopyMemory || opcode == kOpCopyMemorySized) {
            refuse(1, 3, 1);
        } else if (opcode == kOpFunctionCall) {
            refuse(4, wc, 1);
        } else if (opcode == kOpExtInst) {
            refuse(5, wc, 1);
        } else if (opcode == kOpPhi) {
            refuse(3, wc, 2);
        } else if (opcode == kOpSelect) {
            refuse(4, 6, 1);
        } else if (opcode == kOpReturnValue) {
            refuse(1, 2, 1);
        }
        pc += wc;
    }
    if (lowered.empty()) return false;

    // A UniformConstant pointer type the module does not declare before the
    // variable is declared here, once per integer type.
    std::uint32_t nextId = spirv[3];
    std::unordered_map<std::uint32_t, std::uint32_t> newPointerFor;  // pointee -> pointer type
    for (std::uint32_t var : declarationOrder) {
        auto it = lowered.find(var);
        if (it == lowered.end() || it->second.pointerType != 0) continue;
        auto nIt = newPointerFor.find(it->second.pointee);
        if (nIt == newPointerFor.end()) {
            nIt = newPointerFor.emplace(it->second.pointee, nextId++).first;
            it->second.declarePointerType = true;
        }
        it->second.pointerType = nIt->second;
    }

    std::vector<std::uint32_t> out;
    out.reserve(spirv.size() + 16 * lowered.size());
    out.insert(out.end(), spirv.begin(), spirv.begin() + 5);
    auto emitVec = [&](std::uint16_t opcode, const std::vector<std::uint32_t>& words) {
        out.push_back(static_cast<std::uint32_t>((words.size() + 1) << 16) | opcode);
        for (std::uint32_t w : words) out.push_back(w);
    };
    auto nameWords = [](std::uint32_t id, const char* name) {
        std::vector<std::uint32_t> words{id};
        std::uint32_t word = 0;
        int b = 0;
        for (const char* c = name; *c != '\0'; ++c) {
            word |= static_cast<std::uint32_t>(static_cast<unsigned char>(*c)) << (8 * b);
            if (++b == 4) {
                words.push_back(word);
                word = 0;
                b = 0;
            }
        }
        words.push_back(word);  // includes the terminator
        return words;
    };
    bool namesEmitted = false;
    for (std::size_t at = 5; at < spirv.size();) {
        const std::uint16_t opcode = static_cast<std::uint16_t>(spirv[at] & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(spirv[at] >> 16);
        // A variable the module left unnamed is named at the end of the
        // debug section, right before the annotations (each lowered variable
        // has at least one: its BuiltIn decoration).
        if (!namesEmitted && opcode >= kOpDecorate && opcode <= kOpGroupMemberDecorate) {
            namesEmitted = true;
            for (const auto& [var, entry] : lowered) {
                if (!entry.named)
                    emitVec(kOpName, nameWords(var, spirvDrawParameterUniformName(entry.builtIn)));
            }
        }
        if (opcode == kOpEntryPoint && version < 0x00010400u && wc >= 4) {
            // Before SPIR-V 1.4 the interface lists Input and Output
            // variables only.
            std::vector<std::uint32_t> words{spirv[at + 1], spirv[at + 2]};
            std::size_t w = at + 3;
            while (w < at + wc) {  // the name literal, through its terminator
                const std::uint32_t word = spirv[w];
                words.push_back(word);
                ++w;
                bool terminated = false;
                for (int b = 0; b < 4; ++b) {
                    if (((word >> (8 * b)) & 0xFFu) == 0) {
                        terminated = true;
                        break;
                    }
                }
                if (terminated) break;
            }
            for (; w < at + wc; ++w) {
                if (lowered.count(spirv[w]) == 0) words.push_back(spirv[w]);
            }
            emitVec(kOpEntryPoint, words);
            at += wc;
            continue;
        }
        if (opcode == kOpName && wc >= 3) {
            auto it = lowered.find(spirv[at + 1]);
            if (it != lowered.end()) {
                emitVec(kOpName,
                        nameWords(it->first, spirvDrawParameterUniformName(it->second.builtIn)));
                at += wc;
                continue;
            }
        }
        if (opcode == kOpDecorate && wc >= 4 && spirv[at + 2] == kDecorationBuiltIn &&
            lowered.count(spirv[at + 1]) != 0) {
            at += wc;  // a uniform carries no built-in
            continue;
        }
        if (opcode == kOpVariable && wc >= 4) {
            auto it = lowered.find(spirv[at + 2]);
            if (it != lowered.end()) {
                if (it->second.declarePointerType) {
                    emitVec(kOpTypePointer,
                            {it->second.pointerType, kStorageUniformConstant, it->second.pointee});
                }
                emitVec(kOpVariable, {it->second.pointerType, it->first, kStorageUniformConstant});
                at += wc;
                continue;
            }
        }
        out.insert(out.end(), spirv.begin() + static_cast<std::ptrdiff_t>(at),
                   spirv.begin() + static_cast<std::ptrdiff_t>(at + wc));
        at += wc;
    }
    out[3] = nextId;
    spirv = std::move(out);
    return true;
}

// ── ARB_gl_spirv default-block repack ────────────────────────────────
// User SPIR-V declares default-block uniforms as bare UniformConstant
// globals carrying Location decorations — a shape nothing downstream
// understands: reflect() walks only uniform_buffers looking for the
// glslang-synthesized `_DefaultUniforms` block, and CompilerMSL emits
// bare UniformConstants as per-uniform entry arguments on colliding
// buffer slots. Rather than teach every consumer a new resource class,
// normalize at intake: repack the bare uniforms into one synthetic
// `_DefaultUniforms` Block (std140 offsets, member names copied when
// present, EMPTY when the module is name-stripped — the CTS
// state-queries case asserts ACTIVE_UNIFORM_MAX_LENGTH == 1 for
// stripped modules, so no name may ever be invented) and record a side
// table memberIndex → {location, initializer} for the link.
// Idempotent: a module with no repack candidates returns false
// unchanged, so re-entry through the TF-relink stash path is safe.
struct SpirvRepackedUniform {
    std::string name;          // empty when the module carries no OpName
    GLint location = -1;       // -1: module carried no Location decoration
    // Flattened initializer constant, 32-bit words in declaration order
    // (doubles contribute two words per component). Empty: no initializer.
    std::vector<std::uint32_t> initWords;
    bool initIsDouble = false;
    // 1..4 when the module declared bool / bvecN: the Block member is stored
    // as uint / uvecN (SPIR-V allows no OpTypeBool in Uniform storage) and the
    // link restores GL_BOOL / GL_BOOL_VECn from this. 0 for every other type.
    GLint boolVecSize = 0;
};

bool repackSpirvPlainUniformsIntoDefaultBlock(
    std::vector<std::uint32_t>& spirv,
    std::vector<SpirvRepackedUniform>& sideTable,
    std::string* diag) {
    constexpr std::uint32_t kMagic = 0x07230203u;
    if (spirv.size() < 5 || spirv[0] != kMagic) return false;

    constexpr std::uint16_t kOpName = 5;
    constexpr std::uint16_t kOpMemberName = 6;
    constexpr std::uint16_t kOpEntryPoint = 15;
    constexpr std::uint16_t kOpTypeBool = 20;
    constexpr std::uint16_t kOpTypeInt = 21;
    constexpr std::uint16_t kOpTypeFloat = 22;
    constexpr std::uint16_t kOpTypeVector = 23;
    constexpr std::uint16_t kOpTypeMatrix = 24;
    constexpr std::uint16_t kOpTypeImage = 25;
    constexpr std::uint16_t kOpTypeSampler = 26;
    constexpr std::uint16_t kOpTypeSampledImage = 27;
    constexpr std::uint16_t kOpTypeArray = 28;
    constexpr std::uint16_t kOpTypeRuntimeArray = 29;
    constexpr std::uint16_t kOpTypeStruct = 30;
    constexpr std::uint16_t kOpTypePointer = 32;
    constexpr std::uint16_t kOpConstantTrue = 41;
    constexpr std::uint16_t kOpConstantFalse = 42;
    constexpr std::uint16_t kOpConstant = 43;
    constexpr std::uint16_t kOpConstantComposite = 44;
    constexpr std::uint16_t kOpFunction = 54;
    constexpr std::uint16_t kOpVariable = 59;
    constexpr std::uint16_t kOpLoad = 61;
    constexpr std::uint16_t kOpCopyMemory = 63;
    constexpr std::uint16_t kOpAccessChain = 65;
    constexpr std::uint16_t kOpInBoundsAccessChain = 66;
    constexpr std::uint16_t kOpDecorate = 71;
    constexpr std::uint16_t kOpMemberDecorate = 72;
    constexpr std::uint16_t kOpINotEqual = 171;
    constexpr std::uint32_t kStorageUniformConstant = 0;
    constexpr std::uint32_t kStorageUniform = 2;
    constexpr std::uint32_t kDecorationBlock = 2;
    constexpr std::uint32_t kDecorationColMajor = 5;
    constexpr std::uint32_t kDecorationArrayStride = 6;
    constexpr std::uint32_t kDecorationMatrixStride = 7;
    constexpr std::uint32_t kDecorationLocation = 30;
    constexpr std::uint32_t kDecorationBinding = 33;
    constexpr std::uint32_t kDecorationDescriptorSet = 34;
    constexpr std::uint32_t kDecorationOffset = 35;

    struct TypeInfo {
        std::uint16_t opcode = 0;
        std::vector<std::uint32_t> operands;  // words after the result id
    };
    std::unordered_map<std::uint32_t, TypeInfo> types;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>
        pointerTypes;  // id -> (storage, pointee)
    std::unordered_map<std::uint32_t, std::string> names;
    // constants: id -> (type id, literal words)
    std::unordered_map<std::uint32_t,
                       std::pair<std::uint32_t, std::vector<std::uint32_t>>>
        constants;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> composites;
    std::unordered_map<std::uint32_t, std::uint32_t> boolConstants;
    // variable id -> (pointer type, initializer id or 0, instruction offset)
    struct VarInfo {
        std::uint32_t ptrType = 0;
        std::uint32_t init = 0;
    };
    std::unordered_map<std::uint32_t, VarInfo> uniformConstVars;
    std::unordered_map<std::uint32_t, GLint> locations;
    std::unordered_set<std::uint32_t> structsWithMemberNames;
    std::uint32_t version = spirv[1];

    auto readString = [&](std::size_t at, std::size_t end) {
        std::string out;
        for (std::size_t w = at; w < end; ++w) {
            const std::uint32_t word = spirv[w];
            for (int b = 0; b < 4; ++b) {
                const char c = static_cast<char>((word >> (8 * b)) & 0xFFu);
                if (c == '\0') return out;
                out.push_back(c);
            }
        }
        return out;
    };

    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > spirv.size()) return false;
        switch (opcode) {
            case kOpName:
                if (wc >= 3) names[spirv[pc + 1]] = readString(pc + 2, pc + wc);
                break;
            case kOpMemberName:
                if (wc >= 4) structsWithMemberNames.insert(spirv[pc + 1]);
                break;
            case kOpTypePointer:
                if (wc >= 4)
                    pointerTypes[spirv[pc + 1]] = {spirv[pc + 2], spirv[pc + 3]};
                break;
            case kOpTypeBool:
            case kOpTypeInt:
            case kOpTypeFloat:
            case kOpTypeVector:
            case kOpTypeMatrix:
            case kOpTypeImage:
            case kOpTypeSampler:
            case kOpTypeSampledImage:
            case kOpTypeArray:
            case kOpTypeRuntimeArray:
            case kOpTypeStruct: {
                TypeInfo info;
                info.opcode = opcode;
                for (std::uint16_t i = 2; i < wc; ++i)
                    info.operands.push_back(spirv[pc + i]);
                types[spirv[pc + 1]] = std::move(info);
                break;
            }
            case kOpConstant:
                if (wc >= 4) {
                    std::vector<std::uint32_t> lit(spirv.begin() + pc + 3,
                                                   spirv.begin() + pc + wc);
                    constants[spirv[pc + 2]] = {spirv[pc + 1], std::move(lit)};
                }
                break;
            case kOpConstantTrue:
                if (wc >= 3) boolConstants[spirv[pc + 2]] = 1;
                break;
            case kOpConstantFalse:
                if (wc >= 3) boolConstants[spirv[pc + 2]] = 0;
                break;
            case kOpConstantComposite:
                if (wc >= 3) {
                    std::vector<std::uint32_t> parts(spirv.begin() + pc + 3,
                                                     spirv.begin() + pc + wc);
                    composites[spirv[pc + 2]] = std::move(parts);
                }
                break;
            case kOpVariable:
                if (wc >= 4 && spirv[pc + 3] == kStorageUniformConstant) {
                    VarInfo v;
                    v.ptrType = spirv[pc + 1];
                    v.init = wc >= 5 ? spirv[pc + 4] : 0;
                    uniformConstVars[spirv[pc + 2]] = v;
                }
                break;
            case kOpDecorate:
                if (wc >= 4 && spirv[pc + 2] == kDecorationLocation)
                    locations[spirv[pc + 1]] = static_cast<GLint>(spirv[pc + 3]);
                break;
            default:
                break;
        }
        pc += wc;
    }

    // Non-opaque check: the pointee type tree must not reach an image,
    // sampler, or runtime array.
    std::function<bool(std::uint32_t)> isOpaque = [&](std::uint32_t id) -> bool {
        auto it = types.find(id);
        if (it == types.end()) return true;  // unknown: leave it alone
        switch (it->second.opcode) {
            case kOpTypeImage:
            case kOpTypeSampler:
            case kOpTypeSampledImage:
            case kOpTypeRuntimeArray:
                return true;
            case kOpTypeArray:
                return isOpaque(it->second.operands[0]);
            case kOpTypeStruct:
                for (std::uint32_t m : it->second.operands)
                    if (isOpaque(m)) return true;
                return false;
            default:
                return false;
        }
    };

    struct Candidate {
        std::uint32_t varId = 0;
        std::uint32_t pointee = 0;
        GLint location = -1;
        std::uint32_t init = 0;
    };
    std::vector<Candidate> candidates;
    for (const auto& [varId, info] : uniformConstVars) {
        auto ptr = pointerTypes.find(info.ptrType);
        if (ptr == pointerTypes.end()) continue;
        if (isOpaque(ptr->second.second)) continue;
        Candidate c;
        c.varId = varId;
        c.pointee = ptr->second.second;
        auto locIt = locations.find(varId);
        c.location = locIt != locations.end() ? locIt->second : -1;
        c.init = info.init;
        candidates.push_back(c);
    }
    if (candidates.empty()) return false;
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) {
                  if (a.location != b.location) {
                      // Located members first, ascending; unlocated last.
                      if (a.location < 0) return false;
                      if (b.location < 0) return true;
                      return a.location < b.location;
                  }
                  return a.varId < b.varId;
              });

    // Bool uniforms. A bare `bool`/`bvecN` reaches this repack as OpTypeBool in
    // UniformConstant storage (glslang emits the logical type for a bare
    // uniform; only an explicitly laid-out block gets the std140 uint form).
    // Inside the synthetic Block it must be uint / uvecN: SPIR-V allows no
    // OpTypeBool in Uniform storage, and SPIRV-Cross sizes Boolean at width 1,
    // so a bool member at a non-zero offset throws "Found a buffer packing
    // case which we cannot represent in MSL" and a sole member at offset 0 is
    // emitted as a 2-byte MSL `short` that misreads the 4-byte upload. Mirror
    // glslang's block convention (GlslangToSpv.cpp
    // convertLoadedBoolInUniformToUint): store uint, convert every load back
    // with OpINotEqual 0. Scalars and vectors only; a bool nested in an array
    // or struct member is refused rather than passed through mis-sized.
    auto boolVecSizeOf = [&](std::uint32_t id) -> std::uint32_t {
        auto it = types.find(id);
        if (it == types.end()) return 0;
        if (it->second.opcode == kOpTypeBool) return 1;
        if (it->second.opcode == kOpTypeVector &&
            it->second.operands.size() >= 2) {
            auto et = types.find(it->second.operands[0]);
            if (et != types.end() && et->second.opcode == kOpTypeBool)
                return it->second.operands[1];
        }
        return 0;
    };
    std::function<bool(std::uint32_t)> containsBool =
        [&](std::uint32_t id) -> bool {
            auto it = types.find(id);
            if (it == types.end()) return false;
            switch (it->second.opcode) {
                case kOpTypeBool:
                    return true;
                case kOpTypeVector:
                case kOpTypeMatrix:
                case kOpTypeArray:
                    return !it->second.operands.empty() &&
                           containsBool(it->second.operands[0]);
                case kOpTypeStruct:
                    for (std::uint32_t m : it->second.operands)
                        if (containsBool(m)) return true;
                    return false;
                default:
                    return false;
            }
        };
    for (const Candidate& c : candidates) {
        if (containsBool(c.pointee) && boolVecSizeOf(c.pointee) == 0) {
            if (diag) *diag = "gl_spirv repack: bool inside an array or struct uniform is unsupported";
            return false;
        }
    }

    // std140 layout for the synthetic block.
    std::function<bool(std::uint32_t, std::uint32_t&, std::uint32_t&)>
        std140SizeAlign = [&](std::uint32_t id, std::uint32_t& size,
                              std::uint32_t& align) -> bool {
        auto it = types.find(id);
        if (it == types.end()) return false;
        const TypeInfo& t = it->second;
        switch (t.opcode) {
            case kOpTypeBool:
                size = 4; align = 4; return true;
            case kOpTypeInt:
                size = t.operands.empty() ? 4 : t.operands[0] / 8;
                align = size;
                return size == 4 || size == 8;
            case kOpTypeFloat:
                size = t.operands.empty() ? 4 : t.operands[0] / 8;
                align = size;
                return size == 4 || size == 8;
            case kOpTypeVector: {
                std::uint32_t cs = 0, ca = 0;
                if (!std140SizeAlign(t.operands[0], cs, ca)) return false;
                const std::uint32_t n = t.operands[1];
                size = cs * n;
                align = cs * (n == 2 ? 2 : 4);
                return n >= 2 && n <= 4;
            }
            case kOpTypeMatrix: {
                // Column-major array of column vectors, stride rounded to 16.
                std::uint32_t cs = 0, ca = 0;
                if (!std140SizeAlign(t.operands[0], cs, ca)) return false;
                const std::uint32_t stride = (std::max<std::uint32_t>(ca, 16u));
                size = stride * t.operands[1];
                align = stride;
                return true;
            }
            case kOpTypeArray: {
                std::uint32_t es = 0, ea = 0;
                if (!std140SizeAlign(t.operands[0], es, ea)) return false;
                auto lenIt = constants.find(t.operands[1]);
                if (lenIt == constants.end() ||
                    lenIt->second.second.empty()) return false;
                const std::uint32_t len = lenIt->second.second[0];
                const std::uint32_t stride =
                    ((std::max<std::uint32_t>(es, ea) + 15u) / 16u) * 16u;
                size = stride * len;
                align = 16;
                return true;
            }
            case kOpTypeStruct: {
                std::uint32_t off = 0, maxAlign = 16;
                for (std::uint32_t m : t.operands) {
                    std::uint32_t ms = 0, ma = 0;
                    if (!std140SizeAlign(m, ms, ma)) return false;
                    maxAlign = std::max(maxAlign, ma);
                    off = ((off + ma - 1) / ma) * ma;
                    off += ms;
                }
                align = ((maxAlign + 15u) / 16u) * 16u;
                size = ((off + align - 1) / align) * align;
                return true;
            }
            default:
                return false;
        }
    };

    struct MemberLayout {
        std::uint32_t offset = 0;
    };
    std::vector<MemberLayout> layout(candidates.size());
    {
        std::uint32_t cursor = 0;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            std::uint32_t sz = 0, al = 0;
            if (!std140SizeAlign(candidates[i].pointee, sz, al)) {
                if (diag) *diag = "gl_spirv repack: unsupported uniform type";
                return false;
            }
            cursor = ((cursor + al - 1) / al) * al;
            layout[i].offset = cursor;
            cursor += sz;
        }
    }

    // Flatten an initializer constant tree to raw words.
    std::function<bool(std::uint32_t, std::vector<std::uint32_t>&, bool&)>
        flattenInit = [&](std::uint32_t id, std::vector<std::uint32_t>& out,
                          bool& isDouble) -> bool {
        auto bIt = boolConstants.find(id);
        if (bIt != boolConstants.end()) {
            out.push_back(bIt->second);
            return true;
        }
        auto cIt = constants.find(id);
        if (cIt != constants.end()) {
            if (cIt->second.second.size() == 2) isDouble = true;
            for (std::uint32_t w : cIt->second.second) out.push_back(w);
            return true;
        }
        auto compIt = composites.find(id);
        if (compIt != composites.end()) {
            for (std::uint32_t part : compIt->second)
                if (!flattenInit(part, out, isDouble)) return false;
            return true;
        }
        return false;  // spec constants and anything else: no seeding
    };

    // Id allocation.
    std::uint32_t nextId = spirv[3];
    auto newId = [&]() { return nextId++; };

    // Reusable integer constants for member indices: value -> constant id.
    std::unordered_map<std::uint32_t, std::uint32_t> indexConstants;
    std::uint32_t uintTypeId = 0;
    for (const auto& [id, t] : types) {
        if (t.opcode == kOpTypeInt && t.operands.size() >= 2 &&
            t.operands[0] == 32 && t.operands[1] == 0) {
            uintTypeId = id;
            break;
        }
    }
    for (const auto& [cid, tv] : constants) {
        auto tIt = types.find(tv.first);
        if (tIt == types.end() || tIt->second.opcode != kOpTypeInt) continue;
        if (tIt->second.operands.size() >= 1 && tIt->second.operands[0] == 32 &&
            tv.second.size() == 1) {
            indexConstants.emplace(tv.second[0], cid);
        }
    }
    const bool needUintType = uintTypeId == 0;
    if (needUintType) uintTypeId = newId();
    // Storage types for bool members: uint / uvecN. An existing uvecN of the
    // module's uint is reused (SPIR-V forbids duplicate non-aggregate type
    // declarations); zero constants are fresh (duplicate constants are legal).
    std::unordered_map<std::uint32_t, std::uint32_t> uvecTypeFor;  // N -> type
    std::vector<std::uint32_t> newUvecTypes;                       // (id, N) flat
    std::unordered_map<std::uint32_t, std::uint32_t> boolZeroFor;  // N -> const
    if (!needUintType) {
        for (const auto& [id, t] : types) {
            if (t.opcode == kOpTypeVector && t.operands.size() >= 2 &&
                t.operands[0] == uintTypeId)
                uvecTypeFor.emplace(t.operands[1], id);
        }
    }
    std::unordered_map<std::uint32_t, std::uint32_t> storageTypeFor;
    auto storageOf = [&](std::uint32_t typeId) -> std::uint32_t {
        const std::uint32_t n = boolVecSizeOf(typeId);
        if (n == 0) return typeId;
        auto it = storageTypeFor.find(typeId);
        if (it != storageTypeFor.end()) return it->second;
        std::uint32_t storage = uintTypeId;
        if (n > 1) {
            auto vt = uvecTypeFor.find(n);
            if (vt == uvecTypeFor.end()) {
                storage = newId();
                uvecTypeFor.emplace(n, storage);
                newUvecTypes.push_back(storage);
                newUvecTypes.push_back(n);
            } else {
                storage = vt->second;
            }
        }
        if (!boolZeroFor.count(1)) boolZeroFor.emplace(1, newId());
        if (n > 1 && !boolZeroFor.count(n)) boolZeroFor.emplace(n, newId());
        storageTypeFor.emplace(typeId, storage);
        return storage;
    };
    for (const Candidate& c : candidates) (void)storageOf(c.pointee);
    // Id bound once the type section has been emitted: a bool storage type or
    // zero constant first seen after that point was never declared.
    std::uint32_t typeIdBound = 0;
    std::vector<std::uint32_t> newIndexConstants;  // (id, value) pairs flat
    auto indexConstant = [&](std::uint32_t value) {
        auto it = indexConstants.find(value);
        if (it != indexConstants.end()) return it->second;
        const std::uint32_t id = newId();
        indexConstants.emplace(value, id);
        newIndexConstants.push_back(id);
        newIndexConstants.push_back(value);
        return id;
    };

    const std::uint32_t blockStructId = newId();
    const std::uint32_t blockPtrId = newId();
    const std::uint32_t blockVarId = newId();

    // Uniform-storage pointer types per pointee reached by loads/chains.
    std::unordered_map<std::uint32_t, std::uint32_t> uniformPtrFor;
    auto uniformPtr = [&](std::uint32_t pointee) {
        auto it = uniformPtrFor.find(pointee);
        if (it != uniformPtrFor.end()) return it->second;
        const std::uint32_t id = newId();
        uniformPtrFor.emplace(pointee, id);
        return id;
    };

    std::unordered_map<std::uint32_t, std::size_t> memberIndexOf;
    for (std::size_t i = 0; i < candidates.size(); ++i)
        memberIndexOf[candidates[i].varId] = i;

    // Pre-scan the function bodies so every uniformPtr() id exists before
    // we emit the type section.
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > spirv.size()) break;
        if ((opcode == kOpAccessChain || opcode == kOpInBoundsAccessChain) &&
            wc >= 4 && memberIndexOf.count(spirv[pc + 3])) {
            auto ptr = pointerTypes.find(spirv[pc + 1]);
            if (ptr != pointerTypes.end())
                (void)uniformPtr(storageOf(ptr->second.second));
        } else if (opcode == kOpLoad && wc >= 4 &&
                   memberIndexOf.count(spirv[pc + 3])) {
            (void)uniformPtr(
                storageOf(candidates[memberIndexOf[spirv[pc + 3]]].pointee));
        } else if (opcode == kOpCopyMemory && wc >= 3 &&
                   (memberIndexOf.count(spirv[pc + 1]) ||
                    memberIndexOf.count(spirv[pc + 2]))) {
            for (std::size_t w = pc + 1; w <= pc + 2; ++w) {
                if (memberIndexOf.count(spirv[w]) &&
                    boolVecSizeOf(candidates[memberIndexOf[spirv[w]]].pointee) != 0) {
                    if (diag) *diag = "gl_spirv repack: OpCopyMemory of a bool uniform is unsupported";
                    return false;
                }
            }
            if (memberIndexOf.count(spirv[pc + 1]))
                (void)uniformPtr(candidates[memberIndexOf[spirv[pc + 1]]].pointee);
            if (memberIndexOf.count(spirv[pc + 2]))
                (void)uniformPtr(candidates[memberIndexOf[spirv[pc + 2]]].pointee);
        }
        pc += wc;
    }
    // Member index constants exist up front too.
    for (std::size_t i = 0; i < candidates.size(); ++i)
        (void)indexConstant(static_cast<std::uint32_t>(i));

    // Emit the new module.
    std::vector<std::uint32_t> out;
    out.reserve(spirv.size() + 64 * candidates.size());
    out.insert(out.end(), spirv.begin(), spirv.begin() + 5);

    auto emit = [&](std::uint16_t opcode,
                    std::initializer_list<std::uint32_t> words) {
        out.push_back(static_cast<std::uint32_t>(
                          (words.size() + 1) << 16) |
                      opcode);
        for (std::uint32_t w : words) out.push_back(w);
    };
    auto emitVec = [&](std::uint16_t opcode,
                       const std::vector<std::uint32_t>& words) {
        out.push_back(
            static_cast<std::uint32_t>((words.size() + 1) << 16) | opcode);
        for (std::uint32_t w : words) out.push_back(w);
    };
    auto packString = [&](const std::string& s,
                          std::vector<std::uint32_t>& words) {
        std::uint32_t word = 0;
        int b = 0;
        for (char c : s) {
            word |= static_cast<std::uint32_t>(
                        static_cast<unsigned char>(c))
                    << (8 * b);
            if (++b == 4) {
                words.push_back(word);
                word = 0;
                b = 0;
            }
        }
        words.push_back(word);  // includes the terminator
    };

    bool emittedDebug = false;
    bool emittedAnnotations = false;
    bool emittedTypes = false;
    auto emitDebugAdditions = [&]() {
        if (emittedDebug) return;
        emittedDebug = true;
        {
            std::vector<std::uint32_t> w{blockStructId};
            packString("_DefaultUniforms", w);
            emitVec(kOpName, w);
        }
        {
            std::vector<std::uint32_t> w{blockVarId};
            packString("_DefaultUniforms", w);
            emitVec(kOpName, w);
        }
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            auto nameIt = names.find(candidates[i].varId);
            std::string memberName;
            if (nameIt != names.end() && !nameIt->second.empty()) {
                memberName = nameIt->second;
            } else {
                // Name-stripped module: the layout/value joins downstream
                // are name-keyed, so every member needs a UNIQUE internal
                // name. The public query surface blanks the _appgl_spv_u
                // prefix back to "" (the CTS stripped-module contract).
                memberName = "_appgl_spv_u" +
                    std::to_string(candidates[i].location >= 0
                                       ? candidates[i].location
                                       : static_cast<GLint>(1000 + i));
            }
            std::vector<std::uint32_t> w{blockStructId,
                                         static_cast<std::uint32_t>(i)};
            packString(memberName, w);
            emitVec(kOpMemberName, w);
        }
        // The same joins see each leaf of a struct-typed member under the
        // name composed from the member names on its path; when the module
        // names no member of the struct, every leaf of one element composes
        // the same name (each member of s[1] in a nameless `S s[2]` reflects
        // as "_appgl_spv_u6[1].") and would take the first leaf's value.
        // The members of such a struct, reached from a uniform that has no
        // name either, take internal names of their own, which the public
        // query surface blanks with the rest.
        std::unordered_set<std::uint32_t> internallyNamed;
        std::function<void(std::uint32_t)> nameNamelessMembers =
            [&](std::uint32_t typeId) {
                auto tIt = types.find(typeId);
                if (tIt == types.end()) return;
                if (tIt->second.opcode == kOpTypeArray) {
                    if (!tIt->second.operands.empty())
                        nameNamelessMembers(tIt->second.operands[0]);
                    return;
                }
                if (tIt->second.opcode != kOpTypeStruct ||
                    !internallyNamed.insert(typeId).second)
                    return;
                const bool named = structsWithMemberNames.count(typeId) != 0;
                for (std::size_t m = 0; m < tIt->second.operands.size(); ++m) {
                    if (!named) {
                        std::vector<std::uint32_t> w{
                            typeId, static_cast<std::uint32_t>(m)};
                        packString("_appgl_spv_m" + std::to_string(m), w);
                        emitVec(kOpMemberName, w);
                    }
                    nameNamelessMembers(tIt->second.operands[m]);
                }
            };
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            auto nameIt = names.find(candidates[i].varId);
            if (nameIt == names.end() || nameIt->second.empty())
                nameNamelessMembers(candidates[i].pointee);
        }
    };
    // The matrix a type reaches through any number of array dimensions (0 when
    // it reaches none): an array of matrices is laid out as its matrices are.
    std::function<std::uint32_t(std::uint32_t)> matrixUnderArrays =
        [&](std::uint32_t id) -> std::uint32_t {
            auto it = types.find(id);
            if (it == types.end()) return 0;
            if (it->second.opcode == kOpTypeMatrix) return id;
            if (it->second.opcode == kOpTypeArray && !it->second.operands.empty())
                return matrixUnderArrays(it->second.operands[0]);
            return 0;
        };
    // Member decorations for matrix-bearing and array/struct members.
    std::function<void(std::uint32_t)> decorateInterior =
        [&](std::uint32_t id) {
            auto it = types.find(id);
            if (it == types.end()) return;
            const TypeInfo& t = it->second;
            if (t.opcode == kOpTypeArray) {
                std::uint32_t es = 0, ea = 0;
                if (std140SizeAlign(t.operands[0], es, ea)) {
                    const std::uint32_t stride =
                        ((std::max(es, ea) + 15u) / 16u) * 16u;
                    emit(kOpDecorate, {id, kDecorationArrayStride, stride});
                }
                decorateInterior(t.operands[0]);
            } else if (t.opcode == kOpTypeStruct) {
                std::uint32_t off = 0;
                for (std::size_t m = 0; m < t.operands.size(); ++m) {
                    std::uint32_t ms = 0, ma = 0;
                    if (!std140SizeAlign(t.operands[m], ms, ma)) return;
                    off = ((off + ma - 1) / ma) * ma;
                    emit(kOpMemberDecorate,
                         {id, static_cast<std::uint32_t>(m),
                          kDecorationOffset, off});
                    auto mt = types.find(matrixUnderArrays(t.operands[m]));
                    if (mt != types.end()) {
                        std::uint32_t cs = 0, ca = 0;
                        std140SizeAlign(mt->second.operands[0], cs, ca);
                        emit(kOpMemberDecorate,
                             {id, static_cast<std::uint32_t>(m),
                              kDecorationColMajor});
                        emit(kOpMemberDecorate,
                             {id, static_cast<std::uint32_t>(m),
                              kDecorationMatrixStride,
                              std::max<std::uint32_t>(ca, 16u)});
                    }
                    off += ms;
                    decorateInterior(t.operands[m]);
                }
            }
        };
    std::unordered_set<std::uint32_t> interiorDecorated;
    auto emitAnnotationAdditions = [&]() {
        if (emittedAnnotations) return;
        emittedAnnotations = true;
        emit(kOpDecorate, {blockStructId, kDecorationBlock});
        emit(kOpDecorate, {blockVarId, kDecorationDescriptorSet, 0});
        emit(kOpDecorate, {blockVarId, kDecorationBinding, 0});
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            emit(kOpMemberDecorate,
                 {blockStructId, static_cast<std::uint32_t>(i),
                  kDecorationOffset, layout[i].offset});
            const std::uint32_t matrixType =
                matrixUnderArrays(candidates[i].pointee);
            if (matrixType != 0) {
                auto mtt = types.find(matrixType);
                std::uint32_t cs = 0, ca = 0;
                std140SizeAlign(mtt->second.operands[0], cs, ca);
                emit(kOpMemberDecorate,
                     {blockStructId, static_cast<std::uint32_t>(i),
                      kDecorationColMajor});
                emit(kOpMemberDecorate,
                     {blockStructId, static_cast<std::uint32_t>(i),
                      kDecorationMatrixStride,
                      std::max<std::uint32_t>(ca, 16u)});
            }
            if (interiorDecorated.insert(candidates[i].pointee).second)
                decorateInterior(candidates[i].pointee);
        }
    };
    auto emitTypeAdditions = [&]() {
        if (emittedTypes) return;
        emittedTypes = true;
        if (needUintType) emit(kOpTypeInt, {uintTypeId, 32, 0});
        for (std::size_t i = 0; i + 1 < newUvecTypes.size(); i += 2)
            emit(kOpTypeVector, {newUvecTypes[i], uintTypeId, newUvecTypes[i + 1]});
        for (std::size_t i = 0; i + 1 < newIndexConstants.size(); i += 2) {
            emit(kOpConstant, {uintTypeId, newIndexConstants[i],
                               newIndexConstants[i + 1]});
        }
        if (boolZeroFor.count(1))
            emit(kOpConstant, {uintTypeId, boolZeroFor.at(1), 0});
        for (const auto& [n, zeroId] : boolZeroFor) {
            if (n == 1) continue;
            std::vector<std::uint32_t> w{uvecTypeFor.at(n), zeroId};
            for (std::uint32_t k = 0; k < n; ++k) w.push_back(boolZeroFor.at(1));
            emitVec(kOpConstantComposite, w);
        }
        {
            std::vector<std::uint32_t> w{blockStructId};
            for (const Candidate& c : candidates) w.push_back(storageOf(c.pointee));
            emitVec(kOpTypeStruct, w);
        }
        typeIdBound = nextId;
        emit(kOpTypePointer, {blockPtrId, kStorageUniform, blockStructId});
        for (const auto& [pointee, ptrId] : uniformPtrFor)
            emit(kOpTypePointer, {ptrId, kStorageUniform, pointee});
        emit(kOpVariable, {blockPtrId, blockVarId, kStorageUniform});
    };

    // Side table. SPIRV-Cross flattens struct-typed block members into one
    // reflection member per leaf ("s.b", "s.c"), and GL assigns each leaf
    // its own consecutive location from the struct's base — so a plain
    // struct candidate expands into per-leaf entries to keep the pairing
    // with reflection order (index-matches-location pins this).
    std::unordered_map<std::uint32_t,
                       std::unordered_map<std::uint32_t, std::string>>
        memberNamesByStruct;
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > spirv.size()) break;
        if (opcode == kOpMemberName && wc >= 4) {
            memberNamesByStruct[spirv[pc + 1]][spirv[pc + 2]] =
                readString(pc + 3, pc + wc);
        }
        pc += wc;
    }
    sideTable.clear();
    // F58-d: `initId` is the constant initialising this leaf (0 = none); a
    // struct or array initializer is an OpConstantComposite whose
    // constituents line up with the members / elements.
    std::function<void(std::uint32_t, const std::string&, GLint&, std::uint32_t)>
        expandLeaves = [&](std::uint32_t typeId, const std::string& prefix,
                           GLint& loc, std::uint32_t initId) {
            auto it = types.find(typeId);
            auto constituentOf = [&](std::uint32_t compositeId, std::size_t index) -> std::uint32_t {
                if (compositeId == 0) return 0u;
                auto cIt = composites.find(compositeId);
                return (cIt != composites.end() && index < cIt->second.size()) ? cIt->second[index] : 0u;
            };
            if (it != types.end() && it->second.opcode == kOpTypeArray) {
                // An array of structs reflects as one leaf per element per
                // member (`value.colors[1].r`); expand it the same way.
                auto elemIt = types.find(it->second.operands[0]);
                auto lenIt = constants.find(it->second.operands[1]);
                if (elemIt != types.end() && elemIt->second.opcode == kOpTypeStruct &&
                    lenIt != constants.end() && !lenIt->second.second.empty()) {
                    const std::uint32_t len = lenIt->second.second[0];
                    for (std::uint32_t e = 0; e < len; ++e) {
                        expandLeaves(it->second.operands[0],
                                     prefix.empty() ? prefix : prefix + "[" + std::to_string(e) + "]",
                                     loc, constituentOf(initId, e));
                    }
                    return;
                }
            }
            if (it != types.end() && it->second.opcode == kOpTypeStruct) {
                for (std::size_t m = 0; m < it->second.operands.size(); ++m) {
                    std::string leafName;
                    if (!prefix.empty()) {
                        auto sIt = memberNamesByStruct.find(typeId);
                        std::string memberName;
                        if (sIt != memberNamesByStruct.end()) {
                            auto mIt = sIt->second.find(
                                static_cast<std::uint32_t>(m));
                            if (mIt != sIt->second.end())
                                memberName = mIt->second;
                        }
                        if (!memberName.empty())
                            leafName = prefix + "." + memberName;
                    }
                    expandLeaves(it->second.operands[m], leafName, loc,
                                 constituentOf(initId, m));
                }
                return;
            }
            SpirvRepackedUniform entry;
            entry.name = prefix;
            entry.location = loc;
            if (initId != 0) {
                bool isDouble = false;
                std::vector<std::uint32_t> words;
                if (flattenInit(initId, words, isDouble)) {
                    entry.initWords = std::move(words);
                    entry.initIsDouble = isDouble;
                }
            }
            if (loc >= 0) {
                GLint span = 1;
                if (it != types.end() && it->second.opcode == kOpTypeArray) {
                    auto lenIt = constants.find(it->second.operands[1]);
                    if (lenIt != constants.end() &&
                        !lenIt->second.second.empty()) {
                        span = static_cast<GLint>(lenIt->second.second[0]);
                    }
                }
                loc += span;
            }
            sideTable.push_back(std::move(entry));
        };
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        auto tIt = types.find(candidates[i].pointee);
        const bool isPlainStruct =
            tIt != types.end() && tIt->second.opcode == kOpTypeStruct;
        // An array of structs reflects as one member per element per leaf
        // (`s[1].c4`), located in that order from the uniform's location,
        // so its entries expand the same way as a plain struct's.
        bool isStructArray = false;
        if (tIt != types.end() && tIt->second.opcode == kOpTypeArray &&
            !tIt->second.operands.empty()) {
            auto elemIt = types.find(tIt->second.operands[0]);
            isStructArray = elemIt != types.end() &&
                            elemIt->second.opcode == kOpTypeStruct;
        }
        if (isPlainStruct || isStructArray) {
            std::string base;
            auto nameIt = names.find(candidates[i].varId);
            if (nameIt != names.end()) base = nameIt->second;
            GLint loc = candidates[i].location;
            expandLeaves(candidates[i].pointee, base, loc, candidates[i].init);
            continue;
        }
        // F58-d: an array of arrays reflects as one member per OUTER element
        // (`u_color[0][0]`, `u_color[1][0]`), each spanning the inner length
        // of locations; the side table is index-matched to that list, so it
        // carries one entry per outer element too.
        if (tIt != types.end() && tIt->second.opcode == kOpTypeArray) {
            auto innerIt = types.find(tIt->second.operands[0]);
            auto outerLenIt = constants.find(tIt->second.operands[1]);
            if (innerIt != types.end() && innerIt->second.opcode == kOpTypeArray &&
                outerLenIt != constants.end() && !outerLenIt->second.second.empty()) {
                GLint innerSpan = 1;
                for (auto dimIt = innerIt; dimIt != types.end() && dimIt->second.opcode == kOpTypeArray;) {
                    auto lenIt = constants.find(dimIt->second.operands[1]);
                    if (lenIt == constants.end() || lenIt->second.second.empty()) break;
                    innerSpan *= static_cast<GLint>(lenIt->second.second[0]);
                    dimIt = types.find(dimIt->second.operands[0]);
                }
                const std::uint32_t outerLen = outerLenIt->second.second[0];
                std::string base;
                auto nameIt = names.find(candidates[i].varId);
                if (nameIt != names.end()) base = nameIt->second;
                for (std::uint32_t e = 0; e < outerLen; ++e) {
                    SpirvRepackedUniform entry;
                    if (!base.empty()) entry.name = base + "[" + std::to_string(e) + "]";
                    entry.location = candidates[i].location >= 0
                        ? candidates[i].location + static_cast<GLint>(e) * innerSpan : -1;
                    if (candidates[i].init != 0) {
                        auto cIt = composites.find(candidates[i].init);
                        if (cIt != composites.end() && e < cIt->second.size()) {
                            bool isDouble = false;
                            std::vector<std::uint32_t> words;
                            if (flattenInit(cIt->second[e], words, isDouble)) {
                                entry.initWords = std::move(words);
                                entry.initIsDouble = isDouble;
                            }
                        }
                    }
                    sideTable.push_back(std::move(entry));
                }
                continue;
            }
        }
        SpirvRepackedUniform entry;
        auto nameIt = names.find(candidates[i].varId);
        if (nameIt != names.end()) entry.name = nameIt->second;
        entry.location = candidates[i].location;
        entry.boolVecSize =
            static_cast<GLint>(boolVecSizeOf(candidates[i].pointee));
        if (candidates[i].init != 0) {
            bool isDouble = false;
            std::vector<std::uint32_t> words;
            if (flattenInit(candidates[i].init, words, isDouble)) {
                entry.initWords = std::move(words);
                entry.initIsDouble = isDouble;
            }
        }
        sideTable.push_back(std::move(entry));
    }

    bool inFunctions = false;
    // Access chains whose result now points at bool STORAGE (uint / uvecN):
    // a load through one must convert back to the declared bool type.
    std::unordered_set<std::uint32_t> boolChains;
    for (std::size_t pc = 5; pc < spirv.size();) {
        const std::uint32_t inst = spirv[pc];
        const std::uint16_t opcode = static_cast<std::uint16_t>(inst & 0xFFFFu);
        const std::uint16_t wc = static_cast<std::uint16_t>(inst >> 16);
        if (wc == 0 || pc + wc > spirv.size()) break;

        // Section boundaries: debug additions go right before the first
        // annotation or type; annotation additions right before the first
        // type/constant/global; type additions right before OpFunction.
        if (!emittedDebug &&
            (opcode == kOpDecorate || opcode == kOpMemberDecorate ||
             (opcode >= kOpTypeBool && opcode <= kOpTypePointer) ||
             opcode == kOpConstant || opcode == kOpConstantTrue ||
             opcode == kOpConstantFalse || opcode == kOpConstantComposite ||
             opcode == kOpVariable || opcode == kOpFunction)) {
            emitDebugAdditions();
        }
        if (!emittedAnnotations &&
            ((opcode >= kOpTypeBool && opcode <= kOpTypePointer) ||
             opcode == kOpConstant || opcode == kOpConstantTrue ||
             opcode == kOpConstantFalse || opcode == kOpConstantComposite ||
             opcode == kOpVariable || opcode == kOpFunction)) {
            emitAnnotationAdditions();
        }
        if (opcode == kOpFunction && !inFunctions) {
            inFunctions = true;
            emitTypeAdditions();
        }

        if (opcode == kOpEntryPoint) {
            // Drop repacked variables from the interface; on 1.4+ add the
            // block variable (Uniform storage joins the interface there).
            std::vector<std::uint32_t> words;
            words.push_back(spirv[pc + 1]);  // execution model
            words.push_back(spirv[pc + 2]);  // entry point id
            std::size_t w = pc + 3;
            // name literal: consume words until terminator
            while (w < pc + wc) {
                const std::uint32_t word = spirv[w];
                words.push_back(word);
                ++w;
                bool terminated = false;
                for (int b = 0; b < 4; ++b) {
                    if (((word >> (8 * b)) & 0xFFu) == 0) {
                        terminated = true;
                        break;
                    }
                }
                if (terminated) break;
            }
            for (; w < pc + wc; ++w) {
                if (memberIndexOf.count(spirv[w])) continue;
                words.push_back(spirv[w]);
            }
            if (version >= 0x00010400u) words.push_back(blockVarId);
            emitVec(kOpEntryPoint, words);
            pc += wc;
            continue;
        }
        if (opcode == kOpName && wc >= 3 && memberIndexOf.count(spirv[pc + 1])) {
            pc += wc;  // name moves to OpMemberName
            continue;
        }
        if (opcode == kOpDecorate && wc >= 3 &&
            memberIndexOf.count(spirv[pc + 1])) {
            pc += wc;  // Location (and any other var decoration) is retired
            continue;
        }
        if (opcode == kOpVariable && wc >= 4 &&
            memberIndexOf.count(spirv[pc + 2])) {
            pc += wc;  // replaced by the block variable
            continue;
        }
        if ((opcode == kOpAccessChain || opcode == kOpInBoundsAccessChain) &&
            wc >= 4 && memberIndexOf.count(spirv[pc + 3])) {
            const std::size_t member = memberIndexOf[spirv[pc + 3]];
            auto ptr = pointerTypes.find(spirv[pc + 1]);
            std::vector<std::uint32_t> words;
            if (ptr != pointerTypes.end()) {
                const std::uint32_t storage = storageOf(ptr->second.second);
                if (storage != ptr->second.second) boolChains.insert(spirv[pc + 2]);
                words.push_back(uniformPtr(storage));
            } else {
                words.push_back(spirv[pc + 1]);
            }
            words.push_back(spirv[pc + 2]);
            words.push_back(blockVarId);
            words.push_back(
                indexConstant(static_cast<std::uint32_t>(member)));
            for (std::size_t w = pc + 4; w < pc + wc; ++w)
                words.push_back(spirv[w]);
            emitVec(opcode, words);
            pc += wc;
            continue;
        }
        if (opcode == kOpLoad && wc >= 4 &&
            (memberIndexOf.count(spirv[pc + 3]) ||
             boolChains.count(spirv[pc + 3]))) {
            std::uint32_t pointer = spirv[pc + 3];
            if (memberIndexOf.count(pointer)) {
                const std::size_t member = memberIndexOf[pointer];
                const std::uint32_t chainId = newId();
                emit(kOpAccessChain,
                     {uniformPtr(storageOf(candidates[member].pointee)), chainId,
                      blockVarId,
                      indexConstant(static_cast<std::uint32_t>(member))});
                pointer = chainId;
            }
            const std::uint32_t resultType = spirv[pc + 1];
            const std::uint32_t storage = storageOf(resultType);
            std::uint32_t zeroId = 0;
            if (storage != resultType) {
                auto zero = boolZeroFor.find(boolVecSizeOf(resultType));
                if (zero == boolZeroFor.end() || zero->second >= typeIdBound ||
                    storage >= typeIdBound) {
                    if (diag) *diag = "gl_spirv repack: bool uniform storage type reached after type emission";
                    return false;
                }
                zeroId = zero->second;
            }
            // Load the storage type; a bool member then converts back with
            // OpINotEqual 0 (non-zero is true, the GLSL convention).
            const std::uint32_t loadedId =
                storage != resultType ? newId() : spirv[pc + 2];
            std::vector<std::uint32_t> words;
            words.push_back(storage);
            words.push_back(loadedId);
            words.push_back(pointer);
            for (std::size_t w = pc + 4; w < pc + wc; ++w)
                words.push_back(spirv[w]);
            emitVec(kOpLoad, words);
            if (storage != resultType)
                emit(kOpINotEqual, {resultType, spirv[pc + 2], loadedId, zeroId});
            pc += wc;
            continue;
        }
        if (opcode == kOpCopyMemory && wc >= 3 &&
            (memberIndexOf.count(spirv[pc + 1]) ||
             memberIndexOf.count(spirv[pc + 2]))) {
            std::uint32_t target = spirv[pc + 1];
            std::uint32_t source = spirv[pc + 2];
            if (memberIndexOf.count(target)) {
                const std::size_t member = memberIndexOf[target];
                const std::uint32_t chainId = newId();
                emit(kOpAccessChain,
                     {uniformPtr(candidates[member].pointee), chainId,
                      blockVarId,
                      indexConstant(static_cast<std::uint32_t>(member))});
                target = chainId;
            }
            if (memberIndexOf.count(source)) {
                const std::size_t member = memberIndexOf[source];
                const std::uint32_t chainId = newId();
                emit(kOpAccessChain,
                     {uniformPtr(candidates[member].pointee), chainId,
                      blockVarId,
                      indexConstant(static_cast<std::uint32_t>(member))});
                source = chainId;
            }
            std::vector<std::uint32_t> words;
            words.push_back(target);
            words.push_back(source);
            for (std::size_t w = pc + 3; w < pc + wc; ++w)
                words.push_back(spirv[w]);
            emitVec(kOpCopyMemory, words);
            pc += wc;
            continue;
        }

        for (std::size_t w = pc; w < pc + wc; ++w) out.push_back(spirv[w]);
        pc += wc;
    }
    // A module with no functions (impossible for a shader) would leave the
    // additions unemitted; guard anyway.
    emitDebugAdditions();
    emitAnnotationAdditions();
    if (!inFunctions) emitTypeAdditions();

    out[3] = nextId;
    spirv = std::move(out);
    return true;
}

}  // namespace

// The link of `program`. GLContext::linkProgram (GLContextShaderProgramBinary.inc.mm)
// records the inputs it reads for GetProgramBinary around it.
bool GLContext::linkProgramExecutable(GLuint program) {
    GLProgramObject* programObject = impl_->objects->programs().get(program);
    if (programObject == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }

    // Phase 8X Group 4d follow-up²³ — link-path crash-site instrumentation.
    // The fw²² smoke identified Spring's Sky shader (program 28) SIGABRT'ing
    // between the `compileGLSLProgram` NSLog and the final `linkProgram`
    // NSLog. All Metal pipeline work (`newLibraryWithSource`,
    // `newRenderPipelineStateWithDescriptor`) lives in `MetalFrameGraph.mm`
    // and is only reached at draw time — so the only work between those two
    // log lines is glslang cross-stage link + SPIRV-Cross spirvToMSL/reflect.
    // These markers bracket each sub-step so BAR's crash handler can tell
    // which one is the last to run before abort. Each marker is followed by
    // an explicit `fflush(stderr)` to survive the libunwind double-abort that
    // fw²² verification §5.3 documented (`fsync(STDERR_FILENO)` Spring-side
    // fix is separate and still deferred).
    APPGL_LOG(SHADER, @"[GL] linkProgram-begin program=%u", program);
    fflush(stderr);
    // A program pipeline's draw may have composed the pipeline's stages on
    // this object: the link starts from the program's own executable.
    impl_->restoreSplicedProgramStages(*programObject);

    // The c2 compatibility machinery is deliberately link-attempt local.
    // Detect the directive before clearing any executable state so failed
    // ARB relinks can preserve the previous executable without changing the
    // long-standing failed-relink behavior of ordinary core programs.
    const bool attemptUsesArbGeometryShader4LinkView = std::any_of(
        programObject->attachedShaders.begin(),
        programObject->attachedShaders.end(),
        [&](GLuint shaderId) {
            const GLShaderObject* shaderObject =
                impl_->objects->shaders().get(shaderId);
            return shaderObject != nullptr &&
                   shaderObject->stage == GL_GEOMETRY_SHADER &&
                   !shaderObject->isSpirvBinary &&
                   scanGeometryShader4Directive(shaderObject->source).active();
        });
    const bool hadPriorExecutable = programObject->hasExecutable();
    const auto priorUniforms = programObject->uniforms;
    const auto priorAttributes = programObject->attributes;
    const auto priorUniformValues = programObject->uniformValues;
    const auto priorPipelineEmulationStageUniforms =
        programObject->pipelineEmulationStageUniforms;
    const auto priorPipelineEmulationStageUniformValues =
        programObject->pipelineEmulationStageUniformValues;
    const auto priorPipelineEmulationStageUniformsValid =
        programObject->pipelineEmulationStageUniformsValid;
    const auto priorSynthesizedMatrixSlots =
        programObject->synthesizedMatrixSlots;
    const GLint priorPipelineEmulationFragmentVertexProgramTwoSideSlot =
        programObject->pipelineEmulationFragmentVertexProgramTwoSideSlot;
    const GLbitfield priorLinkedStageBits = programObject->linkedStageBits;
    const GLbitfield priorSynthesizedStageBits = programObject->synthesizedStageBits;
    const std::uint32_t priorAdvancedBlendSupportMask =
        programObject->advancedBlendSupportMask;
    const bool priorAdvancedBlendSupportAll = programObject->advancedBlendSupportAll;
    const auto priorDefaultBlockActiveExtent =
        programObject->defaultBlockActiveExtent;
    const auto priorResourceUniforms = programObject->resourceUniforms;
    const auto priorResourceUniformBlocks = programObject->resourceUniformBlocks;
    const auto priorResourceInputs = programObject->resourceInputs;
    const auto priorResourceOutputs = programObject->resourceOutputs;
    const auto priorResourceStorageBlocks = programObject->resourceStorageBlocks;
    const auto priorResourceAtomicCounterBuffers =
        programObject->resourceAtomicCounterBuffers;
    const auto priorResourceBufferVariables = programObject->resourceBufferVariables;
    const auto priorResourceTransformFeedbackVaryings =
        programObject->resourceTransformFeedbackVaryings;
    const auto priorResourceTransformFeedbackBuffers =
        programObject->resourceTransformFeedbackBuffers;
    const auto priorSsboBindingRemap = programObject->ssboBindingRemap;
    const auto priorSamplerExplicitBindings = programObject->samplerExplicitBindings;
    const auto priorImageExplicitBindings = programObject->imageExplicitBindings;
    const bool priorHasTranslatedPipeline =
        programObject->hasTranslatedPipeline;
    const auto priorVertexMSL = programObject->vertexMSL;
    const auto priorFragmentMSL = programObject->fragmentMSL;
    const auto priorPlacedVertexOutputLocations =
        programObject->placedVertexOutputLocations;
    const auto priorPlacedFragmentInputLocations =
        programObject->placedFragmentInputLocations;
    const bool priorVertexMslUsesArgumentBuffer =
        programObject->vertexMslUsesArgumentBuffer;
    const bool priorFragmentMslUsesArgumentBuffer =
        programObject->fragmentMslUsesArgumentBuffer;
    const bool priorVertexMslWritesRenderTargetArrayIndex =
        programObject->vertexMslWritesRenderTargetArrayIndex;
    const bool priorVertexMslWritesViewportArrayIndex =
        programObject->vertexMslWritesViewportArrayIndex;
    const bool priorVertexMslHasClipControlYSignParameter =
        programObject->vertexMslHasClipControlYSignParameter;
    const bool priorFragmentMslUsesFragCoordParams =
        programObject->fragmentMslUsesFragCoordParams;
    const auto priorVertexReflection = programObject->vertexReflection;
    const auto priorFragmentReflection = programObject->fragmentReflection;
    const auto priorVertexSourceHash = programObject->vertexSourceHash;
    const auto priorFragmentSourceHash = programObject->fragmentSourceHash;
    const auto priorCompatVertexOnlyRasterReplaySpirv =
        programObject->compatVertexOnlyRasterReplaySpirv;
    struct ArbGeometryShader4ExecutableSnapshot {
        ShaderReflection geometryReflection;
        bool geometryEmulated;
        bool usesArbGeometryShader4LinkView;
        bool geometryEmulatedTransformFeedbackOnly;
        std::string geometryEmulationDiagnostic;
        std::vector<std::uint32_t> geometrySpirv;
        std::vector<std::uint32_t> vertexSpirv;
        std::string vertexSpirvEntryPoint;
        std::unordered_map<std::uint32_t, std::uint32_t>
            vertexSpirvSpecializationConstants;
        bool gsPresent;
        GLenum gsInputTopology;
        GLenum gsOutputTopology;
        std::uint32_t gsMaxVertices;
        std::uint32_t gsInvocations;
        bool needsCullDistancePrepass;
        std::string gsPassThroughVertexMSL;
        bool gsPassThroughVertexMslUsesArgumentBuffer;
        bool gsPassThroughVertexMSLLayered;
        bool gsPassThroughVertexMSLViewportArray;
        bool gsPassThroughVertexMSLClipControlYSign;
        ShaderReflection gsPassThroughReflection;
        std::string gsPassThroughFragmentMSL;
        bool gsPassThroughFragmentMslUsesArgumentBuffer;
        bool gsPassThroughFragmentMSLActive;
        std::uint32_t gsPassThroughFragmentMSLPrimIdLoc;
        std::string geometryShaderAsMeshMSL;
        std::string metalGSVsComputeMSL;
        bool metalGSVsComputeNeedsDescriptor;
        GLProgramObject::MetalGSTier metalGSTier;

        explicit ArbGeometryShader4ExecutableSnapshot(
            const GLProgramObject& object)
            : geometryReflection(object.geometryReflection),
              geometryEmulated(object.geometryEmulated),
              usesArbGeometryShader4LinkView(
                  object.usesArbGeometryShader4LinkView),
              geometryEmulatedTransformFeedbackOnly(
                  object.geometryEmulatedTransformFeedbackOnly),
              geometryEmulationDiagnostic(
                  object.geometryEmulationDiagnostic),
              geometrySpirv(object.geometrySpirv),
              vertexSpirv(object.vertexSpirv),
              vertexSpirvEntryPoint(object.vertexSpirvEntryPoint),
              vertexSpirvSpecializationConstants(
                  object.vertexSpirvSpecializationConstants),
              gsPresent(object.gsPresent),
              gsInputTopology(object.gsInputTopology),
              gsOutputTopology(object.gsOutputTopology),
              gsMaxVertices(object.gsMaxVertices),
              gsInvocations(object.gsInvocations),
              needsCullDistancePrepass(object.needsCullDistancePrepass),
              gsPassThroughVertexMSL(object.gsPassThroughVertexMSL),
              gsPassThroughVertexMslUsesArgumentBuffer(
                  object.gsPassThroughVertexMslUsesArgumentBuffer),
              gsPassThroughVertexMSLLayered(
                  object.gsPassThroughVertexMSLLayered),
              gsPassThroughVertexMSLViewportArray(
                  object.gsPassThroughVertexMSLViewportArray),
              gsPassThroughVertexMSLClipControlYSign(
                  object.gsPassThroughVertexMSLClipControlYSign),
              gsPassThroughReflection(object.gsPassThroughReflection),
              gsPassThroughFragmentMSL(object.gsPassThroughFragmentMSL),
              gsPassThroughFragmentMslUsesArgumentBuffer(
                  object.gsPassThroughFragmentMslUsesArgumentBuffer),
              gsPassThroughFragmentMSLActive(
                  object.gsPassThroughFragmentMSLActive),
              gsPassThroughFragmentMSLPrimIdLoc(
                  object.gsPassThroughFragmentMSLPrimIdLoc),
              geometryShaderAsMeshMSL(object.geometryShaderAsMeshMSL),
              metalGSVsComputeMSL(object.metalGSVsComputeMSL),
              metalGSVsComputeNeedsDescriptor(
                  object.metalGSVsComputeNeedsDescriptor),
              metalGSTier(object.metalGSTier) {}

        void restore(GLProgramObject& object) const {
            object.geometryReflection = geometryReflection;
            object.geometryEmulated = geometryEmulated;
            object.usesArbGeometryShader4LinkView =
                usesArbGeometryShader4LinkView;
            object.geometryEmulatedTransformFeedbackOnly =
                geometryEmulatedTransformFeedbackOnly;
            object.geometryEmulationDiagnostic = geometryEmulationDiagnostic;
            object.geometrySpirv = geometrySpirv;
            object.vertexSpirv = vertexSpirv;
            object.vertexSpirvEntryPoint = vertexSpirvEntryPoint;
            object.vertexSpirvSpecializationConstants =
                vertexSpirvSpecializationConstants;
            object.gsPresent = gsPresent;
            object.gsInputTopology = gsInputTopology;
            object.gsOutputTopology = gsOutputTopology;
            object.gsMaxVertices = gsMaxVertices;
            object.gsInvocations = gsInvocations;
            object.needsCullDistancePrepass = needsCullDistancePrepass;
            object.gsPassThroughVertexMSL = gsPassThroughVertexMSL;
            object.gsPassThroughVertexMslUsesArgumentBuffer =
                gsPassThroughVertexMslUsesArgumentBuffer;
            object.gsPassThroughVertexMSLLayered =
                gsPassThroughVertexMSLLayered;
            object.gsPassThroughVertexMSLViewportArray =
                gsPassThroughVertexMSLViewportArray;
            object.gsPassThroughVertexMSLClipControlYSign =
                gsPassThroughVertexMSLClipControlYSign;
            object.gsPassThroughReflection = gsPassThroughReflection;
            object.gsPassThroughFragmentMSL = gsPassThroughFragmentMSL;
            object.gsPassThroughFragmentMslUsesArgumentBuffer =
                gsPassThroughFragmentMslUsesArgumentBuffer;
            object.gsPassThroughFragmentMSLActive =
                gsPassThroughFragmentMSLActive;
            object.gsPassThroughFragmentMSLPrimIdLoc =
                gsPassThroughFragmentMSLPrimIdLoc;
            object.geometryShaderAsMeshMSL = geometryShaderAsMeshMSL;
            object.metalGSVsComputeMSL = metalGSVsComputeMSL;
            object.metalGSVsComputeNeedsDescriptor =
                metalGSVsComputeNeedsDescriptor;
            object.metalGSTier = metalGSTier;
        }
    };
    std::unique_ptr<ArbGeometryShader4ExecutableSnapshot>
        priorArbGeometryShader4Executable;
    if (attemptUsesArbGeometryShader4LinkView && hadPriorExecutable) {
        priorArbGeometryShader4Executable =
            std::make_unique<ArbGeometryShader4ExecutableSnapshot>(
                *programObject);
    }
    const GLsizei priorOvrMultiviewNumViews =
        programObject->ovrMultiviewNumViews;
    bool priorExecutableRestored = false;
    auto restorePriorExecutableForFailedRelink = [&]() {
        if (!hadPriorExecutable ||
            (attemptUsesArbGeometryShader4LinkView &&
             priorExecutableRestored)) {
            return;
        }
        if (attemptUsesArbGeometryShader4LinkView) {
            priorExecutableRestored = true;
        }
        programObject->uniforms = priorUniforms;
        programObject->attributes = priorAttributes;
        programObject->uniformValues = priorUniformValues;
        programObject->pipelineEmulationStageUniforms =
            priorPipelineEmulationStageUniforms;
        programObject->pipelineEmulationStageUniformValues =
            priorPipelineEmulationStageUniformValues;
        programObject->pipelineEmulationStageUniformsValid =
            priorPipelineEmulationStageUniformsValid;
        programObject->synthesizedMatrixSlots = priorSynthesizedMatrixSlots;
        programObject->pipelineEmulationFragmentVertexProgramTwoSideSlot =
            priorPipelineEmulationFragmentVertexProgramTwoSideSlot;
        programObject->linkedStageBits = priorLinkedStageBits;
        programObject->synthesizedStageBits = priorSynthesizedStageBits;
        programObject->advancedBlendSupportMask = priorAdvancedBlendSupportMask;
        programObject->advancedBlendSupportAll = priorAdvancedBlendSupportAll;
        programObject->defaultBlockActiveExtent =
            priorDefaultBlockActiveExtent;
        programObject->resourceUniforms = priorResourceUniforms;
        programObject->resourceUniformBlocks = priorResourceUniformBlocks;
        programObject->resourceInputs = priorResourceInputs;
        programObject->resourceOutputs = priorResourceOutputs;
        programObject->resourceStorageBlocks = priorResourceStorageBlocks;
        programObject->resourceAtomicCounterBuffers =
            priorResourceAtomicCounterBuffers;
        programObject->resourceBufferVariables = priorResourceBufferVariables;
        programObject->resourceTransformFeedbackVaryings =
            priorResourceTransformFeedbackVaryings;
        programObject->resourceTransformFeedbackBuffers =
            priorResourceTransformFeedbackBuffers;
        programObject->ssboBindingRemap = priorSsboBindingRemap;
        programObject->samplerExplicitBindings = priorSamplerExplicitBindings;
        programObject->imageExplicitBindings = priorImageExplicitBindings;
        programObject->hasTranslatedPipeline = priorHasTranslatedPipeline;
        programObject->vertexMSL = priorVertexMSL;
        programObject->fragmentMSL = priorFragmentMSL;
        programObject->placedVertexOutputLocations =
            priorPlacedVertexOutputLocations;
        programObject->placedFragmentInputLocations =
            priorPlacedFragmentInputLocations;
        programObject->vertexMslUsesArgumentBuffer =
            priorVertexMslUsesArgumentBuffer;
        programObject->fragmentMslUsesArgumentBuffer =
            priorFragmentMslUsesArgumentBuffer;
        programObject->vertexMslWritesRenderTargetArrayIndex =
            priorVertexMslWritesRenderTargetArrayIndex;
        programObject->vertexMslWritesViewportArrayIndex =
            priorVertexMslWritesViewportArrayIndex;
        programObject->vertexMslHasClipControlYSignParameter =
            priorVertexMslHasClipControlYSignParameter;
        programObject->fragmentMslUsesFragCoordParams =
            priorFragmentMslUsesFragCoordParams;
        programObject->vertexReflection = priorVertexReflection;
        programObject->fragmentReflection = priorFragmentReflection;
        programObject->vertexSourceHash = priorVertexSourceHash;
        programObject->fragmentSourceHash = priorFragmentSourceHash;
        programObject->compatVertexOnlyRasterReplaySpirv =
            priorCompatVertexOnlyRasterReplaySpirv;
        if (priorArbGeometryShader4Executable != nullptr) {
            priorArbGeometryShader4Executable->restore(*programObject);
        }
        programObject->ovrMultiviewNumViews =
            priorOvrMultiviewNumViews;
        programObject->uniformLayoutComputed = false;
        programObject->invalidateUniformBufferCache();
        programObject->invalidateSamplerBindingRecipeCache();
        phase2PlanInvalidateProgramStructuralFingerprint(*programObject);
        if (impl_->frameGraph != nullptr) {
            impl_->frameGraph->invalidateMslHashMemoForStringObject(
                &programObject->vertexMSL);
            impl_->frameGraph->invalidateMslHashMemoForStringObject(
                &programObject->fragmentMSL);
            if (attemptUsesArbGeometryShader4LinkView) {
                impl_->frameGraph->invalidateMslHashMemoForStringObject(
                    &programObject->gsPassThroughVertexMSL);
                impl_->frameGraph->invalidateMslHashMemoForStringObject(
                    &programObject->gsPassThroughFragmentMSL);
            }
        }
        programObject->linked = attemptUsesArbGeometryShader4LinkView;
        // The executable restored above keeps drawing for the program in
        // use (GL 4.6 core section 7.3) while the link status reads FALSE.
        // This path restores the vertex and fragment stages' executable;
        // one with other stages is not restored here and is not kept.
        programObject->executableKeptAfterFailedLink =
            !attemptUsesArbGeometryShader4LinkView &&
            priorHasTranslatedPipeline &&
            (priorLinkedStageBits &
             ~static_cast<GLbitfield>(GL_VERTEX_SHADER_BIT |
                                      GL_FRAGMENT_SHADER_BIT)) == 0;
    };
    auto failedRelinkDeleter = [&](GLProgramObject*) {
        restorePriorExecutableForFailedRelink();
    };
    std::unique_ptr<GLProgramObject, decltype(failedRelinkDeleter)>
        failedRelinkGuard(
            attemptUsesArbGeometryShader4LinkView ? programObject : nullptr,
            failedRelinkDeleter);
    // GL 4.6 core section 7.3: a program whose link failed has not been
    // linked successfully, and UseProgram, UseProgramStages and the
    // commands that need such a program refuse it. The link marks the
    // program as owning an executable before steps that can still
    // refuse it, and not every refusal after the mark takes it back: a
    // return that did not record a successful link takes it back here.
    // A failed re-link of a program that uses the ARB_geometry_shader4
    // link view keeps its previous executable; that is the guard above,
    // which runs after this one.
    const bool keepsArbGeometryShader4Executable =
        attemptUsesArbGeometryShader4LinkView && hadPriorExecutable;
    auto clearRefusedLinkMark = [&](GLProgramObject* object) {
        if (!object->lastLinkSucceeded && !keepsArbGeometryShader4Executable) {
            static const bool traceLinkRefusal =
                std::getenv("APPGL_TRACE_LINK_REFUSAL") != nullptr;
            if (traceLinkRefusal && object->linked) {
                std::fprintf(stderr,
                    "[APPGL_LINK_REFUSAL] program=%u mark taken back\n", program);
            }
            object->linked = false;
        }
    };
    std::unique_ptr<GLProgramObject, decltype(clearRefusedLinkMark)>
        refusedLinkGuard(programObject, clearRefusedLinkMark);

    programObject->uniforms.clear();
    programObject->attributes.clear();
    programObject->uniformValues.clear();
    programObject->vertexUniformLayout.clear();
    programObject->fragmentUniformLayout.clear();
    programObject->computeUniformLayout.clear();
    programObject->tessControlUniformLayout.clear();
    programObject->tessVertexAsComputeUniformLayout.clear();
    programObject->tessEvalAsComputeUniformLayout.clear();
    programObject->vsTfAsComputeUniformLayout.clear();
    programObject->uniformLayoutComputed = false;
    programObject->invalidateUniformBufferCache();
    programObject->invalidateSamplerBindingRecipeCache();
    for (std::size_t stage = 0; stage < programObject->pipelineEmulationStageUniforms.size(); ++stage) {
        programObject->pipelineEmulationStageUniforms[stage].clear();
        programObject->pipelineEmulationStageUniformValues[stage].clear();
        programObject->pipelineEmulationStageUniformsValid[stage] = false;
    }
    programObject->pipelineEmulationFragmentVertexProgramTwoSideSlot = -1;
    programObject->linkLog.clear();
    programObject->lastLinkSucceeded = false;
    programObject->linked = false;
    programObject->executableKeptAfterFailedLink = false;
    programObject->usesArbGeometryShader4LinkView = false;
    programObject->linkedStageBits = 0;
    programObject->synthesizedStageBits = 0;
    programObject->vertexClipDistanceSynthesized = false;
    programObject->ovrMultiviewNumViews = 0;
    programObject->advancedBlendSupportMask = 0;
    programObject->advancedBlendSupportAll = false;
    phase2PlanInvalidateProgramStructuralFingerprint(*programObject);

    // RC-D09: Clear resource tables from any previous link so stale
    // introspection data never survives a failed re-link.
    programObject->resourceUniforms.clear();
    programObject->defaultBlockActiveExtent.clear();
    programObject->resourceUniformBlocks.clear();
    programObject->resourceInputs.clear();
    programObject->resourceOutputs.clear();
    programObject->resourceStorageBlocks.clear();
    programObject->resourceAtomicCounterBuffers.clear();
    programObject->resourceBufferVariables.clear();
    programObject->resourceTransformFeedbackVaryings.clear();
    programObject->resourceTransformFeedbackBuffers.clear();
    programObject->ssboBindingRemap.clear();
    programObject->samplerExplicitBindings.clear();
    programObject->imageExplicitBindings.clear();

    // Small helper used in several diagnostic-recording sites below.
    const std::string programTag = "program-" + std::to_string(program);
    auto quickHash = [](const std::string& s) -> std::string {
        std::size_t h = std::hash<std::string>{}(s);
        char buf[18];
        std::snprintf(buf, sizeof(buf), "%016zx", h);
        return buf;
    };
    auto parseOVRMultiviewNumViews = [](const std::string& source) -> GLsizei {
        if (source.find("GL_OVR_multiview") == std::string::npos) {
            return 0;
        }
        const std::string clean = stripGlslCommentsForAppglValidation(source);
        const auto defines = parseGlslIntegerDefines(clean);
        std::size_t layout = 0;
        while ((layout = clean.find("layout", layout)) != std::string::npos) {
            if (!tokenAt(clean, layout, "layout")) {
                layout += 6;
                continue;
            }
            std::size_t open = layout + 6;
            skipGlslWs(clean, open);
            if (open >= clean.size() || clean[open] != '(') {
                layout += 6;
                continue;
            }
            const std::size_t close =
                findMatchingDelimiter(clean, open, '(', ')');
            if (close == std::string::npos) {
                return 0;
            }
            const std::string layoutPrefix =
                clean.substr(layout, close + 1 - layout);
            int parsed = 0;
            if (parseLayoutIntegerQualifier(
                    layoutPrefix, "num_views", defines, parsed)) {
                if (parsed <= 0) {
                    return 0;
                }
                if (parsed > std::numeric_limits<GLsizei>::max()) {
                    return std::numeric_limits<GLsizei>::max();
                }
                return static_cast<GLsizei>(parsed);
            }
            layout = close + 1;
        }
        return 0;
    };

    // Every link resets the translated executable before it translates the
    // attached stages (below); the link of a program with no shader objects
    // resets it too.
    auto resetTranslatedExecutable = [&]() {
        programObject->hasTranslatedPipeline = false;
        programObject->vertexMSL.clear();
        programObject->fragmentMSL.clear();
        programObject->vertexMslUsesArgumentBuffer = false;
        programObject->fragmentMslUsesArgumentBuffer = false;
        programObject->vertexMslWritesRenderTargetArrayIndex = false;
        programObject->vertexMslWritesViewportArrayIndex = false;
        programObject->vertexMslHasClipControlYSignParameter = false;
        programObject->fragmentMslUsesFragCoordParams = false;
        programObject->tessControlMSL.clear();
        programObject->tessEvalMSL.clear();
        programObject->tessVertexAsComputeMSL.clear();
        programObject->tessEvalAsComputeMSL.clear();
        programObject->computeMSL.clear();
        programObject->computeReflection = ShaderReflection{};
        // Zero default so glGetProgramiv(GL_COMPUTE_WORK_GROUP_SIZE) returns
        // (0,0,0) for non-compute programs (matches native drivers).
        // Overwritten by the Compute kind branch below with the shader's
        // local_size_{x,y,z} execution mode.
        programObject->computeLocalSizeX = 0;
        programObject->computeLocalSizeY = 0;
        programObject->computeLocalSizeZ = 0;
        programObject->computeLocalSizeVariable = false;
        programObject->computeDerivativeGroup = 0;
        impl_->releaseProgramMetalResources(*programObject);
        programObject->metalPipelineState = nullptr;
        // Release the retained MTLComputePipelineState on relink.
        releaseRetainedMetalObject(programObject->metalComputePipelineState);
        programObject->metalComputePipelineState = nullptr;
        // Step 7-3 compute follow-up: release the retained MTLFunction.
        releaseRetainedMetalObject(programObject->metalComputeFunction);
        programObject->metalComputeFunction = nullptr;
        // Metal tess Phase 1: release the retained TCS-as-compute PSO built
        // by probeTessellationPipeline on the previous link.
        releaseRetainedMetalObject(programObject->metalTessControlPipelineState);
        programObject->metalTessControlPipelineState = nullptr;
        // Metal tess Phase 3: release the retained VS-as-compute PSO built
        // by probeTessellationPipeline (when the VS has outputs).
        releaseRetainedMetalObject(programObject->metalTessVertexPipelineState);
        programObject->metalTessVertexPipelineState = nullptr;
        // T4I [metal-tess-TF]: release per-VAO cached VS-compute PSOs.
        for (auto& entry : programObject->metalTessVertexPSOCache) {
            releaseRetainedMetalObject(entry.second);
        }
        programObject->metalTessVertexPSOCache.clear();
        programObject->metalTessVertexNeedsDescriptor = false;
        programObject->tessEvalFragmentNumbersDisagree = false;
        programObject->tessControlEvalRecordsDisagree = false;
        programObject->tessControlEvalVertexStridesDisagree = false;
        programObject->tessControlEvalPatchStridesDisagree = false;
        programObject->tessVertexControlRecordsDisagree = false;
        programObject->tessVertexControlStridesDisagree = false;
        // Phase 3B [metal-tess-TF] groundwork: release the retained TES-as-
        // compute PSO (populated once the SPIRV-Cross fork patch lands).
        releaseRetainedMetalObject(programObject->metalTessEvalComputePipelineState);
        programObject->metalTessEvalComputePipelineState = nullptr;
        // Sprint 15 Q3-Option-B Phase 1 [metal-tf-vs]: release the
        // retained VS-as-compute PSO + clear the MSL/reflection/cache so a
        // relink under different env settings re-evaluates the gate
        // cleanly. Mirrors the metal-tess-TF VS-compute reset above.
        programObject->vsTfAsComputeMSL.clear();
        programObject->vsTfAsComputeReflection = ShaderReflection{};
        releaseRetainedMetalObject(programObject->metalVsTfComputePipelineState);
        programObject->metalVsTfComputePipelineState = nullptr;
        for (auto& entry : programObject->metalVsTfComputePSOCache) {
            releaseRetainedMetalObject(entry.second);
        }
        programObject->metalVsTfComputePSOCache.clear();
        programObject->metalVsTfNeedsDescriptor = false;
        programObject->metalVsTfTier = GLProgramObject::MetalVsTfTier::None;
        // Sprint 15 Q3-Option-B Phase 2 [metal-tf-vs]: clear the reflected
        // output struct layout + pre-resolved TF varying sources so the
        // relink-time gate produces a fresh layout (TF varying names may
        // have changed via glTransformFeedbackVaryings between links).
        programObject->vsTfOutputLayout = appgl::StageOutputLayout{};
        programObject->vsTfResolvedSources.clear();
        // Step 7-4: release cached graphics-stage MTLFunctions on relink.
        releaseRetainedMetalObject(programObject->metalVertexFunction);
        programObject->metalVertexFunction = nullptr;
        releaseRetainedMetalObject(programObject->metalFragmentFunction);
        programObject->metalFragmentFunction = nullptr;
        // Phase 8X Group 4d follow-up¹⁴ — release every cached pipeline
        // on relink so the map doesn't hold stale id<MTLRenderPipelineState>
        // pointers derived from the old MSL. The scalar `metalPipelineState`
        // slot above is cleared by assignment (not CFRelease'd) to match
        // the pre-follow-up¹⁴ leak-on-relink behavior; the map needs
        // explicit CFRelease because we retained each entry on insert.
        for (auto& entry : programObject->metalPipelineStateCache) {
            if (entry.second != nullptr) {
                CFRelease(entry.second);
            }
        }
        programObject->metalPipelineStateCache.clear();
        programObject->metalPipelineStateCacheLastUse.clear();
        programObject->metalPipelineStateCacheHighWater = 0;
        programObject->metalPipelineStateCacheHits = 0;
        programObject->metalPipelineStateCacheMisses = 0;
        programObject->metalPipelineStateCacheEvictions = 0;
        programObject->metalPipelineStateCacheGlobalEvictions = 0;
        programObject->metalPipelineColorFormat = 0;
        // CPU GS emulation (docs/geometry-shader-emulation.md) — release
        // the parallel pipeline-state cache so relink rebuilds the
        // synthesised pass-through VS from the new GS SPIR-V instead of
        // serving stale pipelines. geometryEmulated / gsInputTopology /
        // etc. are recomputed by detectGeometryEmulatable a few lines
        // later when the VGF branch runs.
        for (auto& entry : programObject->gsPassThroughPipelineStateCache) {
            if (entry.second != nullptr) {
                CFRelease(entry.second);
            }
        }
        programObject->gsPassThroughPipelineStateCache.clear();
        programObject->gsPassThroughPipelineStateCacheLastUse.clear();
        programObject->gsPassThroughPipelineStateCacheHighWater = 0;
        programObject->gsPassThroughPipelineStateCacheHits = 0;
        programObject->gsPassThroughPipelineStateCacheMisses = 0;
        programObject->gsPassThroughPipelineStateCacheEvictions = 0;
        programObject->gsPassThroughPipelineStateCacheGlobalEvictions = 0;
        programObject->gsPassThroughPipelineState = nullptr;
        programObject->gsPassThroughPipelineColorFormat = 0;
        releaseRetainedMetalObject(programObject->gsPassThroughVertexFunction);
        programObject->gsPassThroughVertexFunction = nullptr;
        releaseRetainedMetalObject(programObject->gsPassThroughFragmentFunction);
        programObject->gsPassThroughFragmentFunction = nullptr;
        programObject->gsPassThroughVertexMSL.clear();
        programObject->gsPassThroughFragmentMSL.clear();
        programObject->gsPassThroughVertexMslUsesArgumentBuffer = false;
        programObject->gsPassThroughFragmentMslUsesArgumentBuffer = false;
        programObject->gsPassThroughFragmentMSLActive = false;
        programObject->gsPassThroughFragmentMSLPrimIdLoc = 0;
        programObject->gsPassThroughReflection = ShaderReflection{};
        programObject->geometryShaderAsMeshMSL.clear();
        programObject->metalGSVsComputeMSL.clear();
        releaseRetainedMetalObject(programObject->metalGSVsComputePipelineState);
        programObject->metalGSVsComputePipelineState = nullptr;
        for (auto& entry : programObject->metalGSVsComputePSOCache) {
            releaseRetainedMetalObject(entry.second);
        }
        programObject->metalGSVsComputePSOCache.clear();
        programObject->metalGSVsComputeNeedsDescriptor = false;
        releaseRetainedMetalObject(programObject->metalGSMeshPipelineState);
        programObject->metalGSMeshPipelineState = nullptr;
        releaseRetainedMetalObject(programObject->metalGSMeshFunction);
        programObject->metalGSMeshFunction = nullptr;
        releaseRetainedMetalObject(programObject->metalGSFragmentFunction);
        programObject->metalGSFragmentFunction = nullptr;
        releaseMeshPipelineMetalObjects(programObject->meshPipeline);
        programObject->meshPipeline = GLProgramObject::MeshPipelineExecutable{};
        programObject->geometryEmulated = false;
        programObject->geometryEmulatedTransformFeedbackOnly = false;
        programObject->geometrySpirv.clear();
        programObject->vertexSpirv.clear();
        programObject->vertexSpirvEntryPoint.clear();
        programObject->vertexSpirvSpecializationConstants.clear();
        programObject->compatVertexOnlyRasterReplaySpirv.clear();
        programObject->gsPresent = false;
        programObject->gsInputTopology = 0;
        programObject->gsOutputTopology = 0;
        programObject->gsMaxVertices = 0;
        programObject->gsInvocations = 1;
        // Sprint 17 Day 7+ Bank-Group-H Path B Component A1 — reset
        // `needsCullDistancePrepass` at relink. Recomputed below post
        // VS-stage SPIR-V availability + GS/tess-presence detection.
        programObject->needsCullDistancePrepass = false;
        // Recomputed below for a program of a vertex and a fragment stage.
        programObject->vertexStageCostEstimate = 0;
        programObject->vertexStageOnCpu = false;
    };

    // GL 4.6 core section 7.3 names "No shader objects are attached to
    // program" among the reasons linking fails; the compatibility profile's
    // section 7.3 does not. There an empty program links to an executable
    // with no programmable stage, and drawing with it current uses
    // fixed-function vertex and fragment processing (compatibility chapters
    // 11 and 15). It does not link when transform feedback varyings were
    // specified: it has no vertex, tessellation or geometry shader whose
    // outputs could be recorded (compatibility section 11.1.2.1).
    if (programObject->attachedShaders.empty()) {
        const std::vector<std::string>& requestedFeedbackVaryings =
            programObject->tfLayoutFromShader
                ? programObject->tfApiVaryingNames
                : programObject->transformFeedbackVaryingNames;
        if (!appglCompatProfileEnabled() || !requestedFeedbackVaryings.empty()) {
            programObject->linkLog = appglCompatProfileEnabled()
                ? "transform feedback varyings were specified for a program "
                  "with no vertex, tessellation or geometry shader"
                : "no shaders attached";
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
        resetTranslatedExecutable();
        // Nothing of a previous executable stays visible or runs: the stages'
        // reflection and tessellation state, the fixed-function uniform
        // slots, the placed interface locations and the subroutine tables go
        // with it.
        programObject->vertexReflection = ShaderReflection{};
        programObject->fragmentReflection = ShaderReflection{};
        programObject->geometryReflection = ShaderReflection{};
        programObject->tessControlReflection = ShaderReflection{};
        programObject->tessVertexAsComputeReflection = ShaderReflection{};
        programObject->tessEvalAsComputeReflection = ShaderReflection{};
        programObject->tessControlSpirv.clear();
        programObject->tessEvalSpirv.clear();
        programObject->hasTessellation = false;
        programObject->tessellationEmulated = false;
        programObject->tessellationInterpreted = false;
        programObject->tessControlInterpreted = false;
        programObject->tessControlSynthesized = false;
        programObject->metalTessTier = GLProgramObject::MetalTessTier::None;
        programObject->metalGSTier = GLProgramObject::MetalGSTier::None;
        programObject->synthesizedMatrixSlots = GLSynthesizedMatrixSlots{};
        programObject->placedVertexOutputLocations.clear();
        programObject->placedFragmentInputLocations.clear();
        for (int s = 0; s < GLProgramObject::kSubroutineStageCount; ++s) {
            programObject->resourceSubroutines[s].clear();
            programObject->resourceSubroutineUniforms[s].clear();
            programObject->currentSubroutineSelections[s].clear();
        }
        programObject->subroutineDispatchUniformLocations.clear();
        programObject->subroutineSelectionsDirty = false;
        if (programObject->tfLayoutFromShader) {
            programObject->transformFeedbackVaryingNames =
                programObject->tfApiVaryingNames;
            programObject->transformFeedbackBufferMode =
                programObject->tfApiBufferMode;
            programObject->tfLayoutFromShader = false;
        }
        programObject->tfShaderCaptures.clear();
        programObject->linked = true;
        programObject->linkLog = "ok";
        programObject->separableLinked = programObject->separable;
        ++programObject->executableGeneration;
        if (programObject->executableGeneration == 0) {
            programObject->executableGeneration = 1;
        }
        if (impl_->frameGraph != nullptr) {
            impl_->frameGraph->invalidateMslHashMemoForStringObject(
                &programObject->vertexMSL);
            impl_->frameGraph->invalidateMslHashMemoForStringObject(
                &programObject->fragmentMSL);
            impl_->frameGraph->invalidateMslHashMemoForStringObject(
                &programObject->gsPassThroughVertexMSL);
            impl_->frameGraph->invalidateMslHashMemoForStringObject(
                &programObject->gsPassThroughFragmentMSL);
        }
        programObject->lastLinkSucceeded = true;
        failedRelinkGuard.release();
        return true;
    }

    // Classify the attached stages. Pointers stay null when a stage isn't
    // present. Everything downstream dispatches on which pointers are set
    // rather than re-scanning the attached list.
    GLShaderObject* vertexShader = nullptr;
    GLShaderObject* fragmentShader = nullptr;
    GLShaderObject* computeShader = nullptr;
    GLShaderObject* geometryShader = nullptr;
    GLShaderObject* tessControlShader = nullptr;
    GLShaderObject* tessEvalShader = nullptr;
    GLShaderObject* taskStageShader = nullptr;
    GLShaderObject* meshStageShader = nullptr;
    std::vector<GLShaderObject*> taskShaderObjects;
    std::vector<GLShaderObject*> meshShaderObjects;
    int shaderCount = 0;
    int computeShaderCount = 0;
    std::vector<GLShaderObject*> attachedShaderObjects;
    std::vector<GLShaderObject*> vertexShaderObjects;
    std::vector<GLShaderObject*> fragmentShaderObjects;
    std::vector<GLShaderObject*> geometryShaderObjects;
    std::vector<GLShaderObject*> tessControlShaderObjects;
    std::vector<GLShaderObject*> tessEvalShaderObjects;
    std::vector<GLShaderObject*> computeShaderObjects;
    GLShaderObject geometryShader4LinkObject;
    GLShaderObject geometryShader4VertexLinkObject;
    GLShaderObject compatColorFinalProducerLinkObject;
    GLShaderObject compatColorFragmentLinkObject;
    // The passthrough TCS synthesized for a TES-only program. `tessControlShader`
    // points at it for the rest of the link (uniform-block merges, resource
    // tables), so it must outlive the ProgramKind switch that fills it.
    GLShaderObject synthTcsShader;
    // The fixed-function colour fragment stage synthesized for a compatibility
    // program that has none; `fragmentShader` points at it for the rest of
    // the link.
    GLShaderObject synthFixedFunctionFragment;
    // The fixed-function vertex stage synthesized for a geometry shader that
    // reads built-in inputs only in a program without a vertex shader;
    // `vertexShader` points at it for the rest of the link.
    GLShaderObject synthFixedFunctionVertex;
    GeometryShader4LinkPlan geometryShader4LinkPlan;
    GeometryShader4LegacyInputUsage geometryShader4LegacyInputs;
    bool hasGeometryShader4LinkView = false;
    bool synthesizesVertexProgramTwoSideUniform = false;

    for (GLuint shaderId : programObject->attachedShaders) {
        GLShaderObject* shaderObject = impl_->objects->shaders().get(shaderId);
        // Under deferred-erase semantics (see GLObjectStore.h::GLShaderObject)
        // a nullptr lookup here is essentially unreachable from real engine
        // code — glAttachShader rejects unknown IDs upfront, the attachment
        // count keeps the shader resident across glDeleteShader, and a
        // detach pulls the ID out of attachedShaders before the maybe-erase
        // pass. The check is left for defence in depth. The remaining real
        // failure mode is `!shaderObject->compiled`, which now reliably
        // carries the real glslang `compileLog` text through to the
        // diagnostic ring (the upstream `compileShader` call also pushes a
        // `stage: "compile"` record with the same log, but the link-time
        // record makes the failure visible at the program level too).
        if (shaderObject == nullptr || !shaderObject->compiled) {
            programObject->linkLog = "attached shader is not compiled";
            const std::string log = shaderObject
                ? shaderObject->compileLog
                : programObject->linkLog;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", log, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
        attachedShaderObjects.push_back(shaderObject);
        ++shaderCount;
        switch (shaderObject->stage) {
            case GL_VERTEX_SHADER:
                vertexShader = shaderObject;
                vertexShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_VERTEX_SHADER_BIT;
                break;
            case GL_FRAGMENT_SHADER:
                fragmentShader = shaderObject;
                fragmentShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_FRAGMENT_SHADER_BIT;
                programObject->advancedBlendSupportMask |=
                    shaderObject->advancedBlendSupportMask;
                programObject->advancedBlendSupportAll =
                    programObject->advancedBlendSupportAll ||
                    shaderObject->advancedBlendSupportAll;
                break;
            case GL_COMPUTE_SHADER:
                computeShader = shaderObject;
                ++computeShaderCount;
                computeShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_COMPUTE_SHADER_BIT;
                break;
            case GL_GEOMETRY_SHADER:
                geometryShader = shaderObject;
                geometryShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_GEOMETRY_SHADER_BIT;
                break;
            case GL_TESS_CONTROL_SHADER:
                tessControlShader = shaderObject;
                tessControlShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_TESS_CONTROL_SHADER_BIT;
                break;
            case GL_TESS_EVALUATION_SHADER:
                tessEvalShader = shaderObject;
                tessEvalShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_TESS_EVALUATION_SHADER_BIT;
                break;
            case GL_TASK_SHADER_EXT:
                taskStageShader = shaderObject;
                taskShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_TASK_SHADER_BIT_EXT;
                break;
            case GL_MESH_SHADER_EXT:
                meshStageShader = shaderObject;
                meshShaderObjects.push_back(shaderObject);
                programObject->linkedStageBits |= GL_MESH_SHADER_BIT_EXT;
                break;
            default: break;
        }
        appendDeclarationsAsUniforms(programObject->uniforms, shaderObject->declaredUniforms);
        // The vertex colour clamp's stage selector has no GL counterpart.
        for (auto& uniform : programObject->uniforms) {
            if (uniform.name == SynthesizedUniformNames::kClampVertexColor) {
                uniform.implementationInternal = true;
            }
        }
        if (shaderObject->stage == GL_FRAGMENT_SHADER &&
            !shaderObject->isSpirvBinary) {
            const CompatShaderRewriteResult compatUniformRewrite =
                rewriteCompatShader(shaderObject->source,
                                    GL_FRAGMENT_SHADER);
            if (compatUniformRewrite.legacy.usesFragmentColor ||
                compatUniformRewrite.legacy.usesFragmentSecondaryColor) {
                synthesizesVertexProgramTwoSideUniform = true;
                for (auto& uniform : programObject->uniforms) {
                    if (uniform.name ==
                        SynthesizedUniformNames::kVertexProgramTwoSide) {
                        uniform.implementationInternal = true;
                    }
                }
            }
        }

        // GL 4.2 §7.6: harvest `layout(binding = N)` from the original
        // GLSL source across every attached shader. The map is used at
        // draw-time to substitute the declared unit for any sampler/image
        // uniform the application hasn't explicitly glUniform1i'd.
        // Later-stage declarations override earlier ones if names
        // collide — safe in practice because the same opaque name in
        // multiple stages must refer to the same resource by GL's
        // cross-stage interface rules.
        auto stageBindings = parseExplicitOpaqueBindings(shaderObject->source);
        for (auto& [name, parsed] : stageBindings) {
            switch (parsed.kind) {
                case ExplicitOpaqueBindingKind::Sampler:
                    programObject->samplerExplicitBindings[name] = parsed.binding;
                    break;
                case ExplicitOpaqueBindingKind::Image:
                    programObject->imageExplicitBindings[name] = parsed.binding;
                    break;
                case ExplicitOpaqueBindingKind::AtomicCounter:
                    break;
            }
        }
    }

    // GL_EXT_mesh_shader, section 7.3: a program cannot mix task or mesh
    // stages with vertex, tessellation or geometry stages, and a task stage
    // without a mesh stage links only into a separable program, and never
    // beside a fragment stage (the extension's chapter 7: a task stage cannot
    // be combined with a fragment stage when the mesh stage is omitted). A
    // compute stage links only alone (GL 4.6, section 7.3). Task and mesh
    // shaders exist only while the stages are available (createShader).
    //
    // What the link of these programs does not take yet is refused here as
    // well, each with its reason, so that no program links that the
    // mesh-tasks draw path cannot draw: a task or mesh
    // shader loaded from a SPIR-V binary. Every other such program links below
    // (ProgramKind::MeshPipeline).
    if (taskStageShader != nullptr || meshStageShader != nullptr) {
        std::string meshLinkRefusal;
        if (vertexShader != nullptr || tessControlShader != nullptr ||
            tessEvalShader != nullptr || geometryShader != nullptr) {
            meshLinkRefusal =
                "a program cannot combine task or mesh shaders with vertex, "
                "tessellation or geometry shaders";
        } else if (taskStageShader != nullptr && meshStageShader == nullptr &&
                   !programObject->separable) {
            meshLinkRefusal =
                "a task shader needs a mesh shader unless the program is separable";
        } else if (computeShader != nullptr) {
            meshLinkRefusal =
                "a program cannot combine a compute shader with other shader stages";
        } else if (taskStageShader != nullptr && meshStageShader == nullptr &&
                   fragmentShader != nullptr) {
            meshLinkRefusal =
                "a task shader cannot be combined with a fragment shader when "
                "the program has no mesh shader";
        } else {
            for (const GLShaderObject* unit : attachedShaderObjects) {
                if (unit == nullptr) {
                    continue;
                }
                const char* unitStage =
                    unit->stage == GL_TASK_SHADER_EXT ? "task"
                    : unit->stage == GL_MESH_SHADER_EXT ? "mesh" : "fragment";
                if (unit->isSpirvBinary && unit->stage != GL_FRAGMENT_SHADER) {
                    meshLinkRefusal = std::string(unitStage) +
                        " shaders loaded from SPIR-V binaries are not linked yet";
                    break;
                }
            }
        }
        if (!meshLinkRefusal.empty()) {
            programObject->linkLog = std::move(meshLinkRefusal);
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
    }

    // ARB_geometry_shader4 program parameters are link requests. Compile an
    // effective core-view of the geometry stage for this program only; never
    // write request-specific source or SPIR-V back to the attached shader.
    auto prepareGeometryShader4LinkView = [&]() -> bool {
        if (geometryShader == nullptr || geometryShader->isSpirvBinary) {
            return true;
        }

        bool active = false;
        GeometryShader4SourceLayout mergedLayout;
        auto mergeLayout = [&](const GeometryShader4SourceLayout& layout) {
            if (!layout.valid) {
                mergedLayout.valid = false;
                mergedLayout.diagnostic = layout.diagnostic;
                return;
            }
            if (layout.hasInputType) {
                if (mergedLayout.hasInputType &&
                    mergedLayout.inputType != layout.inputType) {
                    mergedLayout.valid = false;
                    mergedLayout.diagnostic =
                        "conflicting geometry shader input layouts";
                } else {
                    mergedLayout.hasInputType = true;
                    mergedLayout.inputType = layout.inputType;
                }
            }
            if (layout.hasOutputType) {
                if (mergedLayout.hasOutputType &&
                    mergedLayout.outputType != layout.outputType) {
                    mergedLayout.valid = false;
                    mergedLayout.diagnostic =
                        "conflicting geometry shader output layouts";
                } else {
                    mergedLayout.hasOutputType = true;
                    mergedLayout.outputType = layout.outputType;
                }
            }
            if (layout.hasVerticesOut) {
                if (mergedLayout.hasVerticesOut &&
                    mergedLayout.verticesOut != layout.verticesOut) {
                    mergedLayout.valid = false;
                    mergedLayout.diagnostic =
                        "conflicting geometry shader max_vertices layouts";
                } else {
                    mergedLayout.hasVerticesOut = true;
                    mergedLayout.verticesOut = layout.verticesOut;
                }
            }
        };
        for (const GLShaderObject* stage : geometryShaderObjects) {
            if (stage == nullptr) continue;
            const GeometryShader4DirectiveState directive =
                scanGeometryShader4Directive(stage->source);
            if (directive.active()) {
                active = true;
                mergeLayout(parseGeometryShader4SourceLayout(stage->source));
            }
        }
        if (!active) {
            return true;
        }
        if (!mergedLayout.valid) {
            programObject->linkLog = mergedLayout.diagnostic;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog,
                "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }

        geometryShader4LinkPlan.active = true;
        geometryShader4LinkPlan.inputType = mergedLayout.hasInputType
            ? mergedLayout.inputType : programObject->arbGeometryShader4.inputType;
        geometryShader4LinkPlan.outputType = mergedLayout.hasOutputType
            ? mergedLayout.outputType : programObject->arbGeometryShader4.outputType;
        geometryShader4LinkPlan.verticesOut = mergedLayout.hasVerticesOut
            ? mergedLayout.verticesOut : programObject->arbGeometryShader4.verticesOut;
        geometryShader4LinkPlan.inputFromSource = mergedLayout.hasInputType;
        geometryShader4LinkPlan.outputFromSource = mergedLayout.hasOutputType;
        geometryShader4LinkPlan.verticesOutFromSource =
            mergedLayout.hasVerticesOut;
        switch (geometryShader4LinkPlan.inputType) {
            case GL_POINTS: geometryShader4LinkPlan.verticesIn = 1; break;
            case GL_LINES: geometryShader4LinkPlan.verticesIn = 2; break;
            case GL_LINES_ADJACENCY:
                geometryShader4LinkPlan.verticesIn = 4;
                break;
            case GL_TRIANGLES: geometryShader4LinkPlan.verticesIn = 3; break;
            case GL_TRIANGLES_ADJACENCY:
                geometryShader4LinkPlan.verticesIn = 6;
                break;
            default: geometryShader4LinkPlan.verticesIn = 0; break;
        }
        if (geometryShader4LinkPlan.verticesIn == 0 ||
            geometryShader4LinkPlan.verticesOut <= 0) {
            programObject->linkLog =
                "ARB geometry shader has zero or invalid effective layout";
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog,
                "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
        GLint maxOutputVertices = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_GEOMETRY_OUTPUT_VERTICES, &maxOutputVertices);
        }
        if (maxOutputVertices > 0 &&
            geometryShader4LinkPlan.verticesOut > maxOutputVertices) {
            programObject->linkLog =
                "ARB geometry shader max_vertices exceeds implementation limit";
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog,
                "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }

        std::vector<std::string> normalizedSources;
        normalizedSources.reserve(geometryShaderObjects.size());
        // The smallest version the units' own sources declare: the view below
        // is compiled from rewritten text.
        int declaredGeometrySourceVersion = 0;
        for (const GLShaderObject* stage : geometryShaderObjects) {
            if (stage == nullptr) continue;
            const int declared = glslDeclaredSourceVersion(stage->source);
            declaredGeometrySourceVersion = declaredGeometrySourceVersion == 0
                ? declared : std::min(declaredGeometrySourceVersion, declared);
            std::string normalized = stage->source;
            if (scanGeometryShader4Directive(stage->source).active()) {
                GeometryShader4RewriteResult geometryRewrite =
                    rewriteGeometryShader4Source(
                        stage->source, geometryShader4LinkPlan);
                if (!geometryRewrite.valid) {
                    programObject->linkLog = geometryRewrite.diagnostic;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "",
                        programObject->linkLog, "", false
                    });
                    restorePriorExecutableForFailedRelink();
                    return false;
                }
                geometryShader4LegacyInputs.clipVertex =
                    geometryShader4LegacyInputs.clipVertex ||
                    geometryRewrite.legacyInputs.clipVertex;
                geometryShader4LegacyInputs.frontColor =
                    geometryShader4LegacyInputs.frontColor ||
                    geometryRewrite.legacyInputs.frontColor;
                geometryShader4LegacyInputs.backColor =
                    geometryShader4LegacyInputs.backColor ||
                    geometryRewrite.legacyInputs.backColor;
                geometryShader4LegacyInputs.frontSecondaryColor =
                    geometryShader4LegacyInputs.frontSecondaryColor ||
                    geometryRewrite.legacyInputs.frontSecondaryColor;
                geometryShader4LegacyInputs.backSecondaryColor =
                    geometryShader4LegacyInputs.backSecondaryColor ||
                    geometryRewrite.legacyInputs.backSecondaryColor;
                geometryShader4LegacyInputs.texCoord =
                    geometryShader4LegacyInputs.texCoord ||
                    geometryRewrite.legacyInputs.texCoord;
                geometryShader4LegacyInputs.fogFragCoord =
                    geometryShader4LegacyInputs.fogFragCoord ||
                    geometryRewrite.legacyInputs.fogFragCoord;
                normalized = std::move(geometryRewrite.source);
            }
            CompatShaderRewriteResult compat =
                rewriteCompatShader(
                    normalized, GL_GEOMETRY_SHADER,
                    CompatShaderRewriteMode::ArbGeometryShader4LinkView);
            if (compat.didRewrite) normalized = std::move(compat.source);
            normalized = rewriteShaderDrawParametersForSpirv(
                normalized, GL_GEOMETRY_SHADER);
            normalized = rewriteUnsizedUniformArrayInitializersForSpirv(
                normalized);
            normalized = rewriteImageSamplesForSpirv(normalized);
            normalizedSources.push_back(std::move(normalized));
        }
        if (normalizedSources.empty()) {
            programObject->linkLog =
                "ARB geometry shader produced no link-local source";
            restorePriorExecutableForFailedRelink();
            return false;
        }

        ShaderTranslator linkLocalTranslator;
        std::string compileLog;
        std::vector<std::uint32_t> localSpirv =
            linkLocalTranslator.compileGLSLStageProgram(
                normalizedSources, GL_GEOMETRY_SHADER, 460, &compileLog,
                declaredGeometrySourceVersion);
        if (localSpirv.empty()) {
            programObject->linkLog = "ARB geometry shader link-local compile failed";
            if (!compileLog.empty()) {
                programObject->linkLog += ": " + compileLog;
            }
            Runtime::shared().recordShaderTranslation({
                programTag + "-geometry-arb-link-view", "geometry",
                quickHash(normalizedSources.front()), "", "",
                programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }

        // GL_ARB_geometry_shader4 limits user varying components across the
        // complete emitted primitive, not just each output vertex. SPIR-V
        // reflection resolves symbolic constant array extents before this
        // link-local max_vertices value is applied.
        GLint maxTotalOutputComponents = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_GEOMETRY_TOTAL_OUTPUT_COMPONENTS,
                &maxTotalOutputComponents);
        }
        const StageOutputComponentCount outputComponents =
            linkLocalTranslator.reflectStageOutputComponentCount(
                localSpirv.data(), localSpirv.size());
        if (maxTotalOutputComponents > 0 && outputComponents.valid) {
            const std::uint64_t componentLimit =
                static_cast<std::uint64_t>(maxTotalOutputComponents);
            const std::uint64_t verticesOut =
                static_cast<std::uint64_t>(geometryShader4LinkPlan.verticesOut);
            if (outputComponents.userComponents > 0 &&
                outputComponents.userComponents > componentLimit / verticesOut) {
                programObject->linkLog =
                    "ARB geometry shader total output components exceed "
                    "implementation limit";
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "",
                    programObject->linkLog, "", false
                });
                restorePriorExecutableForFailedRelink();
                return false;
            }
        }

        GLShaderObject* sharedGeometryShader = geometryShader;
        geometryShader4LinkObject = *sharedGeometryShader;
        geometryShader4LinkObject.source = normalizedSources.front();
        geometryShader4LinkObject.spirv = std::move(localSpirv);
        geometryShader4LinkObject.compiled = true;
        geometryShader4LinkObject.compileLog.clear();
        const GLSLReflectionResult localReflection = reflectGLSL(
            geometryShader4LinkObject.source, GL_GEOMETRY_SHADER);
        geometryShader4LinkObject.declaredUniforms = localReflection.uniforms;
        geometryShader4LinkObject.declaredInputs = localReflection.inputs;
        geometryShader4LinkObject.declaredOutputs = localReflection.outputs;
        geometryShader4LinkObject.declaredStructLeafDefaults =
            localReflection.structUniformLeafDefaults;
        geometryShader = &geometryShader4LinkObject;
        geometryShaderObjects.clear();
        geometryShaderObjects.push_back(geometryShader);
        for (GLShaderObject*& stage : attachedShaderObjects) {
            if (stage == sharedGeometryShader) {
                stage = geometryShader;
            }
        }

        if (geometryShader4LegacyInputs.any() && vertexShader != nullptr &&
            !vertexShader->isSpirvBinary) {
            std::vector<std::string> normalizedVertexSources;
            normalizedVertexSources.reserve(vertexShaderObjects.size());
            int declaredVertexSourceVersion = 0;
            for (const GLShaderObject* stage : vertexShaderObjects) {
                if (stage == nullptr) continue;
                const int declared = glslDeclaredSourceVersion(stage->source);
                declaredVertexSourceVersion = declaredVertexSourceVersion == 0
                    ? declared : std::min(declaredVertexSourceVersion, declared);
                std::string normalizedVertex = stage->source;
                CompatShaderRewriteResult vertexCompat =
                    rewriteCompatShader(
                        normalizedVertex, GL_VERTEX_SHADER,
                        CompatShaderRewriteMode::ArbGeometryShader4LinkView);
                if (vertexCompat.didRewrite) {
                    normalizedVertex = std::move(vertexCompat.source);
                }
                normalizedVertex = rewriteGeometryShader4VertexTransport(
                    normalizedVertex, geometryShader4LegacyInputs);
                normalizedVertex = rewriteShaderDrawParametersForSpirv(
                    normalizedVertex, GL_VERTEX_SHADER);
                normalizedVertex = rewriteUnsizedUniformArrayInitializersForSpirv(
                    normalizedVertex);
                normalizedVertex = rewriteImageSamplesForSpirv(normalizedVertex);
                normalizedVertexSources.push_back(std::move(normalizedVertex));
            }
            if (normalizedVertexSources.empty()) {
                programObject->linkLog =
                    "ARB geometry shader produced no link-local vertex source";
                restorePriorExecutableForFailedRelink();
                return false;
            }
            std::string vertexCompileLog;
            std::vector<std::uint32_t> localVertexSpirv =
                linkLocalTranslator.compileGLSLStageProgram(
                    normalizedVertexSources, GL_VERTEX_SHADER, 460,
                    &vertexCompileLog, declaredVertexSourceVersion);
            if (localVertexSpirv.empty()) {
                programObject->linkLog =
                    "ARB geometry shader link-local vertex compile failed";
                if (!vertexCompileLog.empty()) {
                    programObject->linkLog += ": " + vertexCompileLog;
                }
                Runtime::shared().recordShaderTranslation({
                    programTag + "-geometry-arb-vertex-view", "vertex",
                    quickHash(normalizedVertexSources.front()), "", "",
                    programObject->linkLog, "", false
                });
                restorePriorExecutableForFailedRelink();
                return false;
            }
            GLShaderObject* sharedVertexShader = vertexShader;
            geometryShader4VertexLinkObject = *sharedVertexShader;
            geometryShader4VertexLinkObject.source =
                normalizedVertexSources.front();
            geometryShader4VertexLinkObject.spirv =
                std::move(localVertexSpirv);
            geometryShader4VertexLinkObject.compiled = true;
            geometryShader4VertexLinkObject.compileLog.clear();
            const GLSLReflectionResult localVertexReflection = reflectGLSL(
                geometryShader4VertexLinkObject.source, GL_VERTEX_SHADER);
            geometryShader4VertexLinkObject.declaredUniforms =
                localVertexReflection.uniforms;
            geometryShader4VertexLinkObject.declaredInputs =
                localVertexReflection.inputs;
            geometryShader4VertexLinkObject.declaredOutputs =
                localVertexReflection.outputs;
            geometryShader4VertexLinkObject.declaredStructLeafDefaults =
                localVertexReflection.structUniformLeafDefaults;
            vertexShader = &geometryShader4VertexLinkObject;
            vertexShaderObjects.clear();
            vertexShaderObjects.push_back(vertexShader);
            for (GLShaderObject*& stage : attachedShaderObjects) {
                if (stage == sharedVertexShader) {
                    stage = vertexShader;
                }
            }
            Runtime::shared().recordShaderTranslation({
                programTag + "-geometry-arb-vertex-view", "vertex",
                quickHash(vertexShader->source), "", "", "ok", "", true
            });
        }
        hasGeometryShader4LinkView = true;
        Runtime::shared().recordShaderTranslation({
            programTag + "-geometry-arb-link-view", "geometry",
            quickHash(geometryShader->source), "", "", "ok", "", true
        });
        return true;
    };

    // GL_EXT_separate_shader_objects, its edit of ARB_geometry_shader4: a
    // program with a geometry shader and no vertex shader links when the
    // geometry shader reads built-in inputs only; fixed-function vertex
    // processing feeds them. A non-separable program of that kind gets a
    // vertex stage doing what fixed-function vertex processing does for
    // the built-ins: the position by the model-view and projection
    // matrices, the colours, the texture coordinates by the texture
    // matrices, the fog coordinate as the eye distance and the clip vertex
    // (lighting and texture coordinate generation are not synthesized).
    // Only while the extension is available; a geometry shader reading a
    // user-defined input still needs a vertex shader.
    if (extSeparateShaderObjectsAvailable() && !programObject->separable &&
        geometryShader != nullptr && !geometryShader->isSpirvBinary &&
        vertexShader == nullptr && tessControlShader == nullptr &&
        tessEvalShader == nullptr && computeShader == nullptr &&
        taskStageShader == nullptr && meshStageShader == nullptr) {
        bool geometryShader4Directive = false;
        bool userGeometryInput = false;
        for (const GLShaderObject* stage : geometryShaderObjects) {
            if (stage == nullptr) continue;
            geometryShader4Directive = geometryShader4Directive ||
                scanGeometryShader4Directive(stage->source).active();
            userGeometryInput = userGeometryInput || std::any_of(
                stage->declaredInputs.begin(), stage->declaredInputs.end(),
                [](const GLShaderDeclaration& input) {
                    return input.name.rfind("gl_", 0) != 0 &&
                           input.name.rfind("appgl_", 0) != 0;
                });
        }
        if (geometryShader4Directive && !userGeometryInput) {
            static constexpr const char* kFixedFunctionVertex =
                "#version 110\n"
                "void main() {\n"
                "    vec4 eye = gl_ModelViewMatrix * gl_Vertex;\n"
                "    gl_Position = ftransform();\n"
                "    gl_ClipVertex = eye;\n"
                "    gl_FrontColor = gl_Color;\n"
                "    gl_BackColor = gl_Color;\n"
                "    gl_FrontSecondaryColor = gl_SecondaryColor;\n"
                "    gl_BackSecondaryColor = gl_SecondaryColor;\n"
                "    gl_TexCoord[0] = gl_TextureMatrix[0] * gl_MultiTexCoord0;\n"
                "    gl_TexCoord[1] = gl_TextureMatrix[1] * gl_MultiTexCoord1;\n"
                "    gl_TexCoord[2] = gl_TextureMatrix[2] * gl_MultiTexCoord2;\n"
                "    gl_TexCoord[3] = gl_TextureMatrix[3] * gl_MultiTexCoord3;\n"
                "    gl_TexCoord[4] = gl_TextureMatrix[4] * gl_MultiTexCoord4;\n"
                "    gl_TexCoord[5] = gl_TextureMatrix[5] * gl_MultiTexCoord5;\n"
                "    gl_TexCoord[6] = gl_TextureMatrix[6] * gl_MultiTexCoord6;\n"
                "    gl_TexCoord[7] = gl_TextureMatrix[7] * gl_MultiTexCoord7;\n"
                "    gl_FogFragCoord = abs(eye.z);\n"
                "}\n";
            CompatShaderRewriteResult vsRewrite =
                rewriteCompatShader(kFixedFunctionVertex, GL_VERTEX_SHADER);
            const std::string vsSource = vsRewrite.didRewrite
                ? vsRewrite.source
                : std::string(kFixedFunctionVertex);
            std::string compileLog;
            ShaderTranslator vertexTranslator;
            std::vector<std::uint32_t> vsSpirv = vertexTranslator.compileGLSL(
                vsSource, GL_VERTEX_SHADER, 330, &compileLog);
            if (!vsSpirv.empty()) {
                GLSLReflectionResult vsReflection =
                    reflectGLSL(vsSource, GL_VERTEX_SHADER);
                synthFixedFunctionVertex.stage = GL_VERTEX_SHADER;
                synthFixedFunctionVertex.source = kFixedFunctionVertex;
                synthFixedFunctionVertex.spirv = std::move(vsSpirv);
                synthFixedFunctionVertex.declaredUniforms =
                    std::move(vsReflection.uniforms);
                synthFixedFunctionVertex.declaredInputs =
                    std::move(vsReflection.inputs);
                synthFixedFunctionVertex.declaredOutputs =
                    std::move(vsReflection.outputs);
                synthFixedFunctionVertex.compiled = true;
                vertexShader = &synthFixedFunctionVertex;
                vertexShaderObjects.push_back(vertexShader);
                attachedShaderObjects.push_back(vertexShader);
                ++shaderCount;
                programObject->linkedStageBits |= GL_VERTEX_SHADER_BIT;
                programObject->synthesizedStageBits |= GL_VERTEX_SHADER_BIT;
                appendDeclarationsAsUniforms(
                    programObject->uniforms,
                    synthFixedFunctionVertex.declaredUniforms);
            } else {
                Runtime::shared().recordShaderTranslation({
                    programTag + "-fixed-function-vertex", "compile",
                    "", "", "",
                    compileLog.empty() ? "compileGLSL failed (no log)"
                                       : compileLog,
                    "", false
                });
            }
        }
    }
    if (!prepareGeometryShader4LinkView()) {
        return false;
    }
    programObject->usesArbGeometryShader4LinkView =
        hasGeometryShader4LinkView;

    // A non-separable program may begin at the geometry stage only when its
    // inputs are built-ins. Separable programs intentionally defer the
    // missing producer stage to a program pipeline object. ARB link-local
    // transport declarations use the appgl_ prefix and therefore do not turn
    // built-in inputs into user ones.
    if (hasGeometryShader4LinkView &&
        !programObject->separable &&
        geometryShader != nullptr && vertexShader == nullptr) {
        const bool hasUserGeometryInput = std::any_of(
            geometryShader->declaredInputs.begin(),
            geometryShader->declaredInputs.end(),
            [](const GLShaderDeclaration& input) {
                return input.name.rfind("gl_", 0) != 0 &&
                       input.name.rfind("appgl_", 0) != 0;
            });
        if (hasUserGeometryInput) {
            programObject->linkLog =
                "geometry shader user inputs require a vertex shader";
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog,
                "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
    }

    // GLSL 1.30 §7.1 makes statically writing both legacy gl_ClipVertex and
    // gl_ClipDistance a link error. Inspect original sources here because the
    // compatibility rewrite renames gl_ClipVertex before glslang compilation.
    auto sourceContainsIdentifier = [](const std::string& source,
                                       const char* identifier) {
        const std::size_t length = std::strlen(identifier);
        std::size_t pos = 0;
        while ((pos = source.find(identifier, pos)) != std::string::npos) {
            const bool leftBoundary = pos == 0 ||
                !(std::isalnum(static_cast<unsigned char>(source[pos - 1])) ||
                  source[pos - 1] == '_');
            const std::size_t end = pos + length;
            const bool rightBoundary = end >= source.size() ||
                !(std::isalnum(static_cast<unsigned char>(source[end])) ||
                  source[end] == '_');
            if (leftBoundary && rightBoundary) {
                return true;
            }
            pos = end;
        }
        return false;
    };
    bool vertexStageUsesClipVertex = false;
    bool vertexStageUsesClipDistance = false;
    for (const GLShaderObject* shader : vertexShaderObjects) {
        vertexStageUsesClipVertex = vertexStageUsesClipVertex ||
            sourceContainsIdentifier(shader->source, "gl_ClipVertex");
        vertexStageUsesClipDistance = vertexStageUsesClipDistance ||
            sourceContainsIdentifier(shader->source, "gl_ClipDistance");
    }
    if (vertexStageUsesClipVertex && vertexStageUsesClipDistance) {
        programObject->linkLog =
            "vertex stage must not statically write both gl_ClipVertex and "
            "gl_ClipDistance[] (GLSL 1.30 section 7.1)";
        Runtime::shared().recordShaderTranslation({
            programTag, "link", "", "", "", programObject->linkLog, "", false
        });
        restorePriorExecutableForFailedRelink();
        return false;
    }

    if (!attachedShaderObjects.empty()) {
        const bool firstIsSpirvBinary = attachedShaderObjects.front()->isSpirvBinary;
        for (const GLShaderObject* shader : attachedShaderObjects) {
            if (shader != nullptr &&
                shader->isSpirvBinary != firstIsSpirvBinary) {
                programObject->linkLog =
                    "attached shaders mix SPIR_V_BINARY_ARB states";
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "",
                    programObject->linkLog, "", false
                });
                return false;
            }
        }
    }
    const bool linkedFromSpirvBinary =
        !attachedShaderObjects.empty() &&
        attachedShaderObjects.front()->isSpirvBinary;
    // F58-c: SPIR-V interfaces match by Location / Component; the name-keyed
    // MSL interface rewrites below and at draw time stand down.
    programObject->spirvInterfaceByLocation = linkedFromSpirvBinary;
    programObject->spirvResourcesNameless =
        linkedFromSpirvBinary &&
        programUsesNamelessSpirvBinaries(*programObject, *impl_->objects);
    // A program's view count is the one its vertex shaders declare. Several
    // vertex shaders may be attached and only some of them need to carry the
    // declaration (those that do must agree, which the interface checks
    // further down enforce), so every vertex shader is read.
    programObject->ovrMultiviewNumViews = 0;
    for (const GLShaderObject* vertexUnit : vertexShaderObjects) {
        const GLsizei unitViews =
            parseOVRMultiviewNumViews(vertexUnit->source);
        if (unitViews > 0) {
            programObject->ovrMultiviewNumViews = unitViews;
            break;
        }
    }

    if (geometryShader != nullptr && !linkedFromSpirvBinary) {
        GLint maxVertexStreams = 4;
        if (impl_->capabilities != nullptr) {
            GLint queriedMaxVertexStreams = 0;
            if (impl_->capabilities->queryInteger(
                    GL_MAX_VERTEX_STREAMS, &queriedMaxVertexStreams) &&
                queriedMaxVertexStreams > 0) {
                maxVertexStreams = queriedMaxVertexStreams;
            }
        }
        maxVertexStreams = std::max<GLint>(maxVertexStreams, 4);
        std::string validationError;
        if (!validateGeometryShaderGpu5LinkStreamCalls(
                geometryShader->source, maxVertexStreams, validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
    }

    {
        GLint maxAtomicBindings = 0;
        GLint maxAtomicBufferSize = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_ATOMIC_COUNTER_BUFFER_BINDINGS, &maxAtomicBindings);
            impl_->capabilities->queryInteger(
                GL_MAX_ATOMIC_COUNTER_BUFFER_SIZE, &maxAtomicBufferSize);
        }
        std::string validationError;
        if (!applyAtomicCounterLayoutsFromSources(
                attachedShaderObjects,
                programObject->uniforms,
                maxAtomicBindings,
                maxAtomicBufferSize,
                validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }

    {
        std::string validationError;
        if (!validateLinkedShaderStorageBlocks(attachedShaderObjects, validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
        if (!validateLinkedShaderStorageBlockLimits(
                attachedShaderObjects,
                impl_->capabilities.get(),
                validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }

    {
        // ARB_uniform_buffer_object: the same two link rules the shader-storage
        // block path above already enforces, applied to named uniform blocks.
        std::string validationError;
        if (!validateLinkedUniformBlocks(attachedShaderObjects, validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
        if (!validateLinkedUniformBlockLimits(
                attachedShaderObjects,
                impl_->capabilities.get(),
                validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }

    {
        std::string validationError;
        if (!validateLinkedImageUniformLimits(
                attachedShaderObjects,
                impl_->capabilities.get(),
                validationError)) {
            programObject->linkLog = std::move(validationError);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }

    // GL 4.6 §4.4.6: explicit uniform locations do not apply to
    // atomic-counter uniforms. glslang accepts this combination on macOS, so
    // reject it at program link where AppGL already validates default-block
    // uniform locations.
    for (const auto& uniform : programObject->uniforms) {
        if (uniform.type == GL_UNSIGNED_INT_ATOMIC_COUNTER &&
            uniform.explicitLocation >= 0) {
            programObject->linkLog =
                "layout(location) is not allowed for atomic counter uniform '" +
                uniform.name + "'";
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }

    // Build the vertex attribute table from the scanner's declared inputs
    // on the vertex stage. The scanner-driven path honours
    // glBindAttribLocation requests (via requestedAttribLocations) which
    // SPIRV-Cross reflection cannot see, so we keep it as the authoritative
    // source for attribute locations.
    auto vertexInputLocationSlotCount = [](GLenum type, GLint arraySize) -> GLuint {
        GLuint columns = 1;
        switch (type) {
            case GL_FLOAT_MAT2:    case GL_DOUBLE_MAT2:
            case GL_FLOAT_MAT2x3:  case GL_DOUBLE_MAT2x3:
            case GL_FLOAT_MAT2x4:  case GL_DOUBLE_MAT2x4:
                columns = 2;
                break;
            case GL_FLOAT_MAT3:    case GL_DOUBLE_MAT3:
            case GL_FLOAT_MAT3x2:  case GL_DOUBLE_MAT3x2:
            case GL_FLOAT_MAT3x4:  case GL_DOUBLE_MAT3x4:
                columns = 3;
                break;
            case GL_FLOAT_MAT4:    case GL_DOUBLE_MAT4:
            case GL_FLOAT_MAT4x2:  case GL_DOUBLE_MAT4x2:
            case GL_FLOAT_MAT4x3:  case GL_DOUBLE_MAT4x3:
                columns = 4;
                break;
            default:
                break;
        }
        return columns * static_cast<GLuint>(std::max<GLint>(1, arraySize));
    };
    auto arrayElementCount = [](const std::vector<GLint>& dims,
                                GLint fallback,
                                std::size_t first = 0) -> GLint {
        if (dims.empty() || first >= dims.size()) {
            return fallback;
        }
        GLint count = 1;
        for (std::size_t i = first; i < dims.size(); ++i) {
            if (dims[i] <= 0) {
                return fallback;
            }
            count *= dims[i];
        }
        return count;
    };
    bool hasCompatSynthesizedVertexAttribLocations = false;
    if (vertexShader != nullptr) {
        std::unordered_set<GLuint> usedAttribLocations;
        auto reserveAttribLocationRange = [&usedAttribLocations](
            GLint location, GLuint slotCount) {
            if (location < 0) {
                return;
            }
            for (GLuint slot = 0; slot < std::max<GLuint>(1u, slotCount); ++slot) {
                usedAttribLocations.insert(static_cast<GLuint>(location) + slot);
            }
        };
        auto requestedLocationForInput =
            [&programObject](const std::string& name) -> GLint {
            const auto requested =
                programObject->requestedAttribLocations.find(name);
            if (requested == programObject->requestedAttribLocations.end()) {
                return -1;
            }
            return static_cast<GLint>(requested->second);
        };
        // The compatibility rewriter may synthesize conventional vertex
        // attributes such as gl_Vertex at fixed backend locations. Reserve
        // those slots before auto-assigning ordinary user attributes so a
        // shader that mixes gl_Vertex with an unbound attribute does not
        // generate duplicate Metal [[attribute(N)]] declarations.
        const CompatShaderRewriteResult legacyVertexView =
            rewriteCompatShader(vertexShader->source, GL_VERTEX_SHADER);
        programObject->vertexClipDistanceSynthesized =
            legacyVertexView.legacy.synthesizesLegacyClipPlanes;
        hasCompatSynthesizedVertexAttribLocations =
            legacyVertexView.legacy.attrVertex ||
            legacyVertexView.legacy.attrNormal ||
            legacyVertexView.legacy.attrColor ||
            legacyVertexView.legacy.attrSecondaryColor ||
            legacyVertexView.legacy.attrFogCoord ||
            std::any_of(
                legacyVertexView.legacy.attrMultiTexCoord.begin(),
                legacyVertexView.legacy.attrMultiTexCoord.end(),
                [](bool used) { return used; });
        if (legacyVertexView.legacy.attrVertex) {
            reserveAttribLocationRange(0, 1);
        }
        if (legacyVertexView.legacy.attrNormal) {
            reserveAttribLocationRange(2, 1);
        }
        if (legacyVertexView.legacy.attrColor) {
            reserveAttribLocationRange(3, 1);
        }
        if (legacyVertexView.legacy.attrSecondaryColor) {
            reserveAttribLocationRange(4, 1);
        }
        if (legacyVertexView.legacy.attrFogCoord) {
            reserveAttribLocationRange(5, 1);
        }
        for (unsigned int unit = 0; unit < 8; ++unit) {
            if (legacyVertexView.legacy.attrMultiTexCoord[unit]) {
                reserveAttribLocationRange(8u + unit, 1);
            }
        }
        auto findFreeAttribLocation =
            [&usedAttribLocations](GLuint slotCount, GLuint& next) -> GLuint {
            slotCount = std::max<GLuint>(1u, slotCount);
            for (;;) {
                bool freeRange = true;
                for (GLuint slot = 0; slot < slotCount; ++slot) {
                    if (usedAttribLocations.count(next + slot) != 0) {
                        freeRange = false;
                        next += slot + 1u;
                        break;
                    }
                }
                if (freeRange) {
                    return next;
                }
            }
        };

        for (const auto& input : vertexShader->declaredInputs) {
            const GLint locationArraySize =
                arrayElementCount(input.arrayDimensions, input.arraySize);
            const GLuint slotCount =
                vertexInputLocationSlotCount(input.type, locationArraySize);
            if (input.explicitLocation >= 0) {
                reserveAttribLocationRange(input.explicitLocation, slotCount);
                continue;
            }
            const GLint requested = requestedLocationForInput(input.name);
            if (requested >= 0) {
                reserveAttribLocationRange(requested, slotCount);
            }
        }

        GLuint nextAttribLocation = 0;
        for (const auto& input : vertexShader->declaredInputs) {
            GLProgramAttributeInfo attrib;
            attrib.name = input.name;
            attrib.type = input.type;
            attrib.arraySize = input.arraySize;
            attrib.isArray = input.isArray;
            attrib.arrayDimensions = input.arrayDimensions;
            attrib.component = std::max<GLint>(input.explicitComponent, 0);
            const GLint locationArraySize =
                arrayElementCount(input.arrayDimensions, input.arraySize);
            const GLuint slotCount =
                vertexInputLocationSlotCount(input.type, locationArraySize);
            if (input.explicitLocation >= 0) {
                attrib.location = input.explicitLocation;
                attrib.locationExplicit = true;
            } else {
                const GLint requested = requestedLocationForInput(input.name);
                if (requested >= 0) {
                    attrib.location = requested;
                    attrib.locationExplicit = true;
                } else {
                    attrib.location = static_cast<GLint>(
                        findFreeAttribLocation(slotCount, nextAttribLocation));
                }
            }
            // GL 4.6 §11.1.1: array vertex inputs consume arraySize
            // consecutive attribute locations (one per element), and
            // matrix inputs consume one location per column. SPIRV-
            // Cross's MSL backend expands those into individual
            // `[[attribute(N)]]` slots so each element/column needs its
            // own location. Advance `nextAttribLocation` by the full size
            // so the NEXT input lands AFTER the aggregate, not on top of
            // its second element/column. CTS cull_distance tests have
            //   in float clipdistance_data[1];
            //   in float culldistance_data[8];
            //   in vec2 position;
            // and expect position at MSL attribute(9), not (2). Before
            // this fix, getAttribLocation("position")=2 collided with
            // culldistance_data[1]'s MSL slot.
            reserveAttribLocationRange(attrib.location, slotCount);
            if (!attrib.locationExplicit &&
                static_cast<GLuint>(attrib.location) + slotCount > nextAttribLocation) {
                nextAttribLocation = static_cast<GLuint>(attrib.location) + slotCount;
            }
            programObject->attributes.push_back(std::move(attrib));
        }
    }
    const bool traceAttribInjection =
        std::getenv("APPGL_TRACE_ATTRIB_INJECTION") != nullptr;
    auto countExplicitResolvedVertexAttribLocations =
        [&programObject]() -> std::size_t {
            std::size_t count = 0;
            for (const auto& attrib : programObject->attributes) {
                if (attrib.location >= 0 && attrib.locationExplicit) {
                    ++count;
                }
            }
            return count;
        };
    if (traceAttribInjection) {
        std::fprintf(stderr,
            "[APPGL_ATTRIB] program=%u resolved-attrs=%zu explicit=%zu "
            "requested-binds=%zu\n",
            static_cast<unsigned>(program),
            programObject->attributes.size(),
            countExplicitResolvedVertexAttribLocations(),
            programObject->requestedAttribLocations.size());
        for (const auto& requested : programObject->requestedAttribLocations) {
            std::fprintf(stderr,
                "[APPGL_ATTRIB]   bind name=%s location=%u\n",
                requested.first.c_str(),
                static_cast<unsigned>(requested.second));
        }
        for (const auto& attrib : programObject->attributes) {
            std::fprintf(stderr,
                "[APPGL_ATTRIB]   attr name=%s location=%d explicit=%d "
                "type=0x%X arraySize=%d isArray=%d\n",
                attrib.name.c_str(),
                static_cast<int>(attrib.location),
                attrib.locationExplicit ? 1 : 0,
                static_cast<unsigned>(attrib.type),
                static_cast<int>(attrib.arraySize),
                attrib.isArray ? 1 : 0);
        }
        std::fflush(stderr);
    }

    // GL 4.6 core and compatibility section 11.1.1: "LinkProgram will fail
    // if the assigned binding of an active attribute variable would cause the
    // GL to reference a non-existent generic attribute (one greater than or
    // equal to the value of MAX_VERTEX_ATTRIBS)"; ARB_explicit_attrib_location
    // (issue 1) applies it to a location written in the shader text. Checked
    // here: each vertex input whose location the shader text gives or
    // BindAttribLocation requested and that a vertex shader's module reads; a
    // matrix takes one generic attribute per column and an array one per
    // element. The modules are read only when such a location reaches past
    // the limit. An input the link places itself, and a vertex shader given
    // as a SPIR-V binary, are not checked here.
    if (vertexShader != nullptr && !programObject->attributes.empty()) {
        const GLint maxVertexAttribs =
            static_cast<GLint>(impl_->objects->maxVertexAttribs());
        struct PastLimit {
            const GLProgramAttributeInfo* attrib;
            std::int64_t last;
        };
        std::vector<PastLimit> pastLimit;
        for (const auto& attrib : programObject->attributes) {
            if (maxVertexAttribs <= 0 || !attrib.locationExplicit ||
                attrib.location < 0) {
                continue;
            }
            const GLint locationArraySize =
                arrayElementCount(attrib.arrayDimensions, attrib.arraySize);
            const std::int64_t slots = std::max<GLuint>(
                1u, vertexInputLocationSlotCount(attrib.type, locationArraySize));
            const std::int64_t last =
                static_cast<std::int64_t>(attrib.location) + slots - 1;
            if (last >= maxVertexAttribs) {
                pastLimit.push_back({&attrib, last});
            }
        }
        std::unordered_set<std::string> readInputs;
        if (!pastLimit.empty()) {
            ShaderTranslator inputReflector;
            for (const GLShaderObject* unit : vertexShaderObjects) {
                if (unit == nullptr || unit->isSpirvBinary || unit->spirv.empty()) {
                    continue;
                }
                const StageVariableComponents read =
                    inputReflector.reflectStageInputComponents(
                        unit->spirv.data(), unit->spirv.size(),
                        TranslatorOptions{});
                for (const auto& input : read.variables) {
                    readInputs.insert(input.name);
                }
            }
        }
        for (const PastLimit& input : pastLimit) {
            if (readInputs.count(input.attrib->name) == 0) {
                continue;
            }
            programObject->linkLog =
                "vertex shader input '" + input.attrib->name +
                "' takes generic attributes " +
                std::to_string(input.attrib->location) + " to " +
                std::to_string(input.last) + "; GL_MAX_VERTEX_ATTRIBS is " +
                std::to_string(maxVertexAttribs);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
    }

    // Stage combination must be one of:
    //   - Compute-only                          (one or more GL_COMPUTE_SHADER objects)
    //   - Vertex + Fragment                     (standard raster pipeline)
    //   - Vertex + Geometry + Fragment          (geometry path; emulation gap
    //                                            flagged in translator block)
    //   - Vertex + TessControl + TessEval + F   (tess path, same story)
    //   - Vertex-only / Fragment-only           (separable via
    //                                            glCreateShaderProgramv)
    // Anything else bails. The "unknown combination" branch also records a
    // diagnostic so BAR sees why the program didn't link.
    enum class ProgramKind {
        Unknown,
        Compute,
        VertexFragment,
        VertexGeometryFragment,
        VertexTessellationFragment,
        VertexOnly,
        FragmentOnly,
        GeometryOnly,
        TessControlOnly,
        TessEvalOnly,
        // Sprint 15 Day 18 (CKPT191) — VS+GS no-FS combination.
        // CTS `shader_image_load_store.basic-allTargets-{loadStore,atomic}GS`
        // and SILS GS sister tests build programs with only VS+GS and enable
        // GL_RASTERIZER_DISCARD; image writes happen in the GS body, no
        // rasterisation. Previously rejected as ProgramKind::Unknown at link
        // (see CKPT164 for prior characterization). This kind translates VS
        // standalone, runs GS detection / CPU emulation setup, and lets the
        // existing nil-fragmentFunction + rasterizationEnabled=NO pipeline
        // path handle the no-FS draw — same shape that ProgramKind::VertexOnly
        // relies on for SSBO-VS tests.
        VertexGeometry,
        // Sprint 19: VS+TCS+TES+GS with no fragment shader. SILS
        // basic-allFormats-*GeometryStages enables GL_RASTERIZER_DISCARD
        // and communicates through storage images, so this can share the
        // existing CPU tessellation -> CPU GS path once link accepts it.
        VertexTessellationGeometry,
        // VS+TES or VS+TCS+TES with no fragment shader. CTS SILS
        // TCS/TES loadStore cases enable GL_RASTERIZER_DISCARD and use
        // storage-image side effects only, so link the program and route
        // draw-time work through the CPU tessellation interpreter.
        VertexTessellation,
        // Separable multi-stage combination that doesn't match any
        // of the above — accepted only when GL_PROGRAM_SEPARABLE is
        // set. The program is linked for introspection; the actual
        // stage code is surfaced via the pipeline object when the
        // caller issues a draw.
        Separable,
        // GL_EXT_mesh_shader: a mesh shader with an optional task shader and
        // an optional fragment shader, or a separable task shader alone. Its
        // stages become Metal object, mesh and fragment functions, compiled
        // at link; only the mesh-tasks draw commands draw them.
        MeshPipeline,
    };
    // Set hasTessellation early — any attached TCS or TES counts, even
    // when the ProgramKind path doesn't specifically handle tess (e.g.
    // 5-stage VS+TCS+TES+GS+FS programs land on VertexGeometryFragment
    // today but still have tess shaders in play). The draw-time GS-
    // topology gate in drawArrays/Instanced/ElementsInstanced queries
    // this flag to suppress the draw-mode compat check for any program
    // with a tess stage (GS reads TES output, not the raw draw mode).
    if (tessControlShader != nullptr || tessEvalShader != nullptr) {
        programObject->hasTessellation = true;
    }

    // A compatibility program without a fragment shader rasterizes with
    // fixed-function fragment processing; give it a colour-only fragment
    // stage so it links and draws like a vertex+fragment program (texturing
    // and fog of that stage are not synthesized). Programs that declare
    // transform-feedback varyings keep the vertex-only link below.
    if (appglCompatProfileEnabled() && !programObject->separable &&
        fragmentShader == nullptr && vertexShader != nullptr &&
        computeShader == nullptr && !vertexShader->isSpirvBinary &&
        programObject->transformFeedbackVaryingNames.empty()) {
        GLShaderObject* producer = geometryShader != nullptr
            ? geometryShader
            : (tessEvalShader != nullptr ? tessEvalShader : vertexShader);
        if (!producer->isSpirvBinary) {
            const CompatShaderRewriteResult producerRewrite =
                rewriteCompatShader(producer->source, producer->stage);
            const bool compatProducer =
                producer->source.find("#version") == std::string::npos ||
                producerRewrite.wasCompatProfile ||
                producerRewrite.legacy.upgradedVersion ||
                producerRewrite.legacy.any() ||
                producerRewrite.usage.any();
            if (compatProducer) {
                static constexpr const char* kFixedFunctionColorFragment =
                    "#version 110\n"
                    "void main() {\n"
                    "    gl_FragColor = gl_Color;\n"
                    "}\n";
                CompatShaderRewriteResult fsRewrite = rewriteCompatShader(
                    kFixedFunctionColorFragment, GL_FRAGMENT_SHADER);
                std::string compileLog;
                ShaderTranslator fragmentTranslator;
                std::vector<std::uint32_t> fsSpirv = fragmentTranslator.compileGLSL(
                    fsRewrite.didRewrite ? fsRewrite.source
                                         : std::string(kFixedFunctionColorFragment),
                    GL_FRAGMENT_SHADER, 330, &compileLog);
                if (!fsSpirv.empty()) {
                    // The same record a compiled fragment object carries. Its
                    // declared uniforms join the program's table now, so the
                    // synthesized two-side uniform resolves at link like any
                    // other and a legacy client-array draw routes through the
                    // translated program instead of the fixed-function encoder.
                    GLSLReflectionResult fsReflection = reflectGLSL(
                        fsRewrite.didRewrite
                            ? fsRewrite.source
                            : std::string(kFixedFunctionColorFragment),
                        GL_FRAGMENT_SHADER);
                    synthFixedFunctionFragment.stage = GL_FRAGMENT_SHADER;
                    synthFixedFunctionFragment.source =
                        kFixedFunctionColorFragment;
                    synthFixedFunctionFragment.spirv = std::move(fsSpirv);
                    synthFixedFunctionFragment.declaredUniforms =
                        std::move(fsReflection.uniforms);
                    synthFixedFunctionFragment.declaredInputs =
                        std::move(fsReflection.inputs);
                    synthFixedFunctionFragment.declaredOutputs =
                        std::move(fsReflection.outputs);
                    synthFixedFunctionFragment.compiled = true;
                    fragmentShader = &synthFixedFunctionFragment;
                    fragmentShaderObjects.push_back(fragmentShader);
                    attachedShaderObjects.push_back(fragmentShader);
                    ++shaderCount;
                    programObject->linkedStageBits |= GL_FRAGMENT_SHADER_BIT;
                    programObject->synthesizedStageBits |= GL_FRAGMENT_SHADER_BIT;
                    appendDeclarationsAsUniforms(
                        programObject->uniforms,
                        synthFixedFunctionFragment.declaredUniforms);
                    synthesizesVertexProgramTwoSideUniform = true;
                    for (auto& uniform : programObject->uniforms) {
                        if (uniform.name ==
                            SynthesizedUniformNames::kVertexProgramTwoSide) {
                            uniform.implementationInternal = true;
                        }
                    }
                } else {
                    Runtime::shared().recordShaderTranslation({
                        programTag + "-fixed-function-fragment", "compile",
                        "", quickHash(vertexShader->source), "",
                        compileLog.empty() ? "compileGLSL failed (no log)"
                                           : compileLog,
                        "", false
                    });
                }
            }
        }
    }
    ProgramKind kind = ProgramKind::Unknown;
    if (meshStageShader != nullptr || taskStageShader != nullptr) {
        // Only the combinations the mesh shader rules above let through get
        // here: a mesh shader with an optional task and fragment shader, or,
        // in a separable program, a task shader alone.
        kind = ProgramKind::MeshPipeline;
    } else if (computeShader != nullptr && shaderCount == computeShaderCount) {
        kind = ProgramKind::Compute;
    } else if (vertexShader != nullptr && fragmentShader != nullptr &&
               tessControlShader == nullptr && tessEvalShader == nullptr &&
               geometryShader == nullptr && computeShader == nullptr) {
        kind = ProgramKind::VertexFragment;
    } else if (vertexShader != nullptr && fragmentShader != nullptr &&
               geometryShader != nullptr && computeShader == nullptr) {
        kind = ProgramKind::VertexGeometryFragment;
    } else if (vertexShader != nullptr && geometryShader != nullptr &&
               tessControlShader != nullptr && tessEvalShader != nullptr &&
               fragmentShader == nullptr && computeShader == nullptr) {
        kind = ProgramKind::VertexTessellationGeometry;
    } else if (vertexShader != nullptr && tessEvalShader != nullptr &&
               fragmentShader == nullptr && geometryShader == nullptr &&
               computeShader == nullptr) {
        kind = ProgramKind::VertexTessellation;
    } else if (vertexShader != nullptr && geometryShader != nullptr &&
               fragmentShader == nullptr && computeShader == nullptr &&
               tessControlShader == nullptr && tessEvalShader == nullptr) {
        // Sprint 15 Day 18 (CKPT191) — VS+GS no-FS path. CTS SILS GS tests
        // build VS+GS-only programs with GL_RASTERIZER_DISCARD; image writes
        // happen in the GS body. Previously rejected as Unknown at link
        // (CKPT164 prior characterization).
        kind = ProgramKind::VertexGeometry;
    } else if (vertexShader != nullptr && fragmentShader != nullptr &&
               tessEvalShader != nullptr &&
               computeShader == nullptr) {
        // GL 4.6 §11.2.3: tess-eval is the required tess stage;
        // tess-control is OPTIONAL. A program with VS + TES + FS
        // (no TCS) is a valid combination — the app drives the
        // tessellation factors via `glPatchParameterfv(
        // GL_PATCH_DEFAULT_{INNER,OUTER}_LEVEL, ...)` instead of
        // through a TCS. CTS `tessellation_shader.single.
        // max_patch_vertices` builds one such program and expects
        // link to succeed. The downstream `quickHash(
        // tessControlShader->source)` call in the VTF branch is
        // now null-guarded so TCS-less programs don't deref null.
        kind = ProgramKind::VertexTessellationFragment;
    } else if (vertexShader != nullptr && fragmentShader == nullptr &&
               computeShader == nullptr && geometryShader == nullptr &&
               tessControlShader == nullptr && tessEvalShader == nullptr) {
        kind = ProgramKind::VertexOnly;
    } else if (fragmentShader != nullptr && vertexShader == nullptr &&
               computeShader == nullptr && geometryShader == nullptr &&
               tessControlShader == nullptr && tessEvalShader == nullptr) {
        kind = ProgramKind::FragmentOnly;
    } else if (geometryShader != nullptr && shaderCount == 1) {
        // Separable geometry-only program — used with glProgramPipeline +
        // glUseProgramStages(GL_GEOMETRY_SHADER_BIT). CTS
        // `separable_programs_tf.geometry_active` constructs one per stage
        // and links them independently. Translate to MSL for reflection so
        // the link succeeds; draw-time GS emulation is handled by the
        // VertexGeometryFragment path when the combined pipeline runs.
        kind = ProgramKind::GeometryOnly;
    } else if (tessControlShader != nullptr && shaderCount == 1) {
        kind = ProgramKind::TessControlOnly;
    } else if (tessEvalShader != nullptr && shaderCount == 1) {
        kind = ProgramKind::TessEvalOnly;
    }

    // GL 4.1 §7.3: a separable program can skip otherwise-
    // required stages — the program pipeline object will fill
    // them in at bind. Treat any still-Unknown stage combination
    // as valid-on-separable, and conversely reject stage-only
    // kinds (GeometryOnly / TessControlOnly / TessEvalOnly) when
    // the program is not marked separable, matching the
    // `linking.incomplete_program_objects` negative-run
    // expectations (FS:NO, GS:YES, non-separable must fail).
    if (kind == ProgramKind::Unknown && programObject->separable) {
        kind = ProgramKind::Separable;
    }
    // Non-separable programs with *only* a GS / TCS / TES stage
    // are invalid for rendering — the driver has nothing to feed
    // the missing stages at draw time. VS-only and FS-only stay
    // valid even without separable: VS-only is the canonical
    // transform-feedback-only program (CTS
    // `shader_storage_buffer_object.basic-*-vs` tests build one
    // and read back via glMapBuffer without ever rasterising),
    // and FS-only is accepted by GL implementations for
    // pipeline-composition flows we don't need to block here.
    // `linking.incomplete_program_objects` only tests GS ±
    // FS / VS combinations, so narrowing to the middle-stage
    // kinds keeps that test passing while un-regressing the
    // SSBO-VS and pipeline-statistics-VS tests that my prior
    // broader rejection caught.
    if (!programObject->separable &&
        (kind == ProgramKind::GeometryOnly ||
         kind == ProgramKind::TessControlOnly ||
         kind == ProgramKind::TessEvalOnly)) {
        programObject->linkLog = "incomplete non-separable program: missing required stage(s)";
        Runtime::shared().recordShaderTranslation({
            programTag, "link", "", "", "", programObject->linkLog, "", false
        });
        return false;
    }
    if (kind == ProgramKind::Unknown) {
        programObject->linkLog = "program has no supported shader stage combination";
        Runtime::shared().recordShaderTranslation({
            programTag, "link", "", "", "", programObject->linkLog, "", false
        });
        return false;
    }

    // Precompute the per-stage source hashes that get stamped onto every
    // link/vertex/fragment-stage record below. This is BAR's §4 ask #1 — the
    // diagnostic ring is bounded, and a search-back from a per-stage record to
    // its predecessor compile-stage record can fail when the ring wraps and
    // evicts the compile entry first. Carrying both hashes on every link-stage
    // record makes the mapping ring-eviction-proof.
    //
    // Empty for stages that don't exist (compute-only programs leave both
    // empty, vertex-only programs leave fragment empty, etc.).
    const std::string linkVertexHash =
        (vertexShader != nullptr) ? quickHash(vertexShader->source) : std::string();
    const std::string linkFragmentHash =
        (fragmentShader != nullptr) ? quickHash(fragmentShader->source) : std::string();

    // Phase 8X Group 4d follow-up⁴ — cache the source hashes on the program
    // object so the draw-time pipeline-build failure path (encodeTranslatedDraw
    // returning false from one of the Metal failure sites) can stamp them onto
    // the diagnostic ring without having to re-walk the attached shader list.
    // The link record path above and the failure record path below both pull
    // from the same canonical strings.
    programObject->vertexSourceHash = linkVertexHash;
    programObject->fragmentSourceHash = linkFragmentHash;

    // Assign uniform locations and seed default values.
    //
    // RC-D06: honour explicit `layout(location=N)` qualifiers from the GLSL
    // source.  CTS tests declare `layout(location=5) uniform float myUniform;`
    // and expect `glGetUniformLocation` to return 5.  The old code assigned
    // dense sequential locations starting from 0 regardless of any explicit
    // qualifier, which made those tests get -1.
    //
    // Two-pass approach:
    //   Pass 1 — assign explicit locations (those with explicitLocation >= 0).
    //            Track which locations are occupied so pass 2 can skip them.
    //   Pass 2 — assign auto-incremented locations for the rest, skipping
    //            any slot already claimed by an explicit location.
    //
    // Phase 8X Group 4d follow-up¹⁵ — if the GLSL source carried a default
    // initializer (`uniform vec4 ucolor = vec4(1.0);`), the scanner has
    // populated `uniform.defaultFloats` / `defaultInts` / `defaultUints` with
    // the parsed constant. Seed from that when present; otherwise fall back
    // to the historical zero-seed.

    // Collect the set of locations claimed by explicit layout qualifiers so
    // the auto-assignment pass can skip over them.
    std::unordered_set<GLint> reservedLocations;
    for (const auto& uniform : programObject->uniforms) {
        if (uniform.explicitLocation >= 0) {
            const GLint slots = std::max<GLint>(uniform.arraySize, 1);
            for (GLint s = 0; s < slots; ++s) {
                reservedLocations.insert(uniform.explicitLocation + s);
            }
        }
    }

    // GL_MAX_UNIFORM_LOCATIONS bounds the locations a program can assign
    // (the GL 4.6 state tables call it the number of user-assignable
    // uniform locations), and a program may use every one of them. The uniforms
    // the implementation declares in a program's source to carry state the
    // program never declared -- the compatibility rewrite's fixed-function
    // state, the draw parameters, the subroutine selectors -- therefore
    // take their locations after the program's own and are not counted
    // against the limit. Nothing is indexed by a location (values live in a
    // map keyed by it) and these uniforms are found again by name, so a
    // location at or above the limit is as good as any other for them.
    // A uniform with an explicit location is the program's own by
    // definition: the implementation never writes that qualifier. So is a
    // uniform whose name the application's own source spells, and so is
    // every uniform of a program linked from SPIR-V binaries, which no
    // source rewrite touches.
    std::vector<std::string> applicationCode;
    std::unordered_set<std::string> namesSpelledByApplication;
    for (GLuint shaderId : programObject->attachedShaders) {
        const GLShaderObject* attached =
            impl_->objects->shaders().get(shaderId);
        if (attached == nullptr || attached->source.empty()) {
            continue;
        }
        applicationCode.push_back(appgl::maskGlslComments(attached->source));
        collectImplementationNamesSpelled(applicationCode.back(),
                                          namesSpelledByApplication);
    }
    auto namedByImplementation = [&](const std::string& name) {
        return !linkedFromSpirvBinary && isImplementationUniformName(name) &&
               namesSpelledByApplication.count(name) == 0;
    };
    auto declaredByImplementation = [&](const GLProgramUniformInfo& uniform) {
        return uniform.explicitLocation < 0 &&
               namedByImplementation(uniform.name);
    };

    // Helper: take the next generated location. GL 4.6 §7.6: "The
    // generated locations will never take the location of a uniform with an
    // explicit location defined in the shader", so an array needs as many
    // consecutive free locations as it has elements, not only a free first
    // one.
    GLint nextLocation = 0;
    auto takeGeneratedLocation = [&](GLint slots) -> GLint {
        GLint first = nextLocation;
        if (!reservedLocations.empty()) {
            for (GLint s = 0; s < slots; ++s) {
                if (reservedLocations.count(first + s) != 0) {
                    first += s + 1;
                    s = -1;
                }
            }
        }
        nextLocation = first + slots;
        return first;
    };

    for (int pass = 0; pass < 2; ++pass) {
        const bool implementationPass = pass == 1;
        for (auto& uniform : programObject->uniforms) {
            if (declaredByImplementation(uniform) != implementationPass) {
                continue;
            }
            // A uniform the implementation declared is not the program's:
            // no query lists it under this name and no location the
            // application passes reaches it. The draw path keeps writing
            // it through the locations cached by name below.
            if (implementationPass) {
                uniform.implementationInternal = true;
            }
            // GL 4.6 §7.6.1: atomic counter uniforms have no uniform
            // location and cannot be used with any glUniform* function.
            // CTS `program_interface_query.atomic-counters` asserts
            // `glGetProgramResourceLocation(GL_UNIFORM, "a")` returns -1.
            if (uniform.type == GL_UNSIGNED_INT_ATOMIC_COUNTER) {
                uniform.location = -1;
            } else if (uniform.explicitLocation >= 0) {
                uniform.location = uniform.explicitLocation;
            } else {
                uniform.location = takeGeneratedLocation(
                    std::max<GLint>(uniform.arraySize, 1));
            }
        }
        if (!implementationPass) {
            // The implementation's uniforms start past every location the
            // program's own hold, the explicit ones included.
            for (const GLint reserved : reservedLocations) {
                nextLocation = std::max<GLint>(nextLocation, reserved + 1);
            }
        }
    }

    for (auto& uniform : programObject->uniforms) {
        // The location was assigned above; this pass seeds the value.
        const GLint components = glslComponentCount(uniform.type) * std::max<GLint>(uniform.arraySize, 1);
        const std::size_t componentCount = static_cast<std::size_t>(components);
        GLProgramUniformValue value;
        value.type = uniform.type;
        value.arraySize = uniform.arraySize;
        if (isImageUniformType(uniform.type)) {
            if (uniform.defaultInts.size() == componentCount) {
                value.ints = uniform.defaultInts;
            } else {
                value.ints.assign(componentCount, 0);
            }
        } else {
            switch (uniform.type) {
                case GL_INT:
                case GL_INT_VEC2:
                case GL_INT_VEC3:
                case GL_INT_VEC4:
                case GL_BOOL:
                case GL_BOOL_VEC2:
                case GL_BOOL_VEC3:
                case GL_BOOL_VEC4:
                case GL_SAMPLER_1D:
                case GL_SAMPLER_2D:
                case GL_SAMPLER_3D:
                case GL_SAMPLER_CUBE:
                case GL_SAMPLER_1D_ARRAY:
                case GL_SAMPLER_2D_ARRAY:
                case GL_SAMPLER_1D_SHADOW:
                case GL_SAMPLER_2D_SHADOW:
                case GL_SAMPLER_1D_ARRAY_SHADOW:
                case GL_SAMPLER_2D_ARRAY_SHADOW:
                case GL_SAMPLER_CUBE_SHADOW:
                case GL_SAMPLER_2D_RECT:
                case GL_SAMPLER_2D_RECT_SHADOW:
                case GL_SAMPLER_BUFFER:
                case GL_SAMPLER_2D_MULTISAMPLE:
                case GL_SAMPLER_2D_MULTISAMPLE_ARRAY:
                case GL_SAMPLER_CUBE_MAP_ARRAY:
                case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                case GL_INT_SAMPLER_1D:
                case GL_INT_SAMPLER_2D:
                case GL_INT_SAMPLER_3D:
                case GL_INT_SAMPLER_CUBE:
                case GL_INT_SAMPLER_1D_ARRAY:
                case GL_INT_SAMPLER_2D_ARRAY:
                case GL_INT_SAMPLER_2D_RECT:
                case GL_INT_SAMPLER_BUFFER:
                case GL_INT_SAMPLER_2D_MULTISAMPLE:
                case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_1D:
                case GL_UNSIGNED_INT_SAMPLER_2D:
                case GL_UNSIGNED_INT_SAMPLER_3D:
                case GL_UNSIGNED_INT_SAMPLER_CUBE:
                case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_2D_RECT:
                case GL_UNSIGNED_INT_SAMPLER_BUFFER:
                case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
                case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
                    if (uniform.defaultInts.size() == componentCount) {
                        value.ints = uniform.defaultInts;
                    } else {
                        value.ints.assign(componentCount, 0);
                    }
                    break;
                case GL_UNSIGNED_INT:
                case GL_UNSIGNED_INT_VEC2:
                case GL_UNSIGNED_INT_VEC3:
                case GL_UNSIGNED_INT_VEC4:
                    if (uniform.defaultUints.size() == componentCount) {
                        value.uints = uniform.defaultUints;
                    } else {
                        value.uints.assign(componentCount, 0u);
                    }
                    break;
                case GL_INT64_ARB: case GL_INT64_VEC2_ARB: case GL_INT64_VEC3_ARB: case GL_INT64_VEC4_ARB:
                    if (uniform.defaultInt64s.size() == componentCount) {
                        value.int64s = uniform.defaultInt64s;
                    } else {
                        value.int64s.assign(componentCount, 0);
                    }
                    break;
                case GL_UNSIGNED_INT64_ARB: case GL_UNSIGNED_INT64_VEC2_ARB:
                case GL_UNSIGNED_INT64_VEC3_ARB: case GL_UNSIGNED_INT64_VEC4_ARB:
                    if (uniform.defaultUint64s.size() == componentCount) {
                        value.uint64s = uniform.defaultUint64s;
                    } else {
                        value.uint64s.assign(componentCount, 0u);
                    }
                    break;
                case GL_DOUBLE:
                case GL_DOUBLE_VEC2:
                case GL_DOUBLE_VEC3:
                case GL_DOUBLE_VEC4:
                case GL_DOUBLE_MAT2:
                case GL_DOUBLE_MAT3:
                case GL_DOUBLE_MAT4:
                case GL_DOUBLE_MAT2x3:
                case GL_DOUBLE_MAT2x4:
                case GL_DOUBLE_MAT3x2:
                case GL_DOUBLE_MAT3x4:
                case GL_DOUBLE_MAT4x2:
                case GL_DOUBLE_MAT4x3:
                    if (uniform.defaultDoubles.size() == componentCount) {
                        // The three views are kept together: a later partial
                        // array write rebuilds the floats and transport words
                        // from `doubles`.
                        value.doubles = uniform.defaultDoubles;
                        value.floats.resize(componentCount);
                        value.df64TransportWords.resize(componentCount * 2u);
                        for (std::size_t i = 0; i < componentCount; ++i) {
                            const double d = value.doubles[i];
                            value.floats[i] = static_cast<GLfloat>(d);
                            const auto words = extensions::fp64::encodeDoubleToDf64Transport(d);
                            value.df64TransportWords[i * 2u] = words.low;
                            value.df64TransportWords[i * 2u + 1u] = words.high;
                        }
                    } else {
                        value.doubles.assign(componentCount, 0.0);
                        value.floats.assign(componentCount, 0.0f);
                        value.df64TransportWords.assign(componentCount * 2u, 0u);
                    }
                    break;
                default:
                    if (uniform.defaultFloats.size() == componentCount) {
                        value.floats = uniform.defaultFloats;
                    } else {
                        value.floats.assign(componentCount, 0.0f);
                    }
                    break;
            }
        }
        // Atomic-counter uniforms have no uniform location and no
        // entry in the `glUniform*`-addressable uniformValues map.
        if (uniform.location >= 0) {
            programObject->uniformValues[uniform.location] = std::move(value);
        }
    }

    // GL 4.6 §7.6.1 uniform location validation: verify that every
    // uniform's resolved location (and every slot it occupies for
    // array uniforms) is < GL_MAX_UNIFORM_LOCATIONS, and that no two
    // uniforms collide on the same location. CTS
    // `explicit_uniform_location.uniform-loc-negative-link-*`:
    //   - `reused1` — two uniforms declared with the same
    //     `layout(location=N)` in the same stage.
    //   - `reused2` — two uniforms declared at the same explicit
    //     location across two different stages (cross-stage
    //     collision — they have different names so
    //     `appendDeclarationsAsUniforms` does not merge them).
    //   - `max-location` — a single uniform at
    //     `location = GL_MAX_UNIFORM_LOCATIONS`; the valid range is
    //     `[0, MAX-1]`, so this must fail.
    //   - `max-num-of-locations` — an array uniform of size MAX at
    //     location 0 plus an implicit-location uniform that
    //     auto-assigns to MAX (overflowing).
    // All four must set `GL_LINK_STATUS=FALSE`.
    {
        GLint maxUnifLoc = 1024;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(GL_MAX_UNIFORM_LOCATIONS, &maxUnifLoc);
        }
        std::unordered_set<GLint> occupiedLocations;
        occupiedLocations.reserve(programObject->uniforms.size() * 2);
        for (const auto& uniform : programObject->uniforms) {
            if (uniform.location < 0) continue;  // atomic counters, etc.
            const GLint slots = std::max<GLint>(uniform.arraySize, 1);
            for (GLint s = 0; s < slots; ++s) {
                const GLint loc = uniform.location + s;
                // The limit counts the program's own locations; the
                // implementation's uniforms sit after them.
                if (loc >= maxUnifLoc && !declaredByImplementation(uniform)) {
                    programObject->linkLog = "uniform '" + uniform.name
                        + "' location " + std::to_string(loc)
                        + " exceeds GL_MAX_UNIFORM_LOCATIONS="
                        + std::to_string(maxUnifLoc);
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", programObject->linkLog, "", false
                    });
                    return false;
                }
                if (!occupiedLocations.insert(loc).second) {
                    programObject->linkLog = "uniform '" + uniform.name
                        + "' location " + std::to_string(loc)
                        + " collides with another uniform";
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", programObject->linkLog, "", false
                    });
                    return false;
                }
            }
        }
    }

    // GL 4.6 section 7.6: "A link error is generated if an attempt is made
    // to utilize more than the space available for uniform variables in a
    // shader stage", that space being the stage's
    // MAX_<stage>_UNIFORM_COMPONENTS (table 7.4). A scalar takes one
    // component, a vector or matrix one per component, an array element as
    // many as its type, a double-precision component two. Counted per
    // stage, on the stage's module: the default-block uniforms its entry
    // point reads, in whichever shader object of the stage the function
    // that reads them is defined. Built-in uniform state and the uniforms
    // the implementation declares in a program's source are not the
    // program's own and are not counted; samplers, images, atomic counters
    // and subroutine uniforms are not default-block storage. A shader
    // object given as a SPIR-V binary is not counted. The link log of a
    // module over its stage's space, or an empty string.
    auto defaultBlockOverLimitLog = [&](GLenum stage,
                                        const std::uint32_t* spirvData,
                                        std::size_t spirvWords,
                                        const char* module) -> std::string {
        if (impl_->capabilities == nullptr || spirvData == nullptr ||
            spirvWords == 0) {
            return {};
        }
        const GLenum limitPname = defaultUniformComponentLimitPnameForStage(stage);
        GLint limit = 0;
        if (limitPname == 0 ||
            !impl_->capabilities->queryInteger(limitPname, &limit) ||
            limit <= 0) {
            return {};
        }
        ShaderTranslator uniformReflector;
        const StageVariableComponents read =
            uniformReflector.reflectDefaultUniformComponents(spirvData, spirvWords);
        if (!read.valid) {
            return {};
        }
        std::uint64_t total = 0;
        for (const auto& uniform : read.variables) {
            if (namedByImplementation(uniform.name) ||
                uniform.name.compare(0, 3, "gl_") == 0) {
                continue;
            }
            total = uniform.components > UINT64_MAX - total
                ? UINT64_MAX
                : total + uniform.components;
        }
        static const bool traceUniformSpace =
            std::getenv("APPGL_TRACE_UNIFORM_SPACE") != nullptr;
        if (traceUniformSpace) {
            std::fprintf(stderr,
                "[appgl-uniform-space] program=%u stage=%s components=%llu "
                "limit=%d module=%s\n",
                program, shaderStageNameForLinkLimit(stage),
                static_cast<unsigned long long>(total), limit, module);
        }
        if (total <= static_cast<std::uint64_t>(limit)) {
            return {};
        }
        return std::string("the ") + shaderStageNameForLinkLimit(stage) +
            " shader's default-block uniforms take " +
            std::to_string(total) + " components; the stage has " +
            std::to_string(limit);
    };
    // A stage of one shader object is counted here, on that object's own
    // module. A stage of several shader objects, or of one without a module
    // of its own (a unit with no main, or one whose main calls a function
    // another unit defines), gets its module from the same-stage link below
    // and is counted on that module once it exists: a uniform read only in
    // a function of another unit takes its space there, and a module that
    // an earlier link left in one of the stage's shader objects is not
    // counted.
    std::unordered_set<GLenum> stagesCountedOnLinkedModule;
    if (impl_->capabilities != nullptr) {
        std::unordered_map<GLenum, std::size_t> sourceUnitsByStage;
        for (const GLShaderObject* unit : attachedShaderObjects) {
            if (unit != nullptr && !unit->isSpirvBinary) {
                ++sourceUnitsByStage[unit->stage];
            }
        }
        for (const GLShaderObject* unit : attachedShaderObjects) {
            if (unit == nullptr || unit->isSpirvBinary) {
                continue;
            }
            if (unit->spirv.empty() || sourceUnitsByStage[unit->stage] > 1) {
                stagesCountedOnLinkedModule.insert(unit->stage);
                continue;
            }
            std::string overLimit = defaultBlockOverLimitLog(
                unit->stage, unit->spirv.data(), unit->spirv.size(), "own");
            if (!overLimit.empty()) {
                programObject->linkLog = std::move(overLimit);
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                restorePriorExecutableForFailedRelink();
                return false;
            }
        }
    }

    // GL 4.2 §7.6: for any sampler or image uniform declared with
    // `layout(binding = N)` in the GLSL source, seed its integer value
    // to N. Subsequent glUniform1i calls override this. For arrays,
    // element i gets N+i (spec says consecutive binding points).
    // Populated after the main uniform-init loop so all uniformValues
    // entries exist and we only need to overwrite the opaque integer values.
    // Harmless on programs with no explicit bindings — the map is empty.
    auto seedExplicitOpaqueUniformValues =
        [&](const std::unordered_map<std::string, GLuint>& explicitBindings) {
        for (const auto& uinfo : programObject->uniforms) {
            auto it = explicitBindings.find(uinfo.name);
            if (it == explicitBindings.end()) continue;
            auto valIt = programObject->uniformValues.find(uinfo.location);
            if (valIt == programObject->uniformValues.end()) continue;
            auto& v = valIt->second;
            if (v.ints.empty()) continue;
            const GLint arraySize = std::max<GLint>(uinfo.arraySize, 1);
            v.ints.assign(static_cast<std::size_t>(arraySize), 0);
            for (GLint i = 0; i < arraySize; ++i) {
                v.ints[static_cast<std::size_t>(i)] =
                    static_cast<GLint>(it->second) + i;
            }
        }
    };
    if (!programObject->samplerExplicitBindings.empty()) {
        seedExplicitOpaqueUniformValues(programObject->samplerExplicitBindings);
    }
    if (!programObject->imageExplicitBindings.empty()) {
        seedExplicitOpaqueUniformValues(programObject->imageExplicitBindings);
    }

    // Cache synthesized fixed-function matrix uniform locations. The
    // compat-shader rewriter (CompatShaderRewrite.h) prepends `appgl_*`
    // uniform declarations into the rewritten source for every legacy
    // matrix identifier referenced by the original compat-profile
    // shader. Most synthesized uniforms flow through the scanner above;
    // FragmentOnly compatibility synthesis below can also introduce a
    // vertex-stage matrix uniform that only appears after SPIRV-Cross
    // reflection supplementing, so keep this refreshable.
    auto refreshSynthesizedUniformLocations = [&]() {
        namespace SUN = appgl::SynthesizedUniformNames;
        auto findLocByName = [&](const char* name) -> GLint {
            for (const auto& u : programObject->uniforms) {
                if (u.name == name) {
                    return u.location;
                }
            }
            return -1;
        };
        // gl_TextureMatrix expands to `appgl_TextureMatrix[8]`; the
        // scanner records the array under its base name with arraySize
        // populated, so the lookup matches the bare base name.
        programObject->synthesizedMatrixSlots = GLSynthesizedMatrixSlots{};
        programObject->synthesizedMatrixSlots.modelView =
            findLocByName(SUN::kModelViewMatrix);
        programObject->synthesizedMatrixSlots.projection =
            findLocByName(SUN::kProjectionMatrix);
        programObject->synthesizedMatrixSlots.modelViewProjection =
            findLocByName(SUN::kModelViewProjectionMatrix);
        programObject->synthesizedMatrixSlots.modelViewInverse =
            findLocByName(SUN::kModelViewMatrixInverse);
        programObject->synthesizedMatrixSlots.projectionInverse =
            findLocByName(SUN::kProjectionMatrixInverse);
        programObject->synthesizedMatrixSlots.modelViewProjectionInverse =
            findLocByName(SUN::kModelViewProjectionMatrixInverse);
        programObject->synthesizedMatrixSlots.normal =
            findLocByName(SUN::kNormalMatrix);
        programObject->synthesizedMatrixSlots.texture =
            findLocByName(SUN::kTextureMatrix);
        programObject->synthesizedMatrixSlots.textureEnvColor =
            findLocByName(SUN::kTextureEnvColor);
        programObject->synthesizedMatrixSlots.lightModelAmbient =
            findLocByName(SUN::kLightModelAmbient);
        programObject->synthesizedMatrixSlots.fogColor =
            findLocByName(SUN::kFogColor);
        programObject->synthesizedMatrixSlots.fogDensity =
            findLocByName(SUN::kFogDensity);
        programObject->synthesizedMatrixSlots.fogStart =
            findLocByName(SUN::kFogStart);
        programObject->synthesizedMatrixSlots.fogEnd =
            findLocByName(SUN::kFogEnd);
        programObject->synthesizedMatrixSlots.fogScale =
            findLocByName(SUN::kFogScale);
        programObject->synthesizedMatrixSlots.legacyClipPlanes =
            findLocByName(SUN::kLegacyClipPlanes);
        programObject->synthesizedMatrixSlots.legacyClipPlanesEnabled =
            findLocByName(SUN::kLegacyClipPlanesEnabled);
        programObject->synthesizedMatrixSlots.vertexProgramTwoSide =
            findLocByName(SUN::kVertexProgramTwoSide);
        programObject->synthesizedMatrixSlots.clampVertexColor =
            findLocByName(SUN::kClampVertexColor);
        programObject->synthesizedMatrixSlots.depthRangeNear =
            findLocByName(SUN::kDepthRangeNear);
        programObject->synthesizedMatrixSlots.depthRangeFar =
            findLocByName(SUN::kDepthRangeFar);
        programObject->synthesizedMatrixSlots.depthRangeDiff =
            findLocByName(SUN::kDepthRangeDiff);
        programObject->synthesizedMatrixSlots.normalScale =
            findLocByName(SUN::kNormalScale);
        {
            // Fixed-function aggregate surfaces (P4). Names mirror the
            // declarations appendFixedFunctionAggregateBridges emits.
            auto& slots = programObject->synthesizedMatrixSlots;
            slots.textureMatrixTranspose =
                findLocByName("appgl_TextureMatrixTranspose");
            slots.textureMatrixInverse =
                findLocByName("appgl_TextureMatrixInverse");
            slots.textureMatrixInverseTranspose =
                findLocByName("appgl_TextureMatrixInverseTranspose");
            static const char* kMaterialMembers[5] = {
                "Ambient", "Diffuse", "Specular", "Emission", "Shininess"};
            char nameBuf[96];
            for (int m = 0; m < 5; ++m) {
                std::snprintf(nameBuf, sizeof(nameBuf),
                              "appgl_FrontMaterial%s", kMaterialMembers[m]);
                slots.frontMaterial[static_cast<std::size_t>(m)] =
                    findLocByName(nameBuf);
                std::snprintf(nameBuf, sizeof(nameBuf),
                              "appgl_BackMaterial%s", kMaterialMembers[m]);
                slots.backMaterial[static_cast<std::size_t>(m)] =
                    findLocByName(nameBuf);
            }
            slots.frontLightModelProductSceneColor =
                findLocByName("appgl_FrontLightModelProductSceneColor");
            slots.backLightModelProductSceneColor =
                findLocByName("appgl_BackLightModelProductSceneColor");
            static const char* kProductMembers[3] = {
                "Ambient", "Diffuse", "Specular"};
            for (int m = 0; m < 3; ++m) {
                std::snprintf(nameBuf, sizeof(nameBuf),
                              "appgl_FrontLightProduct%s",
                              kProductMembers[m]);
                slots.frontLightProduct[static_cast<std::size_t>(m)] =
                    findLocByName(nameBuf);
                std::snprintf(nameBuf, sizeof(nameBuf),
                              "appgl_BackLightProduct%s",
                              kProductMembers[m]);
                slots.backLightProduct[static_cast<std::size_t>(m)] =
                    findLocByName(nameBuf);
            }
            static const char* kPointMembers[7] = {
                "Size", "SizeMin", "SizeMax", "FadeThresholdSize",
                "DistanceConstantAttenuation", "DistanceLinearAttenuation",
                "DistanceQuadraticAttenuation"};
            for (int m = 0; m < 7; ++m) {
                std::snprintf(nameBuf, sizeof(nameBuf), "appgl_Point%s",
                              kPointMembers[m]);
                slots.pointParameters[static_cast<std::size_t>(m)] =
                    findLocByName(nameBuf);
            }
            static const char* kCoordSuffix[4] = {"S", "T", "R", "Q"};
            for (int c = 0; c < 4; ++c) {
                std::snprintf(nameBuf, sizeof(nameBuf), "appgl_EyePlane%s",
                              kCoordSuffix[c]);
                slots.eyePlanes[static_cast<std::size_t>(c)] =
                    findLocByName(nameBuf);
                std::snprintf(nameBuf, sizeof(nameBuf), "appgl_ObjectPlane%s",
                              kCoordSuffix[c]);
                slots.objectPlanes[static_cast<std::size_t>(c)] =
                    findLocByName(nameBuf);
            }
            static const char* kLightFields[12] = {
                "Ambient", "Diffuse", "Specular", "Position", "HalfVector",
                "SpotDirection", "SpotExponent", "SpotCutoff",
                "SpotCosCutoff", "ConstantAttenuation", "LinearAttenuation",
                "QuadraticAttenuation"};
            for (int f = 0; f < 12; ++f) {
                std::snprintf(nameBuf, sizeof(nameBuf),
                              "appgl_LightSource%s", kLightFields[f]);
                slots.lightSourceFields[static_cast<std::size_t>(f)] =
                    findLocByName(nameBuf);
            }
        }
        programObject->shaderDrawIDUniformLocation =
            findLocByName("_appgl_DrawID");
        programObject->shaderBaseVertexUniformLocation =
            findLocByName("_appgl_BaseVertex");
        programObject->shaderBaseInstanceUniformLocation =
            findLocByName("_appgl_BaseInstance");
    };
    refreshSynthesizedUniformLocations();

    // ─── F58-b / F39-B: transform feedback layout declared in the shader ─
    // GL 4.6 §11.1.2.1 + ARB_enhanced_layouts: when the xfb stage's
    // outputs carry xfb_buffer / xfb_offset / xfb_stride qualifiers
    // (SPIR-V ExecutionMode Xfb with XfbBuffer / Offset / XfbStride
    // decorations), the captured set and its layout come from the shader,
    // the glTransformFeedbackVaryings list is ignored and the buffer mode
    // is INTERLEAVED_ATTRIBS. The API list is set aside so a relink with a
    // shader that drops the qualifiers uses it again.
    if (programObject->tfLayoutFromShader) {
        programObject->transformFeedbackVaryingNames =
            programObject->tfApiVaryingNames;
        programObject->transformFeedbackBufferMode =
            programObject->tfApiBufferMode;
        programObject->tfLayoutFromShader = false;
    }
    programObject->tfShaderCaptures.clear();
    {
        const GLShaderObject* xfbLayoutStage = geometryShader
            ? geometryShader
            : (tessEvalShader ? tessEvalShader : vertexShader);
        if (xfbLayoutStage != nullptr && !xfbLayoutStage->spirv.empty()) {
            const std::string* xfbEntryPoint =
                xfbLayoutStage->spirvEntryPoint.empty()
                    ? nullptr : &xfbLayoutStage->spirvEntryPoint;
            const appgl::XfbShaderLayout shaderXfb =
                appgl::gatherXfbShaderLayout(
                    xfbLayoutStage->spirv.data(),
                    xfbLayoutStage->spirv.size(), xfbEntryPoint,
                    &xfbLayoutStage->spirvSpecializationConstants);
            if (shaderXfb.present && !shaderXfb.captures.empty()) {
                programObject->tfApiVaryingNames =
                    programObject->transformFeedbackVaryingNames;
                programObject->tfApiBufferMode =
                    programObject->transformFeedbackBufferMode;
                programObject->tfLayoutFromShader = true;
                programObject->transformFeedbackBufferMode =
                    GL_INTERLEAVED_ATTRIBS;
                programObject->transformFeedbackVaryingNames.clear();
                // ARB_gl_spirv: a binary module's resources have no
                // names (OpName is debug data) — empty strings, length 1.
                const bool blankNames = xfbLayoutStage->isSpirvBinary;
                for (const auto& c : shaderXfb.captures) {
                    GLTransformFeedbackShaderCapture cap;
                    cap.name = blankNames ? std::string() : c.name;
                    cap.type = c.glType;
                    cap.arraySize = static_cast<GLint>(c.arraySize);
                    cap.isArray = c.isArray;
                    cap.buffer = c.buffer;
                    cap.offset = c.offset;
                    cap.stride = c.stride;
                    cap.location = c.location;
                    cap.varId = c.varId;
                    cap.memberIndex = c.memberIndex;
                    cap.scalarOffset = c.scalarOffset;
                    cap.scalarCount = c.scalarCount;
                    cap.scalarBytes = c.scalarBytes;
                    cap.baseType = c.baseType;
                    programObject->transformFeedbackVaryingNames.push_back(
                        cap.name);
                    programObject->tfShaderCaptures.push_back(std::move(cap));
                }
            }
        }
    }

    // ─── Transform feedback link-time validation ───────────────────────
    // GL 4.6 §11.1.2.1: the linker must reject programs whose transform
    // feedback configuration is invalid. The four cases the CTS
    // linking_errors_test expects:
    //   1) TF varyings specified but no vertex/geometry shader present.
    //   2) A TF varying name doesn't match any output of the last
    //      vertex-processing stage.
    //   3) The same output variable is captured more than once in
    //      SEPARATE_ATTRIBS mode (or in INTERLEAVED_ATTRIBS w/o
    //      gl_NextBuffer separation).
    //   4) Total component count exceeds the implementation limit.
    if (programObject->tfLayoutFromShader) {
        // Shader-declared layout: the TRANSFORM_FEEDBACK_VARYING table
        // lists the captured leaves buffer-major / offset-ascending (no
        // gl_NextBuffer or gl_SkipComponents entries) and the
        // TRANSFORM_FEEDBACK_BUFFER table has one entry per used buffer,
        // carrying its binding, stride and member indices.
        programObject->resourceTransformFeedbackVaryings.clear();
        programObject->resourceTransformFeedbackBuffers.clear();
        std::vector<std::uint32_t> tfBufferOrder;
        for (const auto& cap : programObject->tfShaderCaptures) {
            if (std::find(tfBufferOrder.begin(), tfBufferOrder.end(),
                          cap.buffer) == tfBufferOrder.end()) {
                tfBufferOrder.push_back(cap.buffer);
            }
        }
        for (std::uint32_t b : tfBufferOrder) {
            GLProgramResourceEntry bufEntry;
            bufEntry.type = GL_NONE;
            bufEntry.binding = static_cast<GLint>(b);
            programObject->resourceTransformFeedbackBuffers.push_back(
                std::move(bufEntry));
        }
        for (std::size_t i = 0; i < programObject->tfShaderCaptures.size();
             ++i) {
            const auto& cap = programObject->tfShaderCaptures[i];
            GLProgramResourceEntry entry;
            entry.name = cap.name;
            entry.type = cap.type;
            entry.arraySize = cap.arraySize;
            entry.isArray = cap.isArray;
            entry.offset = static_cast<GLint>(cap.offset);
            entry.tfSourceName = cap.name;
            entry.tfComponentOffset = static_cast<GLint>(cap.scalarOffset);
            entry.tfComponentCount = static_cast<GLint>(cap.scalarCount);
            const std::size_t bufIndex = static_cast<std::size_t>(
                std::find(tfBufferOrder.begin(), tfBufferOrder.end(),
                          cap.buffer) - tfBufferOrder.begin());
            entry.tfBufferIndex = static_cast<GLint>(bufIndex);
            entry.tfBufferStride = static_cast<GLint>(cap.stride);
            auto& bufEntry =
                programObject->resourceTransformFeedbackBuffers[bufIndex];
            bufEntry.activeVariables.push_back(static_cast<GLint>(i));
            bufEntry.tfBufferStride = static_cast<GLint>(cap.stride);
            programObject->resourceTransformFeedbackVaryings.push_back(
                std::move(entry));
        }
    } else if (!programObject->transformFeedbackVaryingNames.empty()) {
        // (1) No vertex-processing stage.
        // The "last vertex-processing stage" determines the capturable outputs:
        //   GS > TES > VS (in priority order).
        // For SEPARABLE programs, a TCS-only stage is a valid last-
        // vertex-processing stage — the program pipeline at bind time
        // determines the downstream chain. GL 4.6 §11.1.2.1 permits
        // capturing TCS outputs when a separable TCS program is the
        // final vertex stage in the pipeline. CTS
        // `tessellation_shader.single.xfb_captures_data_from_correct_
        // stage` builds four separable programs (one per
        // VS/TCS/TES/GS stage) with TF varyings and expects each to
        // link. Previous behaviour rejected TCS-only at link time
        // because xfbStage was null.
        const GLShaderObject* xfbStage = geometryShader
            ? geometryShader
            : (tessEvalShader ? tessEvalShader
                              : (vertexShader ? vertexShader
                                              : (programObject->separable ? tessControlShader : nullptr)));
        const std::vector<GLShaderObject*>* xfbStageObjects = geometryShader
            ? &geometryShaderObjects
            : (tessEvalShader ? &tessEvalShaderObjects
                              : (vertexShader ? &vertexShaderObjects
                                              : (programObject->separable
                                                     ? &tessControlShaderObjects
                                                     : nullptr)));
        if (xfbStage == nullptr) {
            programObject->linkLog = "transform feedback varyings specified but no vertex/geometry shader";
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }

        // Build lookup of outputs from the last vertex-processing stage.
        // Track both type and array-size so TF varyings that capture a
        // whole array (`out float b[2]` captured by varying name "b")
        // can report GL_ARRAY_SIZE correctly, and array-element captures
        // (`b[0]` / `b[1]`) can strip the subscript, validate the index,
        // and report size 1. CTS
        // `program_interface_query.transform-feedback-types` asserts
        // both shapes.
        struct OutputInfo {
            GLenum type = 0;
            GLint arraySize = 1;
            bool isArray = false;
            std::string tfSourceName;
            GLint tfComponentOffset = 0;
            GLint tfComponentCount = 0;
            // Full outer-to-inner shape when the output was declared as an
            // array of arrays (`out vec4 v[2][15]`). `arraySize` keeps the
            // GL query meaning — the OUTERMOST dimension only — so the flat
            // element count needed to resolve a `v[i][j]` capture has to be
            // recomputed from this. Empty for non-arrays and for plain
            // one-dimensional arrays, where `arraySize` is already the
            // element count.
            std::vector<GLint> arrayDimensions;
        };
        // Helper: component count for a GL type.
        auto glTypeComponents = [](GLenum t) -> GLsizei {
            switch (t) {
                case GL_FLOAT: case GL_INT: case GL_UNSIGNED_INT: case GL_BOOL:
                case GL_DOUBLE:
                    return 1;
                case GL_FLOAT_VEC2: case GL_INT_VEC2: case GL_UNSIGNED_INT_VEC2:
                case GL_BOOL_VEC2: case GL_DOUBLE_VEC2:
                case GL_INT64_VEC2_ARB: case GL_UNSIGNED_INT64_VEC2_ARB:
                    return 2;
                case GL_FLOAT_VEC3: case GL_INT_VEC3: case GL_UNSIGNED_INT_VEC3:
                case GL_BOOL_VEC3: case GL_DOUBLE_VEC3:
                case GL_INT64_VEC3_ARB: case GL_UNSIGNED_INT64_VEC3_ARB:
                    return 3;
                case GL_FLOAT_VEC4: case GL_INT_VEC4: case GL_UNSIGNED_INT_VEC4:
                case GL_BOOL_VEC4: case GL_DOUBLE_VEC4:
                case GL_INT64_VEC4_ARB: case GL_UNSIGNED_INT64_VEC4_ARB:
                    return 4;
                case GL_FLOAT_MAT2: case GL_DOUBLE_MAT2:   return 4;
                case GL_FLOAT_MAT3: case GL_DOUBLE_MAT3:   return 9;
                case GL_FLOAT_MAT4: case GL_DOUBLE_MAT4:   return 16;
                case GL_FLOAT_MAT2x3: case GL_DOUBLE_MAT2x3: return 6;
                case GL_FLOAT_MAT2x4: case GL_DOUBLE_MAT2x4: return 8;
                case GL_FLOAT_MAT3x2: case GL_DOUBLE_MAT3x2: return 6;
                case GL_FLOAT_MAT3x4: case GL_DOUBLE_MAT3x4: return 12;
                case GL_FLOAT_MAT4x2: case GL_DOUBLE_MAT4x2: return 8;
                case GL_FLOAT_MAT4x3: case GL_DOUBLE_MAT4x3: return 12;
                default: return 1;
            }
        };
        auto makeOutputInfo = [&](GLenum type, GLint arraySize, bool isArray,
                                  std::string sourceName, GLint componentOffset,
                                  GLint componentCount) {
            OutputInfo info;
            info.type = type;
            info.arraySize = arraySize > 0 ? arraySize : 1;
            info.isArray = isArray;
            info.tfSourceName = std::move(sourceName);
            info.tfComponentOffset = componentOffset;
            info.tfComponentCount = componentCount;
            return info;
        };
        std::unordered_map<std::string, OutputInfo> outputTypeMap;
        if (xfbStageObjects != nullptr) {
            for (const GLShaderObject* stageObject : *xfbStageObjects) {
                if (stageObject == nullptr) {
                    continue;
                }
                for (const auto& decl : stageObject->declaredOutputs) {
                    if (decl.type == 0) {
                        continue;
                    }
                    const GLint arraySize = decl.arraySize > 0
                        ? decl.arraySize : 1;
                    OutputInfo info = makeOutputInfo(
                        decl.type, arraySize, decl.isArray, decl.name, 0,
                        glTypeComponents(decl.type) * arraySize);
                    if (decl.arrayDimensions.size() > 1) {
                        info.arrayDimensions = decl.arrayDimensions;
                        // An array of arrays occupies the product of every
                        // dimension, not just the outermost one, and the
                        // whole thing is what the stage writes out.
                        GLint flatElems = 1;
                        bool dimsKnown = true;
                        for (GLint dim : decl.arrayDimensions) {
                            if (dim <= 0) { dimsKnown = false; break; }
                            flatElems *= dim;
                        }
                        if (dimsKnown) {
                            info.tfComponentCount =
                                glTypeComponents(decl.type) * flatElems;
                        }
                    }
                    outputTypeMap[decl.name] = std::move(info);
                }
            }
        }
        // Built-in outputs that are always available for capture.
        outputTypeMap["gl_Position"] = makeOutputInfo(
            GL_FLOAT_VEC4, 1, false, "gl_Position", 0, 4);
        outputTypeMap["gl_PointSize"] = makeOutputInfo(
            GL_FLOAT, 1, false, "gl_PointSize", 0, 1);
        outputTypeMap["gl_ClipDistance"] = makeOutputInfo(
            GL_FLOAT, 1, false, "gl_ClipDistance", 0, 1);
        if (xfbStage->stage == GL_GEOMETRY_SHADER) {
            outputTypeMap["gl_Layer"] = makeOutputInfo(
                GL_INT, 1, false, "gl_Layer", 0, 1);
            outputTypeMap["gl_PrimitiveID"] = makeOutputInfo(
                GL_INT, 1, false, "gl_PrimitiveID", 0, 1);
            outputTypeMap["gl_ViewportIndex"] = makeOutputInfo(
                GL_INT, 1, false, "gl_ViewportIndex", 0, 1);
        }

        // GL 4.6 §11.1.2.1 — TFB varyings inside named interface blocks
        // are referenced through the API with block names, not instance
        // names; blocks declared as arrays require an explicit block
        // index. Struct leaves are captured by spelling the full path
        // (`v[0].e[1].a`) rather than the whole aggregate. Build synthetic
        // lookup entries for those leaves and record the flat scalar slice
        // that draw-time transform feedback needs to pack.
        {
            std::string combinedStageSource;
            if (xfbStageObjects != nullptr) {
                for (const GLShaderObject* stageObject : *xfbStageObjects) {
                    if (stageObject == nullptr) {
                        continue;
                    }
                    combinedStageSource += stageObject->source;
                    combinedStageSource.push_back('\n');
                }
            }
            const std::string& src = combinedStageSource.empty()
                ? xfbStage->source : combinedStageSource;
            auto typeFromKeyword = [](const std::string& k) -> GLenum {
                if (k == "float") return GL_FLOAT;
                if (k == "vec2")  return GL_FLOAT_VEC2;
                if (k == "vec3")  return GL_FLOAT_VEC3;
                if (k == "vec4")  return GL_FLOAT_VEC4;
                if (k == "int")   return GL_INT;
                if (k == "ivec2") return GL_INT_VEC2;
                if (k == "ivec3") return GL_INT_VEC3;
                if (k == "ivec4") return GL_INT_VEC4;
                if (k == "uint")  return GL_UNSIGNED_INT;
                if (k == "uvec2") return GL_UNSIGNED_INT_VEC2;
                if (k == "uvec3") return GL_UNSIGNED_INT_VEC3;
                if (k == "uvec4") return GL_UNSIGNED_INT_VEC4;
                if (k == "double") return GL_DOUBLE;
                if (k == "dvec2") return GL_DOUBLE_VEC2;
                if (k == "dvec3") return GL_DOUBLE_VEC3;
                if (k == "dvec4") return GL_DOUBLE_VEC4;
                if (k == "int64_t") return GL_INT64_ARB;
                if (k == "i64vec2") return GL_INT64_VEC2_ARB;
                if (k == "i64vec3") return GL_INT64_VEC3_ARB;
                if (k == "i64vec4") return GL_INT64_VEC4_ARB;
                if (k == "uint64_t") return GL_UNSIGNED_INT64_ARB;
                if (k == "u64vec2") return GL_UNSIGNED_INT64_VEC2_ARB;
                if (k == "u64vec3") return GL_UNSIGNED_INT64_VEC3_ARB;
                if (k == "u64vec4") return GL_UNSIGNED_INT64_VEC4_ARB;
                if (k == "mat2" || k == "mat2x2") return GL_FLOAT_MAT2;
                if (k == "mat3" || k == "mat3x3") return GL_FLOAT_MAT3;
                if (k == "mat4" || k == "mat4x4") return GL_FLOAT_MAT4;
                if (k == "mat2x3") return GL_FLOAT_MAT2x3;
                if (k == "mat2x4") return GL_FLOAT_MAT2x4;
                if (k == "mat3x2") return GL_FLOAT_MAT3x2;
                if (k == "mat3x4") return GL_FLOAT_MAT3x4;
                if (k == "mat4x2") return GL_FLOAT_MAT4x2;
                if (k == "mat4x3") return GL_FLOAT_MAT4x3;
                if (k == "dmat2" || k == "dmat2x2") return GL_DOUBLE_MAT2;
                if (k == "dmat3" || k == "dmat3x3") return GL_DOUBLE_MAT3;
                if (k == "dmat4" || k == "dmat4x4") return GL_DOUBLE_MAT4;
                if (k == "dmat2x3") return GL_DOUBLE_MAT2x3;
                if (k == "dmat2x4") return GL_DOUBLE_MAT2x4;
                if (k == "dmat3x2") return GL_DOUBLE_MAT3x2;
                if (k == "dmat3x4") return GL_DOUBLE_MAT3x4;
                if (k == "dmat4x2") return GL_DOUBLE_MAT4x2;
                if (k == "dmat4x3") return GL_DOUBLE_MAT4x3;
                return 0;
            };
            auto isIdent = [](const std::string& tok) {
                return !tok.empty() &&
                    (std::isalpha(static_cast<unsigned char>(tok[0])) ||
                     tok[0] == '_');
            };
            auto isQualifier = [](const std::string& tok) {
                return tok == "flat" || tok == "smooth" ||
                       tok == "noperspective" || tok == "centroid" ||
                       tok == "sample" || tok == "invariant" ||
                       tok == "highp" || tok == "mediump" || tok == "lowp" ||
                       tok == "patch" || tok == "precise" || tok == "readonly" ||
                       tok == "writeonly" || tok == "coherent" ||
                       tok == "volatile" || tok == "restrict";
            };
            auto parsePositiveInt = [](const std::string& tok, GLint& value) {
                if (tok.empty()) return false;
                for (char c : tok) {
                    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
                }
                value = static_cast<GLint>(std::strtol(tok.c_str(), nullptr, 10));
                return value > 0;
            };
            std::vector<std::string> toks;
            toks.reserve(src.size() / 4);
            for (std::size_t i = 0; i < src.size();) {
                const unsigned char c = static_cast<unsigned char>(src[i]);
                if (std::isspace(c)) { ++i; continue; }
                if (std::isalpha(c) || src[i] == '_') {
                    std::size_t j = i + 1;
                    while (j < src.size()) {
                        const unsigned char d = static_cast<unsigned char>(src[j]);
                        if (!std::isalnum(d) && src[j] != '_') break;
                        ++j;
                    }
                    toks.emplace_back(src, i, j - i);
                    i = j;
                    continue;
                }
                if (std::isdigit(c)) {
                    std::size_t j = i + 1;
                    while (j < src.size() &&
                           std::isdigit(static_cast<unsigned char>(src[j]))) {
                        ++j;
                    }
                    toks.emplace_back(src, i, j - i);
                    i = j;
                    continue;
                }
                if (src[i] == '/' && i + 1 < src.size() && src[i + 1] == '/') {
                    while (i < src.size() && src[i] != '\n') ++i;
                    continue;
                }
                if (src[i] == '/' && i + 1 < src.size() && src[i + 1] == '*') {
                    i += 2;
                    while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) ++i;
                    i = std::min<std::size_t>(src.size(), i + 2);
                    continue;
                }
                toks.emplace_back(1, src[i]);
                ++i;
            }

            struct TfMemberSpec {
                std::string name;
                std::string typeName;
                GLenum glType = 0;
                GLint arraySize = 1;
                bool isArray = false;
            };
            struct TfStructSpec {
                std::vector<TfMemberSpec> members;
                GLint componentCount = 0;
            };
            std::unordered_map<std::string, TfStructSpec> structDefs;

            std::function<GLint(const TfMemberSpec&)> typeComponentCount =
                [&](const TfMemberSpec& spec) -> GLint {
                    const GLint arraySize = spec.isArray
                        ? std::max<GLint>(1, spec.arraySize) : 1;
                    if (spec.glType != 0) {
                        return glTypeComponents(spec.glType) * arraySize;
                    }
                    auto sIt = structDefs.find(spec.typeName);
                    if (sIt == structDefs.end()) {
                        return 0;
                    }
                    return sIt->second.componentCount * arraySize;
                };
            auto parseArraySuffix = [&](std::size_t& i, std::size_t end,
                                        TfMemberSpec& spec) {
                if (i + 2 >= end || toks[i] != "[") return;
                GLint parsed = 1;
                if (parsePositiveInt(toks[i + 1], parsed) && toks[i + 2] == "]") {
                    spec.arraySize *= parsed;
                    spec.isArray = true;
                    i += 3;
                }
            };
            auto parseTypeSpec = [&](std::size_t& i, std::size_t end,
                                     TfMemberSpec& spec) -> bool {
                while (i < end && isQualifier(toks[i])) ++i;
                if (i >= end || !isIdent(toks[i])) return false;
                spec = TfMemberSpec{};
                spec.typeName = toks[i++];
                spec.glType = typeFromKeyword(spec.typeName);
                if (spec.glType == 0 && structDefs.count(spec.typeName) == 0) {
                    return false;
                }
                parseArraySuffix(i, end, spec);
                return true;
            };
            auto parseMemberDecls = [&](std::size_t begin, std::size_t end,
                                        std::vector<TfMemberSpec>& outMembers) {
                std::size_t p = begin;
                while (p < end) {
                    std::size_t semi = p;
                    while (semi < end && toks[semi] != ";") ++semi;
                    std::size_t q = p;
                    TfMemberSpec baseSpec;
                    if (parseTypeSpec(q, semi, baseSpec)) {
                        while (q < semi) {
                            if (!isIdent(toks[q])) { ++q; continue; }
                            TfMemberSpec member = baseSpec;
                            member.name = toks[q++];
                            parseArraySuffix(q, semi, member);
                            if (!member.name.empty()) {
                                outMembers.push_back(std::move(member));
                            }
                            if (q < semi && toks[q] == ",") ++q;
                        }
                    }
                    p = semi + (semi < end ? 1 : 0);
                }
            };

            for (std::size_t i = 0; i + 3 < toks.size(); ++i) {
                if (toks[i] != "struct" || !isIdent(toks[i + 1]) ||
                    toks[i + 2] != "{") {
                    continue;
                }
                std::size_t p = i + 3;
                int depth = 1;
                while (p < toks.size() && depth > 0) {
                    if (toks[p] == "{") ++depth;
                    else if (toks[p] == "}") --depth;
                    ++p;
                }
                if (depth != 0) continue;
                const std::size_t bodyEnd = p - 1;
                TfStructSpec spec;
                parseMemberDecls(i + 3, bodyEnd, spec.members);
                for (const auto& member : spec.members) {
                    spec.componentCount += typeComponentCount(member);
                }
                if (!spec.members.empty() && spec.componentCount > 0) {
                    structDefs[toks[i + 1]] = std::move(spec);
                }
                i = p;
            }

            std::function<void(const std::string&, const TfMemberSpec&,
                               const std::string&, GLint)> addFlattened;
            addFlattened = [&](const std::string& publicName,
                               const TfMemberSpec& spec,
                               const std::string& sourceName,
                               GLint componentOffset) {
                const GLint arraySize = spec.isArray
                    ? std::max<GLint>(1, spec.arraySize) : 1;
                if (spec.glType != 0) {
                    const GLint elemComponents = glTypeComponents(spec.glType);
                    outputTypeMap[publicName] = makeOutputInfo(
                        spec.glType, arraySize, spec.isArray, sourceName,
                        componentOffset, elemComponents * arraySize);
                    if (spec.isArray) {
                        for (GLint elem = 0; elem < arraySize; ++elem) {
                            outputTypeMap[publicName + "[" + std::to_string(elem) + "]"] =
                                makeOutputInfo(spec.glType, 1, false, sourceName,
                                               componentOffset + elem * elemComponents,
                                               elemComponents);
                        }
                    }
                    return;
                }
                auto sIt = structDefs.find(spec.typeName);
                if (sIt == structDefs.end()) return;
                const GLint structComponents = sIt->second.componentCount;
                auto addStructMembers = [&](const std::string& prefix,
                                            GLint baseOffset) {
                    GLint cursor = baseOffset;
                    for (const auto& member : sIt->second.members) {
                        addFlattened(prefix + "." + member.name, member,
                                     sourceName, cursor);
                        cursor += typeComponentCount(member);
                    }
                };
                if (spec.isArray) {
                    for (GLint elem = 0; elem < arraySize; ++elem) {
                        addStructMembers(publicName + "[" + std::to_string(elem) + "]",
                                         componentOffset + elem * structComponents);
                    }
                } else {
                    addStructMembers(publicName, componentOffset);
                }
            };
            auto addOutputDecl = [&](const std::string& publicName,
                                     const TfMemberSpec& spec,
                                     const std::string& sourceName) {
                if (publicName.empty() || sourceName.empty()) return;
                addFlattened(publicName, spec, sourceName, 0);
            };

            std::string macroBlockName;
            std::string macroInstanceName;
            for (std::size_t i = 0; i + 4 < toks.size(); ++i) {
                if (toks[i] != "DECLARE_VARYING" || toks[i + 1] != "(" ||
                    toks[i + 2] != "DIR") {
                    continue;
                }
                std::size_t p = i + 2;
                int depth = 1;
                while (p < toks.size() && depth > 0) {
                    if (toks[p] == "(") ++depth;
                    else if (toks[p] == ")") --depth;
                    ++p;
                }
                for (std::size_t q = p; q + 2 < toks.size() && q < p + 24; ++q) {
                    if (toks[q] == "DIR" && isIdent(toks[q + 1]) &&
                        toks[q + 2] == "{") {
                        macroBlockName = toks[q + 1];
                        std::size_t r = q + 3;
                        int braceDepth = 1;
                        while (r < toks.size() && braceDepth > 0) {
                            if (toks[r] == "{") ++braceDepth;
                            else if (toks[r] == "}") --braceDepth;
                            ++r;
                        }
                        if (r < toks.size() && isIdent(toks[r])) {
                            macroInstanceName = toks[r];
                        }
                        break;
                    }
                }
            }

            auto parseDeclareVaryingCall = [&](std::size_t i, std::size_t& endOut) {
                endOut = i + 1;
                if (i + 1 >= toks.size() || toks[i + 1] != "(") return;
                std::array<std::vector<std::string>, 3> args;
                std::size_t arg = 0;
                int depth = 0;
                std::size_t p = i + 1;
                for (; p < toks.size(); ++p) {
                    if (toks[p] == "(") {
                        if (depth++ > 0 && arg < args.size()) args[arg].push_back(toks[p]);
                    } else if (toks[p] == ")") {
                        if (--depth == 0) { ++p; break; }
                        if (arg < args.size()) args[arg].push_back(toks[p]);
                    } else if (toks[p] == "," && depth == 1) {
                        if (arg + 1 < args.size()) ++arg;
                    } else if (arg < args.size()) {
                        args[arg].push_back(toks[p]);
                    }
                }
                endOut = p;
                if (args[0].size() != 1 || args[0][0] != "out" ||
                    args[1].empty() || args[2].empty()) {
                    return;
                }
                std::size_t q = 0;
                std::vector<std::string> saved;
                saved.swap(toks);
                toks = args[1];
                TfMemberSpec spec;
                const bool ok = parseTypeSpec(q, toks.size(), spec);
                toks.swap(saved);
                if (!ok) return;
                std::string name;
                for (const auto& tok : args[2]) {
                    if (isIdent(tok)) { name = tok; break; }
                }
                if (name.empty()) return;
                if (!macroBlockName.empty()) {
                    addOutputDecl(macroBlockName + "." + name, spec, name);
                    if (!macroInstanceName.empty()) {
                        addOutputDecl(macroInstanceName + "." + name, spec, name);
                    } else {
                        addOutputDecl(name, spec, name);
                    }
                } else {
                    addOutputDecl(name, spec, name);
                }
            };
            for (std::size_t i = 0; i < toks.size(); ++i) {
                if (toks[i] == "DECLARE_VARYING") {
                    std::size_t end = i + 1;
                    parseDeclareVaryingCall(i, end);
                    i = end > i ? end - 1 : i;
                }
            }

            for (std::size_t i = 0; i + 2 < toks.size(); ++i) {
                if (toks[i] != "out") continue;
                if (toks[i + 2] == "{") {
                    const std::string blockName = toks[i + 1];
                    if (blockName.empty() || blockName == "gl_PerVertex") continue;
                    std::size_t p = i + 3;
                    int depth = 1;
                    while (p < toks.size() && depth > 0) {
                        if (toks[p] == "{") ++depth;
                        else if (toks[p] == "}") --depth;
                        ++p;
                    }
                    if (depth != 0) continue;
                    const std::size_t bodyEnd = p - 1;
                    std::vector<TfMemberSpec> members;
                    parseMemberDecls(i + 3, bodyEnd, members);
                    std::string instanceName;
                    if (p < toks.size() && isIdent(toks[p])) {
                        instanceName = toks[p++];
                    }
                    TfMemberSpec blockArraySpec;
                    parseArraySuffix(p, toks.size(), blockArraySpec);
                    const bool blockIsArray = blockArraySpec.isArray;
                    const GLint blockArraySize =
                        blockIsArray ? std::max<GLint>(1, blockArraySpec.arraySize) : 1;
                    for (const auto& member : members) {
                        if (instanceName.empty()) {
                            addOutputDecl(member.name, member, member.name);
                        } else if (blockIsArray) {
                            for (GLint elem = 0; elem < blockArraySize; ++elem) {
                                addOutputDecl(blockName + "[" + std::to_string(elem) + "]." +
                                                  member.name,
                                              member, member.name);
                            }
                        } else {
                            addOutputDecl(blockName + "." + member.name,
                                          member, member.name);
                        }
                    }
                    i = p;
                    continue;
                }
                std::size_t q = i + 1;
                TfMemberSpec spec;
                if (!parseTypeSpec(q, toks.size(), spec)) continue;
                if (q < toks.size() && isIdent(toks[q])) {
                    spec.name = toks[q++];
                    parseArraySuffix(q, toks.size(), spec);
                    addOutputDecl(spec.name, spec, spec.name);
                }
            }
        }
        // CompatShaderRewrite lowers legacy vertex outputs to ordinary
        // `appgl_*` varyings. The API still names them with their original
        // compatibility spellings, so resolve those names to the rewritten
        // output while preserving the API-facing resource name.
        auto addCompatOutputAlias = [&](const char* legacyName,
                                        const char* rewrittenName) {
            auto it = outputTypeMap.find(rewrittenName);
            if (it == outputTypeMap.end()) {
                return;
            }
            outputTypeMap[legacyName] = it->second;
            outputTypeMap[legacyName].tfSourceName = rewrittenName;
        };
        addCompatOutputAlias("gl_FrontColor", "appgl_FrontColor");
        addCompatOutputAlias("gl_BackColor", "appgl_BackColor");
        addCompatOutputAlias("gl_FrontSecondaryColor",
                             "appgl_FrontSecondaryColor");
        addCompatOutputAlias("gl_BackSecondaryColor",
                             "appgl_BackSecondaryColor");
        addCompatOutputAlias("gl_TexCoord", "appgl_TexCoord");
        addCompatOutputAlias("gl_ClipVertex", "appgl_ClipVertex");

        if (auto fogCoordIt = outputTypeMap.find("appgl_FogFragCoord");
            fogCoordIt != outputTypeMap.end()) {
            outputTypeMap["gl_FogFragCoord"] = fogCoordIt->second;
            outputTypeMap["gl_FogFragCoord"].tfSourceName =
                "appgl_FogFragCoord";
        }

        // Special interleaved-mode names that are NOT real varyings:
        auto isSpecialName = [](const std::string& n) {
            return n == "gl_NextBuffer" ||
                   n == "gl_SkipComponents1" || n == "gl_SkipComponents2" ||
                   n == "gl_SkipComponents3" || n == "gl_SkipComponents4";
        };

        // (2) Validate each varying name and resolve types.
        programObject->resourceTransformFeedbackVaryings.clear();
        std::unordered_set<std::string> seenNames;
        GLsizei totalComponents = 0;
        GLenum bufMode = programObject->transformFeedbackBufferMode;

        // When the scanner has populated output declarations for the
        // last vertex-processing stage, we can validate varying names
        // and resolve types.  When it hasn't (e.g. older scanner gap),
        // skip the name check and use GL_FLOAT as the fallback type.
        const bool haveOutputDecls = !outputTypeMap.empty() ||
            !xfbStage->declaredOutputs.empty();

        // The declaration scan reads the source text as written, so an
        // output whose type is spelled through a preprocessor macro
        // (`#define T vec4` ... `out T v;`) is missing from the table.
        // Macros are expanded before declarations are parsed (GLSL 4.60
        // section 3.3) and any output of the last vertex-processing stage
        // may be captured (GL 4.6 section 11.1.2.1), so before a name is
        // rejected the stage sources are scanned once more after
        // preprocessing and the outputs found only there are added.
        bool preprocessedStageOutputsScanned = false;
        auto addPreprocessedStageOutputs = [&]() -> bool {
            if (preprocessedStageOutputsScanned ||
                xfbStageObjects == nullptr) {
                return false;
            }
            preprocessedStageOutputsScanned = true;
            bool added = false;
            for (const GLShaderObject* stageObject : *xfbStageObjects) {
                if (stageObject == nullptr ||
                    stageObject->source.find("define") == std::string::npos) {
                    continue;
                }
                const std::string expanded =
                    preprocessSourceForLayoutScan(stageObject->source);
                if (expanded.empty()) {
                    continue;
                }
                const GLSLReflectionResult expandedReflection =
                    reflectGLSL(expanded, stageObject->stage);
                for (const auto& decl : expandedReflection.outputs) {
                    if (decl.type == 0 ||
                        outputTypeMap.find(decl.name) != outputTypeMap.end()) {
                        continue;
                    }
                    const GLint arraySize = decl.arraySize > 0
                        ? decl.arraySize : 1;
                    OutputInfo info = makeOutputInfo(
                        decl.type, arraySize, decl.isArray, decl.name, 0,
                        glTypeComponents(decl.type) * arraySize);
                    if (decl.arrayDimensions.size() > 1) {
                        info.arrayDimensions = decl.arrayDimensions;
                        GLint flatElems = 1;
                        bool dimsKnown = true;
                        for (GLint dim : decl.arrayDimensions) {
                            if (dim <= 0) { dimsKnown = false; break; }
                            flatElems *= dim;
                        }
                        if (dimsKnown) {
                            info.tfComponentCount =
                                glTypeComponents(decl.type) * flatElems;
                        }
                    }
                    outputTypeMap[decl.name] = std::move(info);
                    added = true;
                }
            }
            return added;
        };

        for (const auto& varyName : programObject->transformFeedbackVaryingNames) {
            if (isSpecialName(varyName)) {
                // GL 4.6 §7.3.1.1: `gl_NextBuffer` / `gl_SkipComponentsN`
                // still count as active resources in the
                // TRANSFORM_FEEDBACK_VARYING interface — name preserved,
                // TYPE = GL_NONE (0), ARRAY_SIZE = 0 for gl_NextBuffer and
                // N for gl_SkipComponentsN. CTS
                // `program_interface_query.transform-feedback-built-in`
                // queries NAME/TYPE/ARRAY_SIZE against exactly these
                // markers. They are excluded from `glGetProgramResourceIndex`
                // lookups (handled at query time) and from duplicate /
                // component-count checks here.
                GLint skipSize = 0;
                // "gl_SkipComponents1".."4" are all 18 chars long.
                if (varyName.size() == 18 && varyName.compare(0, 17, "gl_SkipComponents") == 0) {
                    char last = varyName.back();
                    if (last >= '1' && last <= '4') {
                        skipSize = last - '0';
                    }
                }
                GLProgramResourceEntry entry;
                entry.name = varyName;
                entry.type = GL_NONE;
                entry.arraySize = skipSize;
                // Mark as an array so GL_ARRAY_SIZE returns the raw
                // marker-count (0 for gl_NextBuffer, N for
                // gl_SkipComponentsN) instead of clamping to 1.
                entry.isArray = true;
                programObject->resourceTransformFeedbackVaryings.push_back(std::move(entry));
                continue;
            }

            GLenum resolvedType = GL_FLOAT; // fallback
            GLint resolvedArraySize = 1;
            bool captureIsArrayElement = false;
            GLint captureArrayElementIndex = 0;
            OutputInfo resolvedInfo;
            bool haveResolvedInfo = false;
            // Array-element capture: `b[0]` / `b[1]` reference a single
            // element of `out float b[2]`. Prefer exact struct-leaf entries
            // such as `v.a[0]`; otherwise strip the trailing `[N]` subscript
            // and look up the base name. Size is 1 per GL 4.6 §11.1.2.1.
            std::string lookupName = varyName;
            auto parseTrailingArrayElement = [&](const std::string& name,
                                                 std::string& base,
                                                 GLint& element) -> bool {
                const auto bracket = name.rfind('[');
                if (bracket != std::string::npos && !name.empty() &&
                    name.back() == ']') {
                    const std::string idxStr =
                        name.substr(bracket + 1, name.size() - bracket - 2);
                    if (!idxStr.empty() &&
                        std::all_of(idxStr.begin(), idxStr.end(),
                                    [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
                        base = name.substr(0, bracket);
                        element = static_cast<GLint>(std::strtol(idxStr.c_str(), nullptr, 10));
                        return !base.empty();
                    }
                }
                return false;
            };
            // Arrays-of-arrays capture: `v[1][3]` names one element of
            // `out vec4 v[2][15]`.  GL 4.6 §11.1.2.1 requires the API name to
            // spell out EVERY dimension, so stripping a single `[N]` (the
            // loop below runs once for a plain array) leaves `v[1]`, which is
            // not a declared output and used to fail the link outright with
            // "is not an output of the last vertex-processing stage" —
            // piglit ext_transform_feedback-max-varyings@max-varying-arrays-
            // of-arrays captures exactly `v[0][0]`…`v[1][14]`.
            // Peel the whole trailing subscript chain, then flatten the
            // indices against the declared shape (row-major, outermost
            // first) so the rest of this function can keep treating the
            // capture as a single flat element index — which is also what
            // the draw-time gather in GLContext.mm expects, since the stage
            // writes the array out flattened.
            auto parseTrailingSubscriptChain = [&](const std::string& name,
                                                   std::string& base,
                                                   std::vector<GLint>& indices) {
                base = name;
                indices.clear();
                std::string outer;
                GLint index = 0;
                while (parseTrailingArrayElement(base, outer, index)) {
                    indices.insert(indices.begin(), index);
                    base = outer;
                }
            };
            if (haveOutputDecls) {
                auto it = outputTypeMap.find(varyName);
                if (it == outputTypeMap.end()) {
                    if (parseTrailingArrayElement(varyName, lookupName,
                                                  captureArrayElementIndex)) {
                        captureIsArrayElement = true;
                        it = outputTypeMap.find(lookupName);
                    }
                    if (it == outputTypeMap.end()) {
                        // Multi-dimensional subscript. Peel the rest of the
                        // chain and flatten. Only taken when the single-strip
                        // lookup above already missed, so plain arrays and
                        // struct leaves keep their existing resolution.
                        std::string aoaBase;
                        std::vector<GLint> aoaIndices;
                        parseTrailingSubscriptChain(varyName, aoaBase, aoaIndices);
                        if (aoaIndices.size() > 1) {
                            auto aoaIt = outputTypeMap.find(aoaBase);
                            if (aoaIt != outputTypeMap.end() &&
                                aoaIt->second.arrayDimensions.size() ==
                                    aoaIndices.size()) {
                                const auto& dims = aoaIt->second.arrayDimensions;
                                bool inBounds = true;
                                GLint flatIndex = 0;
                                for (std::size_t d = 0; d < dims.size(); ++d) {
                                    if (dims[d] <= 0 || aoaIndices[d] < 0 ||
                                        aoaIndices[d] >= dims[d]) {
                                        inBounds = false;
                                        break;
                                    }
                                    flatIndex = flatIndex * dims[d] + aoaIndices[d];
                                }
                                if (!inBounds) {
                                    programObject->linkLog =
                                        "transform feedback varying '" + varyName +
                                        "' array index is out of bounds";
                                    Runtime::shared().recordShaderTranslation({
                                        programTag, "link", "", "", "",
                                        programObject->linkLog, "", false
                                    });
                                    return false;
                                }
                                lookupName = aoaBase;
                                captureIsArrayElement = true;
                                captureArrayElementIndex = flatIndex;
                                it = aoaIt;
                            }
                        }
                    }
                    if (it == outputTypeMap.end() &&
                        addPreprocessedStageOutputs()) {
                        it = outputTypeMap.find(
                            captureIsArrayElement ? lookupName : varyName);
                    }
                    if (it == outputTypeMap.end()) {
                        programObject->linkLog = "transform feedback varying '" + varyName +
                            "' is not an output of the last vertex-processing stage";
                        Runtime::shared().recordShaderTranslation({
                            programTag, "link", "", "", "", programObject->linkLog, "", false
                        });
                        return false;
                    }
                    // Bound against the FLAT element count. For a plain array
                    // that is `arraySize`; for an array of arrays the index
                    // has already been flattened above, so `arraySize` (the
                    // outermost dimension alone) would reject every element
                    // past the first row.
                    GLint declaredElementCount = it->second.arraySize;
                    if (it->second.arrayDimensions.size() > 1) {
                        GLint flatElems = 1;
                        bool dimsKnown = true;
                        for (GLint dim : it->second.arrayDimensions) {
                            if (dim <= 0) { dimsKnown = false; break; }
                            flatElems *= dim;
                        }
                        if (dimsKnown) {
                            declaredElementCount = flatElems;
                        }
                    }
                    if (captureIsArrayElement && it->second.isArray &&
                        captureArrayElementIndex >= declaredElementCount) {
                        programObject->linkLog = "transform feedback varying '" + varyName +
                            "' array index is out of bounds";
                        Runtime::shared().recordShaderTranslation({
                            programTag, "link", "", "", "", programObject->linkLog, "", false
                        });
                        return false;
                    }
                } else {
                    lookupName = varyName;
                }
                resolvedType = it->second.type;
                // Whole-array capture → report the declared array size.
                // Single-element capture → report 1.
                resolvedArraySize = (captureIsArrayElement || !it->second.isArray)
                    ? 1 : it->second.arraySize;
                resolvedInfo = it->second;
                haveResolvedInfo = true;
            }

            // (3) Duplicate check (applies to both interleaved and separate).
            if (!seenNames.insert(varyName).second) {
                programObject->linkLog = "transform feedback varying '" + varyName +
                    "' is captured more than once";
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }

            totalComponents += glTypeComponents(resolvedType) * resolvedArraySize;

            GLProgramResourceEntry entry;
            entry.name = varyName;
            entry.type = resolvedType;
            entry.arraySize = resolvedArraySize;
            if (haveResolvedInfo) {
                entry.isArray = !captureIsArrayElement && resolvedInfo.isArray;
                entry.tfSourceName = resolvedInfo.tfSourceName;
                entry.tfComponentOffset = resolvedInfo.tfComponentOffset;
                entry.tfComponentCount = resolvedInfo.tfComponentCount;
                if (captureIsArrayElement && resolvedInfo.isArray) {
                    const GLint elemComponents = glTypeComponents(resolvedType);
                    entry.tfComponentOffset += captureArrayElementIndex * elemComponents;
                    entry.tfComponentCount = elemComponents;
                }
                if (entry.tfComponentCount <= 0) {
                    entry.tfComponentCount =
                        glTypeComponents(resolvedType) * resolvedArraySize;
                }
            }
            programObject->resourceTransformFeedbackVaryings.push_back(std::move(entry));
        }

        // (4) Component limit check.
        if (bufMode == GL_INTERLEAVED_ATTRIBS) {
            GLsizei maxInterleavedComponents = 64;
            if (impl_->capabilities != nullptr) {
                GLint cap = 0;
                if (impl_->capabilities->queryInteger(
                        GL_MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS, &cap) &&
                    cap > 0) {
                    maxInterleavedComponents = static_cast<GLsizei>(cap);
                }
            }
            if (totalComponents > maxInterleavedComponents) {
                programObject->linkLog = "transform feedback exceeds GL_MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS";
                programObject->resourceTransformFeedbackVaryings.clear();
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }
        } else if (bufMode == GL_SEPARATE_ATTRIBS) {
            constexpr GLsizei kMaxSeparateComponents = 4;
            constexpr GLsizei kMaxSeparateAttribs = 4;
            GLsizei attribCount = static_cast<GLsizei>(programObject->resourceTransformFeedbackVaryings.size());
            if (attribCount > kMaxSeparateAttribs) {
                programObject->linkLog = "transform feedback exceeds GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_ATTRIBS";
                programObject->resourceTransformFeedbackVaryings.clear();
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }
            for (const auto& res : programObject->resourceTransformFeedbackVaryings) {
                if (glTypeComponents(res.type) > kMaxSeparateComponents) {
                    programObject->linkLog = "transform feedback varying '" + res.name +
                        "' exceeds GL_MAX_TRANSFORM_FEEDBACK_SEPARATE_COMPONENTS";
                    programObject->resourceTransformFeedbackVaryings.clear();
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", programObject->linkLog, "", false
                    });
                    return false;
                }
            }
        }
        // GL 4.6 s11.1.2.1: the outputs named by TransformFeedbackVaryings
        // take binding points and offsets in list order, as if each were
        // declared with xfb_buffer and xfb_offset. The first is at binding
        // point 0, offset 0. With INTERLEAVED_ATTRIBS each next one follows
        // the previous one at the same binding point, gl_NextBuffer moves on
        // to the next binding point at offset 0 and gl_SkipComponentsN
        // advances the offset by N four-byte components without capturing
        // anything; with SEPARATE_ATTRIBS each one takes the next binding
        // point at offset 0. A binding point's stride ends at its last
        // entry, skipped components included. A double-precision component
        // takes eight bytes and any other component four; ARB_gpu_shader_int64
        // counts a 64-bit integer component as eight as well.
        // s7.3.1.1: the TRANSFORM_FEEDBACK_BUFFER interface lists each
        // binding point that receives at least one output (here in binding
        // order); the special names keep an OFFSET and a
        // TRANSFORM_FEEDBACK_BUFFER_INDEX of -1.
        {
            auto componentBytes = [](GLenum type) -> GLint {
                switch (type) {
                    case GL_DOUBLE: case GL_DOUBLE_VEC2: case GL_DOUBLE_VEC3:
                    case GL_DOUBLE_VEC4: case GL_DOUBLE_MAT2: case GL_DOUBLE_MAT3:
                    case GL_DOUBLE_MAT4: case GL_DOUBLE_MAT2x3:
                    case GL_DOUBLE_MAT2x4: case GL_DOUBLE_MAT3x2:
                    case GL_DOUBLE_MAT3x4: case GL_DOUBLE_MAT4x2:
                    case GL_DOUBLE_MAT4x3:
                    case GL_INT64_ARB: case GL_INT64_VEC2_ARB:
                    case GL_INT64_VEC3_ARB: case GL_INT64_VEC4_ARB:
                    case GL_UNSIGNED_INT64_ARB: case GL_UNSIGNED_INT64_VEC2_ARB:
                    case GL_UNSIGNED_INT64_VEC3_ARB:
                    case GL_UNSIGNED_INT64_VEC4_ARB:
                        return 8;
                    default:
                        return 4;
                }
            };
            auto& varyings = programObject->resourceTransformFeedbackVaryings;
            auto& buffers = programObject->resourceTransformFeedbackBuffers;
            buffers.clear();
            std::vector<GLint> bindingOf(varyings.size(), -1);
            std::vector<GLint> strideOf;   // per binding point, in bytes
            GLint binding = 0;
            GLint offset = 0;
            for (std::size_t i = 0; i < varyings.size(); ++i) {
                GLProgramResourceEntry& entry = varyings[i];
                if (entry.name == "gl_NextBuffer") {
                    ++binding;
                    offset = 0;
                    continue;
                }
                const bool skip = isSpecialName(entry.name);
                if (!skip) {
                    entry.offset = offset;
                    bindingOf[i] = binding;
                }
                offset += skip
                    ? entry.arraySize * 4
                    : static_cast<GLint>(glTypeComponents(entry.type)) *
                          std::max<GLint>(entry.arraySize, 1) *
                          componentBytes(entry.type);
                if (strideOf.size() <= static_cast<std::size_t>(binding)) {
                    strideOf.resize(static_cast<std::size_t>(binding) + 1, 0);
                }
                strideOf[static_cast<std::size_t>(binding)] = offset;
                if (bufMode == GL_SEPARATE_ATTRIBS) {
                    ++binding;
                    offset = 0;
                }
            }
            // GL 4.6 core and compatibility section 11.1.2.1: with the outputs
            // named by TransformFeedbackVaryings a program fails to link if
            // "the set of outputs to capture to any single binding point
            // includes outputs from more than one vertex stream". Only a
            // geometry shader writes more than one stream, and with
            // SEPARATE_ATTRIBS every output has a binding point of its own.
            // An output's stream is the one its module records for it; an
            // array element or a structure member is in the stream of the
            // output that holds it, and a built-in output is in stream zero
            // (GLSL 4.60 section 4.4.2.3). An output whose stream the modules
            // do not give is not checked.
            if (bufMode == GL_INTERLEAVED_ATTRIBS &&
                xfbStage->stage == GL_GEOMETRY_SHADER &&
                xfbStageObjects != nullptr) {
                std::unordered_map<std::string, std::uint32_t> streamOfOutput;
                ShaderTranslator streamReflector;
                for (const GLShaderObject* unit : *xfbStageObjects) {
                    if (unit == nullptr || unit->spirv.empty()) {
                        continue;
                    }
                    const StageOutputStreams streams =
                        streamReflector.reflectOutputStreams(
                            unit->spirv.data(), unit->spirv.size());
                    for (const auto& output : streams.outputs) {
                        streamOfOutput.emplace(output.name, output.stream);
                    }
                }
                auto streamOfCapture = [&](const std::string& name,
                                           std::uint32_t& stream) -> bool {
                    std::string whole = name;
                    while (!whole.empty() && whole.back() == ']') {
                        const std::size_t open = whole.rfind('[');
                        if (open == std::string::npos) {
                            break;
                        }
                        whole.erase(open);
                    }
                    if (auto it = streamOfOutput.find(whole);
                        it != streamOfOutput.end()) {
                        stream = it->second;
                        return true;
                    }
                    const std::string head =
                        whole.substr(0, whole.find_first_of(".["));
                    if (auto it = streamOfOutput.find(head);
                        it != streamOfOutput.end()) {
                        stream = it->second;
                        return true;
                    }
                    if (name.compare(0, 3, "gl_") == 0) {
                        stream = 0;
                        return true;
                    }
                    return false;
                };
                std::vector<std::int64_t> streamOfBinding(strideOf.size(), -1);
                std::vector<std::size_t> firstCaptureOfBinding(strideOf.size(), 0);
                for (std::size_t i = 0; i < varyings.size(); ++i) {
                    if (bindingOf[i] < 0 ||
                        static_cast<std::size_t>(bindingOf[i]) >= strideOf.size()) {
                        continue;
                    }
                    std::uint32_t stream = 0;
                    if (!streamOfCapture(varyings[i].name, stream)) {
                        continue;
                    }
                    const std::size_t b = static_cast<std::size_t>(bindingOf[i]);
                    if (streamOfBinding[b] < 0) {
                        streamOfBinding[b] = stream;
                        firstCaptureOfBinding[b] = i;
                        continue;
                    }
                    if (streamOfBinding[b] != static_cast<std::int64_t>(stream)) {
                        programObject->linkLog =
                            "transform feedback binding point " +
                            std::to_string(b) + " captures '" +
                            varyings[firstCaptureOfBinding[b]].name +
                            "' of vertex stream " +
                            std::to_string(streamOfBinding[b]) + " and '" +
                            varyings[i].name + "' of vertex stream " +
                            std::to_string(stream);
                        programObject->linked = false;
                        varyings.clear();
                        buffers.clear();
                        Runtime::shared().recordShaderTranslation({
                            programTag, "link", "", "", "",
                            programObject->linkLog, "", false
                        });
                        restorePriorExecutableForFailedRelink();
                        return false;
                    }
                }
            }
            std::vector<GLint> bufferIndexOf(strideOf.size(), -1);
            for (std::size_t i = 0; i < varyings.size(); ++i) {
                if (bindingOf[i] < 0) {
                    continue;
                }
                const std::size_t b = static_cast<std::size_t>(bindingOf[i]);
                if (bufferIndexOf[b] < 0) {
                    bufferIndexOf[b] = static_cast<GLint>(buffers.size());
                    GLProgramResourceEntry bufferEntry;
                    bufferEntry.type = GL_NONE;
                    bufferEntry.binding = bindingOf[i];
                    bufferEntry.tfBufferStride = strideOf[b];
                    buffers.push_back(std::move(bufferEntry));
                }
                buffers[static_cast<std::size_t>(bufferIndexOf[b])]
                    .activeVariables.push_back(static_cast<GLint>(i));
                varyings[i].tfBufferIndex = bufferIndexOf[b];
                varyings[i].tfBufferStride = strideOf[b];
            }
        }
    } else {
        // No TF varyings — clear any stale resolved data from a previous link.
        programObject->resourceTransformFeedbackVaryings.clear();
    }
    // ─── End transform feedback link-time validation ─────────────────

    // ─── Link rules of GLSL 1.10 and 1.20 that later versions dropped ──
    //
    // Same-stage units that initialize the same global must use one and
    // the same constant expression (GLSL 1.10 §4.3); before 1.40 a vertex
    // shader must write gl_Position (§7.1); before 1.30 a varying the
    // fragment shader reads must be declared and written by the vertex
    // shader (§4.3.6). The front end merges and links without any of
    // these checks. The scans run on the original sources with comments
    // stripped and are conservative: a name that never appears is
    // certainly not written. SPIR-V stages, ES sources and the legacy
    // geometry_shader4 link view are left alone.
    {
        auto failEarlyRule = [&](const std::string& message) -> bool {
            programObject->linkLog = message;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        };
        auto declaredVersionOf = [](const std::string& src) -> GLint {
            const std::size_t at = src.find("#version");
            if (at == std::string::npos) {
                return 110;
            }
            std::size_t pos = at + 8;
            while (pos < src.size() &&
                   std::isspace(static_cast<unsigned char>(src[pos]))) {
                ++pos;
            }
            GLint value = 0;
            while (pos < src.size() &&
                   std::isdigit(static_cast<unsigned char>(src[pos]))) {
                value = value * 10 + (src[pos] - '0');
                ++pos;
            }
            return value > 0 ? value : 110;
        };
        auto isIdentChar = [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
        };
        auto countWord = [&](const std::string& text, const std::string& word) -> std::size_t {
            std::size_t count = 0;
            std::size_t at = 0;
            while ((at = text.find(word, at)) != std::string::npos) {
                const std::size_t end = at + word.size();
                const bool leftOk = at == 0 || !isIdentChar(text[at - 1]);
                const bool rightOk = end >= text.size() || !isIdentChar(text[end]);
                if (leftOk && rightOk) {
                    ++count;
                }
                at = end;
            }
            return count;
        };
        auto unitsAreGlslSources = [](const std::vector<GLShaderObject*>& units) {
            if (units.empty()) {
                return false;
            }
            for (const GLShaderObject* unit : units) {
                if (unit == nullptr || unit->isSpirvBinary ||
                    glslSourceUsesEsProfile(unit->source)) {
                    return false;
                }
            }
            return true;
        };
        auto isConstantInitializer = [&](const std::string& expr) -> bool {
            static const char* const kAllowed[] = {
                "true", "false", "float", "int", "uint", "bool", "double",
                "vec2", "vec3", "vec4", "ivec2", "ivec3", "ivec4",
                "uvec2", "uvec3", "uvec4", "bvec2", "bvec3", "bvec4",
                "dvec2", "dvec3", "dvec4", "mat2", "mat3", "mat4",
                "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4",
                "mat4x2", "mat4x3", "mat4x4", "radians", "degrees", "sin",
                "cos", "tan", "asin", "acos", "atan", "pow", "exp", "log",
                "exp2", "log2", "sqrt", "inversesqrt", "abs", "sign",
                "floor", "ceil", "fract", "mod", "min", "max", "clamp",
                "mix", "step", "smoothstep", "length", "distance", "dot",
                "cross", "normalize",
            };
            std::size_t i = 0;
            while (i < expr.size()) {
                if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
                    std::size_t j = i;
                    while (j < expr.size() && isIdentChar(expr[j])) {
                        ++j;
                    }
                    const std::string word = expr.substr(i, j - i);
                    bool allowed = false;
                    for (const char* candidate : kAllowed) {
                        if (word == candidate) {
                            allowed = true;
                            break;
                        }
                    }
                    if (!allowed) {
                        return false;
                    }
                    i = j;
                } else if (std::isdigit(static_cast<unsigned char>(expr[i]))) {
                    while (i < expr.size() && isIdentChar(expr[i])) {
                        ++i;   // a numeric literal and its suffix
                    }
                } else {
                    ++i;
                }
            }
            return true;
        };
        // Top-level `type name = expression;` declarations of one unit,
        // by name, with the expression's spacing normalised.
        struct GlobalInitializer {
            std::string text;
            bool constant = true;
        };
        auto collectInitializedGlobals =
            [&](const std::string& clean) -> std::unordered_map<std::string, GlobalInitializer> {
            static const char* const kNotAType[] = {
                "uniform", "attribute", "varying", "in", "out", "inout", "const",
                "struct", "layout", "buffer", "shared", "invariant", "precise",
                "centroid", "sample", "patch", "flat", "smooth", "noperspective",
                "return", "if", "else", "for", "while", "do", "switch", "case",
            };
            std::unordered_map<std::string, GlobalInitializer> found;
            // A preprocessor line ends without a semicolon and would
            // otherwise be glued to the first declaration; drop them.
            std::string body;
            {
                std::size_t lineStart = 0;
                while (lineStart < clean.size()) {
                    std::size_t lineEnd = clean.find('\n', lineStart);
                    if (lineEnd == std::string::npos) lineEnd = clean.size();
                    std::size_t firstChar = lineStart;
                    while (firstChar < lineEnd &&
                           std::isspace(static_cast<unsigned char>(clean[firstChar]))) {
                        ++firstChar;
                    }
                    if (firstChar >= lineEnd || clean[firstChar] != '#') {
                        body.append(clean, lineStart, lineEnd - lineStart);
                    }
                    body.push_back('\n');
                    lineStart = lineEnd + 1;
                }
            }
            int depth = 0;
            std::string statement;
            auto consider = [&](const std::string& raw) {
                std::size_t begin = 0;
                while (begin < raw.size() &&
                       std::isspace(static_cast<unsigned char>(raw[begin]))) {
                    ++begin;
                }
                if (begin >= raw.size() || raw[begin] == '#') {
                    return;
                }
                const std::string stmt = raw.substr(begin);
                // The declarator's `=`: the first one outside parentheses
                // (a `layout(max_vertices = 3) out;` line is not a
                // declaration) that is not part of a comparison.
                std::size_t eq = std::string::npos;
                {
                    int parenDepth = 0;
                    for (std::size_t i = 0; i < stmt.size(); ++i) {
                        if (stmt[i] == '(') ++parenDepth;
                        else if (stmt[i] == ')') { if (parenDepth > 0) --parenDepth; }
                        else if (stmt[i] == '=' && parenDepth == 0) { eq = i; break; }
                    }
                }
                if (eq == std::string::npos || eq + 1 >= stmt.size() ||
                    stmt[eq + 1] == '=' || (eq > 0 && (stmt[eq - 1] == '=' ||
                    stmt[eq - 1] == '!' || stmt[eq - 1] == '<' || stmt[eq - 1] == '>'))) {
                    return;
                }
                std::vector<std::string> head;
                {
                    std::size_t i = 0;
                    while (i < eq) {
                        while (i < eq && std::isspace(static_cast<unsigned char>(stmt[i]))) ++i;
                        std::size_t j = i;
                        while (j < eq && !std::isspace(static_cast<unsigned char>(stmt[j]))) ++j;
                        if (j > i) head.push_back(stmt.substr(i, j - i));
                        i = j;
                    }
                }
                if (head.size() == 3 && (head[0] == "highp" || head[0] == "mediump" ||
                                         head[0] == "lowp")) {
                    head.erase(head.begin());
                }
                if (head.size() != 2) {
                    return;
                }
                for (const char* keyword : kNotAType) {
                    if (head[0] == keyword) {
                        return;
                    }
                }
                for (char c : head[0]) {
                    if (!isIdentChar(c)) {
                        return;   // not a type name
                    }
                }
                for (char c : head[1]) {
                    if (!isIdentChar(c)) {
                        return;   // an array or a punctuated declarator
                    }
                }
                std::string expr;
                bool pendingSpace = false;
                for (std::size_t i = eq + 1; i < stmt.size(); ++i) {
                    if (std::isspace(static_cast<unsigned char>(stmt[i]))) {
                        pendingSpace = !expr.empty();
                        continue;
                    }
                    if (pendingSpace) {
                        expr.push_back(' ');
                        pendingSpace = false;
                    }
                    expr.push_back(stmt[i]);
                }
                if (expr.empty()) {
                    return;
                }
                found[head[1]] = GlobalInitializer{expr, isConstantInitializer(expr)};
            };
            for (char c : body) {
                if (c == '{') {
                    if (depth == 0) statement.clear();
                    ++depth;
                    continue;
                }
                if (c == '}') {
                    if (depth > 0) --depth;
                    if (depth == 0) statement.clear();
                    continue;
                }
                if (depth != 0) {
                    continue;
                }
                if (c == ';') {
                    consider(statement);
                    statement.clear();
                    continue;
                }
                statement.push_back(c);
            }
            return found;
        };
        struct StageUnits {
            const std::vector<GLShaderObject*>* units;
            const char* name;
        };
        const StageUnits stageUnitLists[] = {
            {&vertexShaderObjects, "vertex"},
            {&tessControlShaderObjects, "tess-control"},
            {&tessEvalShaderObjects, "tess-eval"},
            {&geometryShaderObjects, "geometry"},
            {&fragmentShaderObjects, "fragment"},
            {&computeShaderObjects, "compute"},
        };
        for (const StageUnits& stageUnits : stageUnitLists) {
            if (stageUnits.units->size() < 2 || !unitsAreGlslSources(*stageUnits.units)) {
                continue;
            }
            std::unordered_map<std::string, std::vector<GlobalInitializer>> byName;
            for (const GLShaderObject* unit : *stageUnits.units) {
                for (auto& entry : collectInitializedGlobals(
                         stripGlslCommentsForAppglValidation(unit->source))) {
                    byName[entry.first].push_back(entry.second);
                }
            }
            for (const auto& entry : byName) {
                if (entry.second.size() < 2) {
                    continue;
                }
                for (const GlobalInitializer& init : entry.second) {
                    if (init.text != entry.second.front().text) {
                        return failEarlyRule(std::string("global '") + entry.first +
                            "' is initialized differently in two " + stageUnits.name +
                            " shaders");
                    }
                }
                for (const GlobalInitializer& init : entry.second) {
                    if (!init.constant) {
                        return failEarlyRule(std::string("global '") + entry.first +
                            "' is initialized with a non-constant expression in more than one " +
                            stageUnits.name + " shader");
                    }
                }
            }
        }
        const bool plainVertexProgram =
            vertexShader != nullptr && geometryShader == nullptr &&
            tessControlShader == nullptr && tessEvalShader == nullptr &&
            !hasGeometryShader4LinkView && unitsAreGlslSources(vertexShaderObjects);
        if (plainVertexProgram) {
            bool allBelow140 = true;
            bool writesPosition = false;
            for (const GLShaderObject* unit : vertexShaderObjects) {
                if (declaredVersionOf(unit->source) >= 140) {
                    allBelow140 = false;
                }
                const std::string clean = stripGlslCommentsForAppglValidation(unit->source);
                if (countWord(clean, "gl_Position") > 0 || countWord(clean, "ftransform") > 0) {
                    writesPosition = true;
                }
            }
            if (allBelow140 && !writesPosition) {
                return failEarlyRule(
                    "vertex shader does not write gl_Position, which GLSL versions before 1.40 require");
            }
        }
        if (plainVertexProgram && fragmentShader != nullptr &&
            unitsAreGlslSources(fragmentShaderObjects)) {
            bool allBelow130 = true;
            std::string fragmentClean;
            for (const GLShaderObject* unit : fragmentShaderObjects) {
                if (declaredVersionOf(unit->source) >= 130) {
                    allBelow130 = false;
                }
                fragmentClean += stripGlslCommentsForAppglValidation(unit->source);
                fragmentClean += '\n';
            }
            if (allBelow130 && countWord(fragmentClean, "varying") > 0) {
                std::string vertexClean;
                for (const GLShaderObject* unit : vertexShaderObjects) {
                    vertexClean += stripGlslCommentsForAppglValidation(unit->source);
                    vertexClean += '\n';
                }
                for (const auto& decl : fragmentShader->declaredInputs) {
                    if (decl.name.compare(0, 3, "gl_") == 0 ||
                        decl.name.rfind("appgl_", 0) == 0 ||
                        countWord(fragmentClean, decl.name) < 2) {
                        continue;   // a built-in, a rewrite, or never read
                    }
                    const std::size_t vertexMentions = countWord(vertexClean, decl.name);
                    if (vertexMentions == 0) {
                        return failEarlyRule(std::string("fragment shader reads varying '") +
                            decl.name + "' that no vertex shader declares");
                    }
                    bool vertexDeclares = false;
                    for (const GLShaderObject* unit : vertexShaderObjects) {
                        for (const auto& out : unit->declaredOutputs) {
                            if (out.name == decl.name) {
                                vertexDeclares = true;
                            }
                        }
                    }
                    if (vertexDeclares && vertexMentions == 1) {
                        return failEarlyRule(std::string("varying '") + decl.name +
                            "' is read by the fragment shader but never written by the vertex shader");
                    }
                }
            }
        }
    }

    // ─── Link rules on the declared interfaces ────────────────────────
    //
    // A uniform declared in two stages with different explicit locations
    // (ARB_explicit_uniform_location), a shader storage block whose unsized
    // member is not the last one and is never indexed by a constant (so
    // nothing sizes it; an implicitly sized earlier member is fine), and
    // vertex units that declare different num_views (OVR_multiview) are
    // link errors the front end does not report. The scans run on the
    // original sources with comments stripped; SPIR-V stages and ES
    // sources are left alone.
    {
        auto failInterfaceRule = [&](const std::string& message) -> bool {
            programObject->linkLog = message;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        };
        auto isIdentChar = [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
        };
        auto isGlslUnit = [](const GLShaderObject* unit) {
            return unit != nullptr && !unit->isSpirvBinary &&
                   !glslSourceUsesEsProfile(unit->source);
        };

        // Explicit uniform locations must agree across the stages.
        std::unordered_map<std::string, GLint> explicitUniformLocations;
        for (const GLShaderObject* shader : attachedShaderObjects) {
            if (!isGlslUnit(shader)) {
                continue;
            }
            for (const auto& decl : shader->declaredUniforms) {
                if (decl.explicitLocation < 0) {
                    continue;
                }
                auto seen = explicitUniformLocations.find(decl.name);
                if (seen == explicitUniformLocations.end()) {
                    explicitUniformLocations.emplace(decl.name, decl.explicitLocation);
                } else if (seen->second != decl.explicitLocation) {
                    return failInterfaceRule("uniform '" + decl.name +
                        "' is declared with different explicit locations (" +
                        std::to_string(seen->second) + " and " +
                        std::to_string(decl.explicitLocation) + ")");
                }
            }
        }

        // Only the last member of a shader storage block may stay unsized.
        auto constantIndexSizes = [&](const std::string& clean,
                                      const std::string& name) -> bool {
            std::size_t at = 0;
            while ((at = clean.find(name, at)) != std::string::npos) {
                const std::size_t end = at + name.size();
                const bool leftOk = at == 0 || !isIdentChar(clean[at - 1]);
                at = end;
                if (!leftOk) {
                    continue;
                }
                std::size_t p = end;
                while (p < clean.size() &&
                       std::isspace(static_cast<unsigned char>(clean[p]))) {
                    ++p;
                }
                if (p >= clean.size() || clean[p] != '[') {
                    continue;
                }
                ++p;
                while (p < clean.size() &&
                       std::isspace(static_cast<unsigned char>(clean[p]))) {
                    ++p;
                }
                if (p < clean.size() &&
                    std::isdigit(static_cast<unsigned char>(clean[p]))) {
                    return true;
                }
            }
            return false;
        };
        for (const GLShaderObject* shader : attachedShaderObjects) {
            if (!isGlslUnit(shader) ||
                shader->source.find("buffer") == std::string::npos) {
                continue;
            }
            const std::string clean =
                stripGlslCommentsForAppglValidation(shader->source);
            std::size_t at = 0;
            while ((at = clean.find("buffer", at)) != std::string::npos) {
                const std::size_t word = at;
                at += 6;
                if ((word > 0 && isIdentChar(clean[word - 1])) ||
                    (at < clean.size() && isIdentChar(clean[at]))) {
                    continue;
                }
                std::size_t p = at;
                while (p < clean.size() &&
                       std::isspace(static_cast<unsigned char>(clean[p]))) {
                    ++p;
                }
                const std::size_t nameStart = p;
                while (p < clean.size() && isIdentChar(clean[p])) {
                    ++p;
                }
                const std::string blockName = clean.substr(nameStart, p - nameStart);
                while (p < clean.size() &&
                       std::isspace(static_cast<unsigned char>(clean[p]))) {
                    ++p;
                }
                if (blockName.empty() || p >= clean.size() || clean[p] != '{') {
                    continue;
                }
                const std::size_t close = clean.find('}', p);
                if (close == std::string::npos) {
                    break;
                }
                const std::string body = clean.substr(p + 1, close - p - 1);
                std::vector<std::string> members;
                std::size_t from = 0;
                while (from < body.size()) {
                    const std::size_t semi = body.find(';', from);
                    std::string member = body.substr(
                        from, semi == std::string::npos ? std::string::npos : semi - from);
                    const std::size_t first = member.find_first_not_of(" \t\r\n");
                    if (first != std::string::npos) {
                        members.push_back(member.substr(first));
                    }
                    if (semi == std::string::npos) {
                        break;
                    }
                    from = semi + 1;
                }
                for (std::size_t m = 0; m + 1 < members.size(); ++m) {
                    const std::string& member = members[m];
                    const std::size_t bracket = member.find('[');
                    if (bracket == std::string::npos) {
                        continue;
                    }
                    std::size_t q = bracket + 1;
                    while (q < member.size() &&
                           std::isspace(static_cast<unsigned char>(member[q]))) {
                        ++q;
                    }
                    if (q >= member.size() || member[q] != ']') {
                        continue;
                    }
                    std::size_t nameEnd = bracket;
                    while (nameEnd > 0 &&
                           std::isspace(static_cast<unsigned char>(member[nameEnd - 1]))) {
                        --nameEnd;
                    }
                    std::size_t nameBegin = nameEnd;
                    while (nameBegin > 0 && isIdentChar(member[nameBegin - 1])) {
                        --nameBegin;
                    }
                    const std::string memberName =
                        member.substr(nameBegin, nameEnd - nameBegin);
                    if (memberName.empty() || constantIndexSizes(clean, memberName)) {
                        continue;
                    }
                    return failInterfaceRule("shader storage block '" + blockName +
                        "': member '" + memberName +
                        "' is an unsized array that is not the last member and nothing sizes it");
                }
                at = close + 1;
            }
        }

        // Vertex units must agree on num_views.
        GLsizei numViewsDeclared = 0;
        for (const GLShaderObject* shader : vertexShaderObjects) {
            if (!isGlslUnit(shader)) {
                continue;
            }
            const GLsizei numViews = parseOVRMultiviewNumViews(shader->source);
            if (numViews <= 0) {
                continue;
            }
            if (numViewsDeclared == 0) {
                numViewsDeclared = numViews;
            } else if (numViewsDeclared != numViews) {
                return failInterfaceRule("vertex shaders declare different num_views (" +
                    std::to_string(numViewsDeclared) + " and " +
                    std::to_string(numViews) + ")");
            }
        }
    }

    // ─── Geometry vertex streams (GLSL 4.60 §4.4.2.3, ARB_gpu_shader5) ─
    //
    // Only stream 0 reaches the fragment stage, so a fragment input fed
    // by a geometry output on another stream is a link error, and a
    // geometry shader that writes any stream other than 0 must emit
    // points. The legacy geometry_shader4 link view has no streams.
    if (geometryShader != nullptr && !geometryShader->isSpirvBinary &&
        !hasGeometryShader4LinkView) {
        const GLShaderDeclaration* streamed = nullptr;
        for (const auto& decl : geometryShader->declaredOutputs) {
            if (decl.stream > 0) {
                streamed = &decl;
                break;
            }
        }
        std::string streamError;
        if (streamed != nullptr) {
            const std::string expanded =
                preprocessGeometrySourceForLayoutScan(geometryShader->source);
            const GeometryStageLayoutPresence layouts = scanGeometryStageLayouts(
                expanded.empty() ? std::string_view(geometryShader->source)
                                 : std::string_view(expanded));
            if (layouts.outputPrimitive && layouts.outputPrimitiveKind != GL_POINTS) {
                streamError = std::string("geometry shader output '") + streamed->name +
                    "' is on stream " + std::to_string(streamed->stream) +
                    " but the output primitive type is not points";
            }
            if (streamError.empty() && fragmentShader != nullptr) {
                for (const auto& input : fragmentShader->declaredInputs) {
                    if (input.name.compare(0, 3, "gl_") == 0) continue;
                    for (const auto& out : geometryShader->declaredOutputs) {
                        if (out.stream > 0 && out.name == input.name) {
                            streamError = std::string("fragment input '") + input.name +
                                "' is written by the geometry shader on stream " +
                                std::to_string(out.stream) +
                                "; only stream 0 reaches the fragment stage";
                            break;
                        }
                    }
                    if (!streamError.empty()) break;
                }
            }
        }
        if (!streamError.empty()) {
            programObject->linkLog = streamError;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }

    // ─── Stage-to-stage varying type match (GL 4.6 §7.4.1) ────────────
    //
    // Each `out` variable in one stage must be consumed by an `in`
    // variable of the same name, type, and qualifiers in the next
    // vertex-processing stage (or in the fragment stage). glslang
    // catches in-stage mismatches during compilation, but it doesn't
    // see the cross-stage picture — two separately-compiled
    // shaders can disagree on the type of a shared varying and
    // glslang happily produces a SPIR-V for each. The spec
    // requires the link to fail in that case (`linking.vs_gs_
    // variable_type_mismatch` asserts the failure path).
    //
    // Walks each consecutive stage pair and compares by name. Built-
    // ins (`gl_Position` etc.) and transform-feedback-only names
    // (`gl_NextBuffer`, `gl_SkipComponents*`) are skipped; glslang
    // already enforces their types. Unmatched-name inputs are
    // treated as "only declared in the consumer" and ignored —
    // trying to catch "sink with no source" here would false-
    // positive against legitimate patterns where a VS output is
    // unused in the next stage.
    {
        struct StagePair {
            const GLShaderObject* producer = nullptr;
            const char*           producerName = "";
            const GLShaderObject* consumer = nullptr;
            const char*           consumerName = "";
        };
        std::vector<StagePair> pairs;
        if (vertexShader != nullptr) {
            const GLShaderObject* next = tessControlShader
                ? tessControlShader
                : (tessEvalShader ? tessEvalShader
                                  : (geometryShader ? geometryShader
                                                    : fragmentShader));
            const char* nextName = tessControlShader ? "tess-control"
                : (tessEvalShader ? "tess-eval"
                : (geometryShader ? "geometry" : "fragment"));
            if (next != nullptr) {
                pairs.push_back({vertexShader, "vertex", next, nextName});
            }
        }
        if (tessControlShader != nullptr && tessEvalShader != nullptr) {
            pairs.push_back({tessControlShader, "tess-control", tessEvalShader, "tess-eval"});
        }
        if (tessEvalShader != nullptr) {
            const GLShaderObject* next = geometryShader ? geometryShader : fragmentShader;
            const char* nextName = geometryShader ? "geometry" : "fragment";
            if (next != nullptr) {
                pairs.push_back({tessEvalShader, "tess-eval", next, nextName});
            }
        }
        if (geometryShader != nullptr && fragmentShader != nullptr) {
            pairs.push_back({geometryShader, "geometry", fragmentShader, "fragment"});
        }

        bool varyingMismatch = false;
        std::string mismatchMsg;
        for (const auto& pair : pairs) {
            std::unordered_map<std::string, GLShaderDeclaration> producerOut;
            for (const auto& decl : pair.producer->declaredOutputs) {
                producerOut[decl.name] = decl;
            }
            for (const auto& decl : pair.consumer->declaredInputs) {
                // Skip built-ins / gl_in gl_out blocks — glslang
                // handles those. User varyings never start with
                // "gl_".
                if (decl.name.compare(0, 3, "gl_") == 0) continue;
                auto it = producerOut.find(decl.name);
                if (it == producerOut.end()) continue;   // unmatched; not our check
                std::vector<GLint> producerDimensions =
                    it->second.arrayDimensions;
                std::vector<GLint> consumerDimensions =
                    decl.arrayDimensions;
                if (pair.consumer->stage == GL_GEOMETRY_SHADER &&
                    !consumerDimensions.empty()) {
                    consumerDimensions.erase(consumerDimensions.begin());
                }
                if (it->second.type != decl.type ||
                    (hasGeometryShader4LinkView &&
                     producerDimensions != consumerDimensions)) {
                    varyingMismatch = true;
                    mismatchMsg = std::string("varying '") + decl.name + "' type/shape mismatch: "
                        + std::string(pair.producerName) + " stage outputs type 0x" +
                        [&]{ char b[12]; std::snprintf(b, sizeof(b), "%04x", it->second.type); return std::string(b); }()
                        + ", " + std::string(pair.consumerName) + " stage inputs type 0x" +
                        [&]{ char b[12]; std::snprintf(b, sizeof(b), "%04x", decl.type); return std::string(b); }();
                    break;
                }
                // Before GLSL 4.20 a variable leaving one stage and entering
                // the next had to be declared `invariant` in both shaders or
                // in neither (1.10-4.10 §4.6.1); from 4.20 on only the
                // output carries the keyword and an input matches without
                // it. The auxiliary storage qualifiers `centroid` and
                // `sample` must match across the interface (§4.5). The
                // legacy geometry_shader4 link view rewrites qualifiers on
                // its link-local copies, and an ES source follows its own
                // rules.
                const bool invariantMustMatch =
                    it->second.glslVersion > 0 && it->second.glslVersion < 420 &&
                    decl.glslVersion > 0 && decl.glslVersion < 420;
                if (!hasGeometryShader4LinkView &&
                    !it->second.declaredInEsProfile && !decl.declaredInEsProfile &&
                    ((invariantMustMatch && it->second.invariant != decl.invariant) ||
                     it->second.centroid != decl.centroid ||
                     it->second.sample != decl.sample)) {
                    auto qualifierText = [](const GLShaderDeclaration& d) {
                        std::string q;
                        if (d.invariant) q += "invariant ";
                        if (d.centroid) q += "centroid ";
                        if (d.sample) q += "sample ";
                        return q.empty() ? std::string("no qualifier")
                                         : q.substr(0, q.size() - 1);
                    };
                    varyingMismatch = true;
                    mismatchMsg = std::string("varying '") + decl.name +
                        "' qualifier mismatch: " + std::string(pair.producerName) +
                        " stage declares " + qualifierText(it->second) + ", " +
                        std::string(pair.consumerName) + " stage declares " +
                        qualifierText(decl);
                    break;
                }
            }
            if (varyingMismatch) break;
        }
        if (varyingMismatch) {
            programObject->linkLog = mismatchMsg;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }
    // ─── End stage-to-stage varying type check ───────────────────────

    // ─── Cross-stage uniform type consistency (GL 4.6 §7.4.1) ────────
    //
    // When two stages declare a uniform with the same name, the types
    // must match. CTS `shader_image_load_store.negative-linkErrors`
    // attaches a VS with `uniform image1D g_image` and an FS with
    // `uniform image2D g_image` and expects the link to fail with a
    // type mismatch diagnostic. Our varying check above walks inputs
    // vs outputs; uniforms are a separate namespace and need their
    // own pass.
    //
    // We iterate every (shader_A, shader_B) pair and look for same-
    // named entries in `declaredUniforms` with mismatched types.
    {
        std::vector<const GLShaderObject*> attachedStages;
        if (vertexShader != nullptr)       attachedStages.push_back(vertexShader);
        if (tessControlShader != nullptr)  attachedStages.push_back(tessControlShader);
        if (tessEvalShader != nullptr)     attachedStages.push_back(tessEvalShader);
        if (geometryShader != nullptr)     attachedStages.push_back(geometryShader);
        if (fragmentShader != nullptr)     attachedStages.push_back(fragmentShader);
        if (computeShader != nullptr)      attachedStages.push_back(computeShader);

        bool uniformMismatch = false;
        std::string mismatchMsg;
        struct SeenUniform { GLenum type; GLenum imageFormat; };
        std::unordered_map<std::string, SeenUniform> seenUniforms;
        for (const GLShaderObject* stage : attachedStages) {
            if (uniformMismatch) break;
            for (const auto& u : stage->declaredUniforms) {
                // Skip built-ins and synthesized compat-rewrite
                // uniforms (appgl_ModelViewMatrix etc.).
                if (u.name.compare(0, 3, "gl_") == 0) continue;
                if (u.name.compare(0, 6, "appgl_") == 0) continue;
                auto it = seenUniforms.find(u.name);
                if (it == seenUniforms.end()) {
                    seenUniforms[u.name] = {u.type, u.imageFormat};
                } else if (it->second.type != u.type) {
                    uniformMismatch = true;
                    mismatchMsg = std::string("uniform '") + u.name +
                        "' type mismatch across stages: seen type 0x" +
                        [&]{ char b[12]; std::snprintf(b, sizeof(b), "%04x", it->second.type); return std::string(b); }()
                        + ", new type 0x" +
                        [&]{ char b[12]; std::snprintf(b, sizeof(b), "%04x", u.type); return std::string(b); }();
                    break;
                } else if (it->second.imageFormat != 0 && u.imageFormat != 0 &&
                           it->second.imageFormat != u.imageFormat) {
                    // GL 4.6 §4.4.8.2: if both stages specify a
                    // layout(IMAGE_FORMAT) qualifier, they must agree.
                    // Unspecified on either side is silently allowed
                    // (the other side's spec wins).
                    uniformMismatch = true;
                    mismatchMsg = std::string("image uniform '") + u.name +
                        "' layout format mismatch across stages: seen 0x" +
                        [&]{ char b[12]; std::snprintf(b, sizeof(b), "%04x", it->second.imageFormat); return std::string(b); }()
                        + ", new 0x" +
                        [&]{ char b[12]; std::snprintf(b, sizeof(b), "%04x", u.imageFormat); return std::string(b); }();
                    break;
                }
            }
        }
        if (uniformMismatch) {
            programObject->linkLog = mismatchMsg;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }
    // ─── End cross-stage uniform type consistency check ──────────────

    // ─── Tess-eval primitive-mode layout (GL 4.6 §11.2.3) ────────────
    //
    // A tessellation evaluation shader MUST specify exactly one of
    // `layout(triangles)`, `layout(quads)`, or `layout(isolines)` as
    // its input primitive mode. The spec says this is a LINK-time
    // error (not compile-time), and CTS
    // `tessellation_shader.compilation_and_linking_errors.
    // te_lacking_primitive_mode_declaration` expects compile to
    // succeed and link to fail for a tess-eval shader that lacks the
    // directive.
    //
    // Glslang's `TProgram::link` happens to raise the error at
    // single-stage compile (we work around that in
    // `ShaderTranslator::compileGLSL`). So we have to re-check the
    // rule here at actual program link time.
    if (tessEvalShader != nullptr) {
        const std::string& src = tessEvalShader->source;
        bool ok = false;
        if (src.empty() && !tessEvalShader->spirv.empty()) {
            ok = tessEvalSpirvHasPrimitiveMode(*tessEvalShader);
        } else {
        // Strip comments so `// layout(triangles)` doesn't satisfy
        // the check. Reuse a lightweight copy here — the scan is
        // per-link, so cost is negligible.
        auto strip = [](const std::string& in) {
            std::string out;
            out.reserve(in.size());
            for (std::size_t i = 0; i < in.size(); ) {
                if (i + 1 < in.size() && in[i] == '/' && in[i + 1] == '/') {
                    while (i < in.size() && in[i] != '\n') { ++i; }
                } else if (i + 1 < in.size() && in[i] == '/' && in[i + 1] == '*') {
                    i += 2;
                    while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/')) ++i;
                    if (i + 1 < in.size()) i += 2;
                } else {
                    out.push_back(in[i]);
                    ++i;
                }
            }
            return out;
        };
        const std::string clean = strip(src);
        // We need a `layout(...)` directive with one of the three
        // primitive-mode tokens, followed by an `in` keyword (not
        // specifically required by the spec — `layout(triangles)
        // in;` is the canonical form, but `layout(triangles);` and
        // `layout(triangles) in;` are both legal). We only need to
        // see the token inside a `layout(...)` paren; spec also
        // permits `layout(triangles, equal_spacing, ccw) in;` with
        // multiple qualifiers.
        auto hasPrimMode = [&](const std::string& tok) -> bool {
            std::size_t pos = 0;
            while (pos < clean.size()) {
                std::size_t lp = clean.find("layout", pos);
                if (lp == std::string::npos) return false;
                // word-boundary
                bool leftOk = (lp == 0) ||
                    !(std::isalnum(static_cast<unsigned char>(clean[lp - 1])) ||
                      clean[lp - 1] == '_');
                bool rightOk = (lp + 6 >= clean.size()) ||
                    !(std::isalnum(static_cast<unsigned char>(clean[lp + 6])) ||
                      clean[lp + 6] == '_');
                if (!leftOk || !rightOk) { pos = lp + 1; continue; }
                std::size_t op = clean.find('(', lp);
                if (op == std::string::npos) return false;
                std::size_t cp = clean.find(')', op);
                if (cp == std::string::npos) return false;
                std::string inner = clean.substr(op + 1, cp - op - 1);
                // Tokenize inner and check for tok as a complete word.
                std::size_t tp = inner.find(tok);
                while (tp != std::string::npos) {
                    bool lOk = (tp == 0) ||
                        !(std::isalnum(static_cast<unsigned char>(inner[tp - 1])) ||
                          inner[tp - 1] == '_');
                    bool rOk = (tp + tok.size() >= inner.size()) ||
                        !(std::isalnum(static_cast<unsigned char>(inner[tp + tok.size()])) ||
                          inner[tp + tok.size()] == '_');
                    if (lOk && rOk) return true;
                    tp = inner.find(tok, tp + 1);
                }
                pos = cp + 1;
            }
            return false;
        };
        ok = hasPrimMode("triangles") ||
             hasPrimMode("quads") ||
             hasPrimMode("isolines");
        }
        if (!ok) {
            programObject->linkLog =
                "ERROR: Linking tessellation evaluation stage: "
                "At least one shader must specify an input layout primitive";
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }
    // ─── End tess-eval primitive-mode check ──────────────────────────

    // ─── Geometry-stage layout declarations (GL 4.6 §11.3.4.1;
    //     GLSL 1.50 §2.11.2, §4.3.8.1, §4.3.8.2) ─────────────────────
    //
    //     Marker: APPGL-LANE2-GS-LINK
    //
    // GLSL 1.50 §2.11.2 (Program Objects): "Linking will also fail if
    // the program object contains objects to form a geometry shader …
    // and … the input primitive type, output primitive type, or
    // maximum output vertex count is not specified in any compiled
    // geometry shader object".
    //
    // §4.3.8.1 (Input Layout Qualifiers): "At least one geometry shader
    // (compilation unit) in a program must declare an input layout …
    // It is not required that all geometry shaders in a program declare
    // an input layout." §4.3.8.2 says the same of the output primitive
    // and of `max_vertices`.
    //
    // So the rule is PROGRAM-WIDE and a LINK-time error, never a
    // compile-time one — exactly the tess-eval situation handled above.
    // Until FR1 the rejection happened by accident, at the WRONG stage:
    // `TProgram::link()` inside `ShaderTranslator::compileGLSL` ran
    // `TIntermediate::finalCheck` and failed `glCompileShader`.
    // `injectMissingGeometryStageLayoutsForGlslang` now synthesises the
    // missing declarations into the glslang-visible copy so compilation
    // correctly succeeds — which left NOTHING rejecting the program at
    // all, turning three false rejects into false accepts
    // (`spec@glsl-1.50@linker@gs-must-specify-{input-type,output-type,
    // max-vertices}` each reported "shader link error expected, but it
    // was successful!"). Restore the rejection here, at the stage the
    // spec names, scanning `GLShaderObject::source` — the user's
    // unmodified text, which `glShaderSource` writes and no compile-time
    // rewrite touches (GLContextShaderObjects.inc.mm:88).
    //
    // Gated OFF for ARB_geometry_shader4 programs: those legitimately
    // carry no layout qualifiers — the primitive types and vertex count
    // come from `glProgramParameteriARB` — and
    // `prepareGeometryShader4LinkView` above already validates them and
    // rewrites the source. `attemptUsesArbGeometryShader4LinkView` is
    // computed at :35-44 from the ORIGINAL attached sources, before any
    // rewrite, which is why it is the right gate here.
    if (geometryShader != nullptr && !attemptUsesArbGeometryShader4LinkView) {
        // SPIR-V geometry stages carry their execution modes in the
        // module, not in scannable GLSL; a program mixing SPIR-V and
        // GLSL is already illegal (ARB_gl_spirv), so require every
        // geometry unit to be GLSL source before enforcing the rule.
        bool allUnitsAreGlslSource = !geometryShaderObjects.empty();
        for (const GLShaderObject* stage : geometryShaderObjects) {
            if (stage == nullptr || stage->isSpirvBinary ||
                stage->source.empty()) {
                allUnitsAreGlslSource = false;
                break;
            }
        }
        if (allUnitsAreGlslSource) {
            GeometryStageLayoutPresence programWide;
            for (const GLShaderObject* stage : geometryShaderObjects) {
                // Preprocess before scanning, same reasoning as the
                // compile-side injector: a macro-spelled qualifier must
                // count as present, or this check rejects programs glslang
                // itself compiles cleanly.
                const std::string expandedUnit =
                    preprocessGeometrySourceForLayoutScan(stage->source);
                const GeometryStageLayoutPresence unit =
                    scanGeometryStageLayouts(expandedUnit.empty()
                        ? std::string_view(stage->source)
                        : std::string_view(expandedUnit));
                programWide.inputPrimitive =
                    programWide.inputPrimitive || unit.inputPrimitive;
                programWide.outputPrimitive =
                    programWide.outputPrimitive || unit.outputPrimitive;
                programWide.maxVertices =
                    programWide.maxVertices || unit.maxVertices;
            }
            if (!programWide.complete()) {
                // Reuse verbatim the three diagnostics glslang used to
                // emit for these programs, so the only thing that
                // changes is the STAGE at which they are raised.
                const char* missing =
                    !programWide.inputPrimitive
                        ? "an input layout primitive"
                        : (!programWide.outputPrimitive
                               ? "an output layout primitive"
                               : "a layout(max_vertices = value)");
                programObject->linkLog =
                    std::string(
                        "ERROR: Linking geometry stage: "
                        "At least one shader must specify ") + missing;
                programObject->linked = false;
                if (std::getenv("APPGL_TRACE_GLSLANG") != nullptr) {
                    std::fprintf(stderr,
                        "[APPGL-LANE2-GS-LINK] reject units=%zu in=%d out=%d "
                        "max_vertices=%d\n",
                        geometryShaderObjects.size(),
                        programWide.inputPrimitive ? 1 : 0,
                        programWide.outputPrimitive ? 1 : 0,
                        programWide.maxVertices ? 1 : 0);
                }
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog,
                    "", false
                });
                return false;
            }
        }
    }
    // ─── End geometry-stage layout declaration check ─────────────────

    // ─── Tess-control output patch vertex count (GL 4.6 §11.2.1) ─────
    //
    // TCS specifies output patch vertex count via
    // `layout(vertices = N) out;` where `N ∈ [1, MAX_PATCH_VERTICES]`.
    // A value of 0 or > MAX_PATCH_VERTICES is a LINK-time error.
    // CTS `tessellation_shader.compilation_and_linking_errors.
    // tc_invalid_output_patch_vertex_count` tests both 0 and 33 (above
    // the 32 limit) and expects link to fail.
    //
    // Glslang catches 0 at parse time (raises "vertices : must be
    // greater than 0") so that subcase fails at compile, which is
    // what the test expects ("Compilation failed as allowed"). The 33
    // subcase compiles fine (glslang accepts values up to INT_MAX)
    // and we need to fail it here at link time.
    //
    // The count may be declared by any tessellation control object of the
    // program, not only by the last one attached: each object's source is
    // read.
    for (const GLShaderObject* tessControlUnit : tessControlShaderObjects) {
        if (tessControlUnit == nullptr) continue;
        const std::string& src = tessControlUnit->source;
        auto strip = [](const std::string& in) {
            std::string out;
            out.reserve(in.size());
            for (std::size_t i = 0; i < in.size(); ) {
                if (i + 1 < in.size() && in[i] == '/' && in[i + 1] == '/') {
                    while (i < in.size() && in[i] != '\n') { ++i; }
                } else if (i + 1 < in.size() && in[i] == '/' && in[i + 1] == '*') {
                    i += 2;
                    while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/')) ++i;
                    if (i + 1 < in.size()) i += 2;
                } else {
                    out.push_back(in[i]);
                    ++i;
                }
            }
            return out;
        };
        const std::string clean = strip(src);
        // Search for `layout ( ... vertices <ws>*=<ws>* N ...)`.
        std::size_t pos = 0;
        int verticesN = -1;
        while (pos < clean.size()) {
            std::size_t lp = clean.find("layout", pos);
            if (lp == std::string::npos) break;
            bool leftOk = (lp == 0) ||
                !(std::isalnum(static_cast<unsigned char>(clean[lp - 1])) ||
                  clean[lp - 1] == '_');
            bool rightOk = (lp + 6 >= clean.size()) ||
                !(std::isalnum(static_cast<unsigned char>(clean[lp + 6])) ||
                  clean[lp + 6] == '_');
            if (!leftOk || !rightOk) { pos = lp + 1; continue; }
            std::size_t op = clean.find('(', lp);
            if (op == std::string::npos) break;
            std::size_t cp = clean.find(')', op);
            if (cp == std::string::npos) break;
            std::string inner = clean.substr(op + 1, cp - op - 1);
            // Search for `vertices` token inside inner.
            std::size_t vp = inner.find("vertices");
            while (vp != std::string::npos) {
                bool lOk = (vp == 0) ||
                    !(std::isalnum(static_cast<unsigned char>(inner[vp - 1])) ||
                      inner[vp - 1] == '_');
                std::size_t after = vp + 8;
                bool rOk = (after >= inner.size()) ||
                    !(std::isalnum(static_cast<unsigned char>(inner[after])) ||
                      inner[after] == '_');
                if (lOk && rOk) {
                    // Skip whitespace and '='
                    while (after < inner.size() &&
                           std::isspace(static_cast<unsigned char>(inner[after]))) ++after;
                    if (after < inner.size() && inner[after] == '=') {
                        ++after;
                        while (after < inner.size() &&
                               std::isspace(static_cast<unsigned char>(inner[after]))) ++after;
                        // Read integer literal
                        std::size_t ns = after;
                        while (after < inner.size() &&
                               std::isdigit(static_cast<unsigned char>(inner[after]))) ++after;
                        if (after > ns) {
                            verticesN = std::atoi(inner.substr(ns, after - ns).c_str());
                            break;
                        }
                    }
                }
                vp = inner.find("vertices", vp + 1);
            }
            if (verticesN >= 0) break;
            pos = cp + 1;
        }

        if (verticesN > 0) {
            const int maxPatchVertices = 32;  // matches GLCapabilities
            if (verticesN > maxPatchVertices) {
                programObject->linkLog =
                    "ERROR: Linking tessellation control stage: "
                    "layout(vertices=" + std::to_string(verticesN) +
                    ") exceeds GL_MAX_PATCH_VERTICES (" +
                    std::to_string(maxPatchVertices) + ")";
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }
        }
    }
    // ─── End tess-control patch vertex count check ───────────────────

    // ─── gl_PerVertex block redeclaration rules (GLSL 4.60 §7.1.1,
    //     ARB_separate_shader_objects) ─────────────────────────────────
    //
    // Three rules, all decided from one direction-aware scan of each stage:
    // which members its `in gl_PerVertex` / `out gl_PerVertex` redeclarations
    // list, and which members it USES as input (`gl_in[...].m`) or as output
    // (`gl_out[...].m`, or a bare `m`).
    //
    //   R1  Adjacent stages that both redeclare the interface between them
    //       (producer `out`, consumer `in`) must list the same members.
    //       CTS CommonBug_PerVertexValidation's mismatch iterations;
    //       interstage-pervertex-redeclaration-mismatch.
    //   R2  In a separable program holding two or more stages, a stage that
    //       uses a member of gl_PerVertex must have redeclared the block
    //       (ARB_separate_shader_objects: "shader code must redeclare those
    //       blocks prior to use"), and a redeclared block must list every
    //       member the stage uses in that direction. A stage that redeclared
    //       only the OTHER direction is accepted: GLSL 4.60 §7.1 carries no
    //       link-time rule for it (a cross-program mismatch only leaves "the
    //       values passed along the interface undefined"), Mesa links it, and
    //       arb_program_interface_query-resource-query's tess-eval subroutine
    //       program (in block redeclared, bare gl_Position written) needs the
    //       link to succeed; Apple's GL refuses that program, AppGL sides with
    //       the row. The `stageCount >= 2` guard is the whole correctness of
    //       the rule: rendezvous_by_location-3-stages.c builds each stage with
    //       glCreateShaderProgramv, one stage per program, and passes by
    //       design with no redeclaration at all. Rows: the
    //       pervertex-*-{vs,tcs,tes}-out-* family (no redeclaration anywhere,
    //       link error), pervertex-redeclared-in-only-writes-position (one
    //       direction, link success), and CTS CommonBug_PerVertexValidation's
    //       undeclared-in/out iterations (both blocks redeclared, the used
    //       member omitted from one).
    //   R3  If the producer redeclares `out gl_PerVertex`, a consumer that
    //       reads `gl_in[...]` members without redeclaring `in gl_PerVertex`
    //       fails to link (§7.1.1: "does not redeclare that interface block
    //       yet still uses a member of that interface block").
    //       interstage-pervertex-redeclaration-needed. The mirror direction
    //       -- consumer redeclares `in`, producer writes members without
    //       redeclaring `out` -- is the same sentence of the spec but has no
    //       row in any suite (a scan of 2,526 shader_tests found 0) and a
    //       plausible cost on live content (a plain VS feeding a GS that
    //       redeclares gl_in). Deliberately NOT enforced.
    //
    // The scan runs on a source with comments and `#if 0` blocks removed. The
    // previous scan did neither, and took whichever block appeared first as
    // THE redeclaration, so it refused three program classes Apple links: a
    // member named in a comment, a member inside `#if 0`, and a GS that
    // redeclares both blocks and uses a member only its `out` block lists. It
    // also matched the literal token "out gl_PerVertex", so two spaces between
    // the words read as "no redeclaration". ES-profile sources are skipped:
    // `#version 300 es` parsed as 300 >= 150 before.
    //
    // Still coarse on purpose: a member inside a macro body that is never
    // expanded, or under an `#ifdef` that evaluates false, counts as a use
    // and reads as a link error where Apple links. No row exercises either;
    // a preprocessor is the fix, not another special case here.
    {
        struct PerVertexStage {
            const char* name = "";
            std::string clean;
            int version = 0;
            bool es = false;
            bool hasIn = false;
            bool hasOut = false;
            std::set<std::string> in;
            std::set<std::string> out;
            std::set<std::string> usesIn;
            std::set<std::string> usesOut;
        };
        static const char* const kPerVertexMembers[] = {
            "gl_Position", "gl_PointSize", "gl_ClipDistance", "gl_CullDistance"
        };
        auto isIdent = [](unsigned char c) { return std::isalnum(c) != 0 || c == '_'; };
        auto isHSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };

        // `#version N [profile]`: the number, and whether the profile is `es`.
        auto versionOf = [&](const std::string& src, bool* es) -> int {
            *es = false;
            std::size_t q = src.find("#version");
            if (q == std::string::npos) return 0;
            q += 8;
            while (q < src.size() && isHSpace(src[q])) ++q;
            int value = 0;
            bool any = false;
            while (q < src.size() && std::isdigit(static_cast<unsigned char>(src[q]))) {
                value = value * 10 + (src[q] - '0');
                ++q;
                any = true;
            }
            while (q < src.size() && isHSpace(src[q])) ++q;
            if (q + 1 < src.size() && src[q] == 'e' && src[q + 1] == 's' &&
                (q + 2 >= src.size() || !isIdent(static_cast<unsigned char>(src[q + 2])))) {
                *es = true;
            }
            return any ? value : 0;
        };

        // Blank every line from `#if 0` to its matching `#endif`, or to the
        // `#else`/`#elif` at the block's own depth (whose branch is then live).
        // Nested conditionals inside the dead region are counted so an inner
        // `#endif` cannot end it. Lines stay in place so nothing else shifts.
        auto stripIfZeroBlocks = [&](const std::string& src) {
            std::string result;
            result.reserve(src.size());
            int dead = 0;
            std::size_t pos = 0;
            while (pos < src.size()) {
                std::size_t eol = src.find('\n', pos);
                if (eol == std::string::npos) eol = src.size();
                const std::string_view line(src.data() + pos, eol - pos);
                std::size_t i = 0;
                while (i < line.size() && isHSpace(line[i])) ++i;
                std::string_view rest;
                const bool directive = i < line.size() && line[i] == '#';
                if (directive) {
                    ++i;
                    while (i < line.size() && isHSpace(line[i])) ++i;
                    rest = line.substr(i);
                }
                auto keyword = [&](const char* kw) {
                    const std::size_t n = std::strlen(kw);
                    return rest.size() >= n && rest.compare(0, n, kw) == 0 &&
                        (rest.size() == n || !isIdent(static_cast<unsigned char>(rest[n])));
                };
                bool emit = dead == 0;
                if (directive) {
                    if (dead == 0) {
                        if (keyword("if")) {
                            std::size_t e = 2;
                            while (e < rest.size() && isHSpace(rest[e])) ++e;
                            if (e < rest.size() && rest[e] == '0' &&
                                (e + 1 >= rest.size() ||
                                 !std::isalnum(static_cast<unsigned char>(rest[e + 1])))) {
                                dead = 1;
                                emit = false;
                            }
                        }
                    } else {
                        if (keyword("if") || keyword("ifdef") || keyword("ifndef")) {
                            ++dead;
                        } else if (keyword("endif")) {
                            --dead;
                        } else if (dead == 1 && (keyword("else") || keyword("elif"))) {
                            dead = 0;
                        }
                        emit = false;
                    }
                }
                if (emit) result.append(line.data(), line.size());
                if (eol < src.size()) result.push_back('\n');
                pos = eol + 1;
            }
            return result;
        };

        // Every `in`/`out` gl_PerVertex redeclaration: its members go to the
        // set of its direction; the span of each block is returned so member
        // DECLARATIONS inside it are not later counted as uses.
        auto collectBlocks = [&](PerVertexStage& st) {
            std::vector<std::pair<std::size_t, std::size_t>> spans;
            const std::string& src = st.clean;
            std::size_t pos = 0;
            while ((pos = src.find("gl_PerVertex", pos)) != std::string::npos) {
                const std::size_t end = pos + 12;
                const bool leftBoundary = pos == 0 || !isIdent(static_cast<unsigned char>(src[pos - 1]));
                const bool rightBoundary = end >= src.size() || !isIdent(static_cast<unsigned char>(src[end]));
                if (!leftBoundary || !rightBoundary) { pos = end; continue; }
                std::size_t q = pos;
                while (q > 0 && std::isspace(static_cast<unsigned char>(src[q - 1]))) --q;
                std::size_t qs = q;
                while (qs > 0 && isIdent(static_cast<unsigned char>(src[qs - 1]))) --qs;
                const std::string_view prev(src.data() + qs, q - qs);
                const bool isIn = prev == "in";
                const bool isOut = prev == "out";
                if (!isIn && !isOut) { pos = end; continue; }
                const std::size_t open = src.find('{', end);
                if (open == std::string::npos) break;
                bool onlySpace = true;
                for (std::size_t k = end; k < open; ++k) {
                    if (!std::isspace(static_cast<unsigned char>(src[k]))) { onlySpace = false; break; }
                }
                if (!onlySpace) { pos = end; continue; }
                const std::size_t close = src.find('}', open);
                if (close == std::string::npos) break;
                spans.emplace_back(pos, close + 1);
                std::set<std::string>& members = isIn ? st.in : st.out;
                (isIn ? st.hasIn : st.hasOut) = true;
                // Each member is `<qualifiers?> <type> <name> [array]?;` -- the
                // right-most identifier once any `[` suffix is dropped.
                const std::string body = src.substr(open + 1, close - open - 1);
                std::size_t p = 0;
                while (p < body.size()) {
                    const std::size_t semi = body.find(';', p);
                    if (semi == std::string::npos) break;
                    std::string stmt = body.substr(p, semi - p);
                    p = semi + 1;
                    const std::size_t lb = stmt.find('[');
                    if (lb != std::string::npos) stmt.resize(lb);
                    std::size_t rend = stmt.size();
                    while (rend > 0 && std::isspace(static_cast<unsigned char>(stmt[rend - 1]))) --rend;
                    std::size_t rstart = rend;
                    while (rstart > 0 && isIdent(static_cast<unsigned char>(stmt[rstart - 1]))) --rstart;
                    if (rstart < rend) members.insert(stmt.substr(rstart, rend - rstart));
                }
                pos = close + 1;
            }
            return spans;
        };

        // Every use of a gl_PerVertex member outside a redeclaration, by
        // direction: `gl_in[...].m` is input, `gl_out[...].m` and a bare `m`
        // are output. The index expression may nest brackets.
        auto collectUses = [&](PerVertexStage& st,
                               const std::vector<std::pair<std::size_t, std::size_t>>& spans) {
            const std::string& src = st.clean;
            auto inSpan = [&](std::size_t at) {
                for (const auto& sp : spans) {
                    if (at >= sp.first && at < sp.second) return true;
                }
                return false;
            };
            for (const char* member : kPerVertexMembers) {
                const std::size_t len = std::strlen(member);
                std::size_t pos = 0;
                while ((pos = src.find(member, pos)) != std::string::npos) {
                    const std::size_t end = pos + len;
                    const bool leftBoundary = pos == 0 || !isIdent(static_cast<unsigned char>(src[pos - 1]));
                    const bool rightBoundary = end >= src.size() || !isIdent(static_cast<unsigned char>(src[end]));
                    if (!leftBoundary || !rightBoundary || inSpan(pos)) { pos = end; continue; }
                    std::size_t q = pos;
                    while (q > 0 && std::isspace(static_cast<unsigned char>(src[q - 1]))) --q;
                    if (q > 0 && src[q - 1] == '.') {
                        std::size_t r = q - 1;
                        while (r > 0 && std::isspace(static_cast<unsigned char>(src[r - 1]))) --r;
                        std::string_view owner;
                        if (r > 0 && src[r - 1] == ']') {
                            int depth = 0;
                            std::size_t k = r;
                            while (k > 0) {
                                --k;
                                if (src[k] == ']') {
                                    ++depth;
                                } else if (src[k] == '[' && --depth == 0) {
                                    break;
                                }
                            }
                            std::size_t e = k;
                            while (e > 0 && std::isspace(static_cast<unsigned char>(src[e - 1]))) --e;
                            std::size_t b = e;
                            while (b > 0 && isIdent(static_cast<unsigned char>(src[b - 1]))) --b;
                            owner = std::string_view(src.data() + b, e - b);
                        }
                        if (owner == "gl_in") {
                            st.usesIn.insert(member);
                        } else if (owner == "gl_out") {
                            st.usesOut.insert(member);
                        }
                        // Any other owner is not a gl_PerVertex instance (gl_ names
                        // are reserved, so no user struct can carry the member).
                    } else {
                        st.usesOut.insert(member);
                    }
                    pos = end;
                }
            }
        };

        // Pipeline order. Every compilation unit of a stage contributes: §7.1.1
        // defines the interface over "all compilation units" of each stage.
        std::vector<PerVertexStage> chain;
        auto addStage = [&](const std::vector<GLShaderObject*>& objects, const char* name) {
            if (objects.empty()) return;
            PerVertexStage st;
            st.name = name;
            std::string joined;
            for (const GLShaderObject* object : objects) {
                joined += object->source;
                joined.push_back('\n');
            }
            st.version = versionOf(joined, &st.es);
            st.clean = stripIfZeroBlocks(stripGlslCommentsForAppglValidation(joined));
            const auto spans = collectBlocks(st);
            collectUses(st, spans);
            chain.push_back(std::move(st));
        };
        addStage(vertexShaderObjects, "vertex");
        addStage(tessControlShaderObjects, "tess-control");
        addStage(tessEvalShaderObjects, "tess-eval");
        addStage(geometryShaderObjects, "geometry");

        auto failLink = [&](std::string message) {
            programObject->linkLog = std::move(message);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        };
        // gl_PerVertex does not exist before GLSL 1.50 (there is nothing to
        // redeclare; pervertex-pointsize-vs-out-fs-140 expects its link to
        // succeed) and the rules are desktop-only.
        auto desktop150 = [](const PerVertexStage& st) { return !st.es && st.version >= 150; };

        for (std::size_t i = 1; i < chain.size(); ++i) {
            const PerVertexStage& producer = chain[i - 1];
            const PerVertexStage& consumer = chain[i];
            if (!desktop150(producer) || !desktop150(consumer)) continue;
            if (producer.hasOut && consumer.hasIn && producer.out != consumer.in) {
                return failLink(std::string("gl_PerVertex block redeclaration mismatch between ") +
                                producer.name + " and " + consumer.name + " stages");
            }
            if (producer.hasOut && !consumer.hasIn && !consumer.usesIn.empty()) {
                return failLink(std::string(consumer.name) + " stage reads gl_in[]." +
                                *consumer.usesIn.begin() +
                                " without redeclaring the gl_PerVertex input block while the " +
                                producer.name +
                                " stage redeclares its gl_PerVertex output block (GLSL 4.60"
                                " section 7.1.1: a shader that does not redeclare a built-in"
                                " block another shader redeclares must not use its members)");
            }
        }

        if (programObject->separable) {
            std::size_t stageCount = chain.size();
            if (fragmentShader != nullptr) ++stageCount;
            if (stageCount >= 2) {
                for (const PerVertexStage& st : chain) {
                    if (!desktop150(st)) continue;
                    // R2: a block the stage redeclared must list the member; a
                    // block it did not redeclare is only an error when the stage
                    // redeclared neither direction.
                    const bool redeclaredAny = st.hasIn || st.hasOut;
                    for (const std::string& member : st.usesIn) {
                        if (st.hasIn ? st.in.count(member) != 0 : redeclaredAny) continue;
                        return failLink(std::string("separable program: ") + st.name +
                                        " stage reads gl_in[]." + member +
                                        " without redeclaring the gl_PerVertex input block that"
                                        " contains it (ARB_separate_shader_objects: a separable"
                                        " program fails to link if any shader uses a built-in block"
                                        " member not found in the redeclaration of that block)");
                    }
                    for (const std::string& member : st.usesOut) {
                        if (st.hasOut ? st.out.count(member) != 0 : redeclaredAny) continue;
                        return failLink(std::string("separable program: ") + st.name +
                                        " stage uses " + member +
                                        " without redeclaring the gl_PerVertex output block that"
                                        " contains it (ARB_separate_shader_objects: a separable"
                                        " program fails to link if any shader uses a built-in block"
                                        " member not found in the redeclaration of that block)");
                    }
                }
            }
        }
    }
    // ─── End gl_PerVertex redeclaration rules ───────────────────────

    // ─── Per-stage atomic-counter / atomic-counter-buffer limits ────
    //
    // GL 4.6 §7.6.3 + Table 23.66: each shader stage has its own cap
    // on the number of atomic-counter uniforms it may declare
    // (MAX_{VERTEX,FRAGMENT,GEOMETRY,...}_ATOMIC_COUNTERS) and
    // on the number of distinct atomic-counter buffers the stage
    // can bind to (the `*_ATOMIC_COUNTER_BUFFERS` counterpart).
    // `linking.more_ACs_in_GS_than_supported` +
    // `linking.more_ACBs_in_GS_than_supported` query the GS caps,
    // create a GS that overshoots by one, and assert link failure.
    // Keep this as a general cap check so lifting GS atomic support
    // does not silently accept shaders above the published limits.
    //
    // Every element of an atomic_uint array is a counter of its own (the
    // array is stored element by element, each at its own offset), so an
    // array of arrays counts the product of its dimensions against these
    // limits. The declaration scan keeps only the outermost dimension in
    // arraySize and the whole shape in arrayDimensions.
    auto atomicCounterElements = [&arrayElementCount](const GLShaderDeclaration& decl) -> std::size_t {
        const GLint outermost = decl.arraySize > 0 ? decl.arraySize : 1;
        return static_cast<std::size_t>(arrayElementCount(decl.arrayDimensions, outermost));
    };
    if (geometryShader != nullptr) {
        std::size_t gsAtomicCounters = 0;
        std::unordered_set<GLint> gsAtomicBindings;
        for (const auto& decl : geometryShader->declaredUniforms) {
            if (decl.type != GL_UNSIGNED_INT_ATOMIC_COUNTER) continue;
            gsAtomicCounters += atomicCounterElements(decl);
            if (decl.explicitBinding >= 0) {
                gsAtomicBindings.insert(decl.explicitBinding);
            }
        }
        GLint maxAtomic = 0, maxAtomicBufs = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(GL_MAX_GEOMETRY_ATOMIC_COUNTERS, &maxAtomic);
            impl_->capabilities->queryInteger(GL_MAX_GEOMETRY_ATOMIC_COUNTER_BUFFERS, &maxAtomicBufs);
        }
        if (static_cast<GLint>(gsAtomicCounters) > maxAtomic) {
            programObject->linkLog = "geometry shader atomic-counter count "
                + std::to_string(gsAtomicCounters) + " exceeds MAX_GEOMETRY_ATOMIC_COUNTERS="
                + std::to_string(maxAtomic);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
        if (static_cast<GLint>(gsAtomicBindings.size()) > maxAtomicBufs) {
            programObject->linkLog = "geometry shader atomic-counter-buffer count "
                + std::to_string(gsAtomicBindings.size())
                + " exceeds MAX_GEOMETRY_ATOMIC_COUNTER_BUFFERS="
                + std::to_string(maxAtomicBufs);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }
    // Every stage has the same pair of caps the geometry block above
    // enforces; a counter buffer count above MAX_<STAGE>_ATOMIC_COUNTER_BUFFERS
    // is a link error for that stage too (GL 4.6 §7.6.3, Table 23.66).
    {
        struct StageCaps { const GLShaderObject* shader; const char* name; GLenum counters; GLenum buffers; };
        const StageCaps stageCaps[] = {
            { vertexShader, "vertex", GL_MAX_VERTEX_ATOMIC_COUNTERS, GL_MAX_VERTEX_ATOMIC_COUNTER_BUFFERS },
            { tessControlShader, "tessellation control", GL_MAX_TESS_CONTROL_ATOMIC_COUNTERS, GL_MAX_TESS_CONTROL_ATOMIC_COUNTER_BUFFERS },
            { tessEvalShader, "tessellation evaluation", GL_MAX_TESS_EVALUATION_ATOMIC_COUNTERS, GL_MAX_TESS_EVALUATION_ATOMIC_COUNTER_BUFFERS },
            { fragmentShader, "fragment", GL_MAX_FRAGMENT_ATOMIC_COUNTERS, GL_MAX_FRAGMENT_ATOMIC_COUNTER_BUFFERS },
            { computeShader, "compute", GL_MAX_COMPUTE_ATOMIC_COUNTERS, GL_MAX_COMPUTE_ATOMIC_COUNTER_BUFFERS },
            // GL_EXT_mesh_shader 7.7 and 11.1.3.6.
            { taskStageShader, "task", GL_MAX_TASK_ATOMIC_COUNTERS_EXT, GL_MAX_TASK_ATOMIC_COUNTER_BUFFERS_EXT },
            { meshStageShader, "mesh", GL_MAX_MESH_ATOMIC_COUNTERS_EXT, GL_MAX_MESH_ATOMIC_COUNTER_BUFFERS_EXT },
        };
        for (const StageCaps& sc : stageCaps) {
            if (sc.shader == nullptr) continue;
            std::size_t stageCounters = 0;
            std::unordered_set<GLint> stageBindings;
            for (const auto& decl : sc.shader->declaredUniforms) {
                if (decl.type != GL_UNSIGNED_INT_ATOMIC_COUNTER) continue;
                stageCounters += atomicCounterElements(decl);
                if (decl.explicitBinding >= 0) {
                    stageBindings.insert(decl.explicitBinding);
                }
            }
            if (stageCounters == 0) continue;
            GLint maxCounters = 0, maxBuffers = 0;
            if (impl_->capabilities != nullptr) {
                impl_->capabilities->queryInteger(sc.counters, &maxCounters);
                impl_->capabilities->queryInteger(sc.buffers, &maxBuffers);
            }
            // A stage whose caps read zero is one this context does not
            // offer (the task and mesh stages without their extension); every
            // stage it runs publishes what it serves, and the check holds a
            // program to that.
            if (maxCounters <= 0 && maxBuffers <= 0) continue;
            const char* what = nullptr;
            std::string message;
            if (static_cast<GLint>(stageCounters) > maxCounters) {
                message = std::string(sc.name) + " shader atomic-counter count "
                    + std::to_string(stageCounters) + " exceeds the stage's maximum of "
                    + std::to_string(maxCounters);
                what = "counters";
            } else if (static_cast<GLint>(stageBindings.size()) > maxBuffers) {
                message = std::string(sc.name) + " shader atomic-counter-buffer count "
                    + std::to_string(stageBindings.size()) + " exceeds the stage's maximum of "
                    + std::to_string(maxBuffers);
                what = "buffers";
            }
            if (what != nullptr) {
                programObject->linkLog = std::move(message);
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }
        }
    }
    // The combined limits cover every attached stage together (GL 4.6
    // §7.6.3, MAX_COMBINED_ATOMIC_COUNTERS and
    // MAX_COMBINED_ATOMIC_COUNTER_BUFFERS): a vertex stage and a fragment
    // stage each within their own cap can still exceed the program's. A
    // buffer used by two stages counts once per stage against the combined
    // limit, as the extension defines it, so the sum runs over the stages'
    // own buffer counts rather than over distinct bindings.
    {
        std::size_t combinedCounters = 0;
        std::size_t combinedBuffers = 0;
        for (const GLShaderObject* stage : attachedShaderObjects) {
            if (stage == nullptr) continue;
            std::unordered_set<GLint> stageBindings;
            for (const auto& decl : stage->declaredUniforms) {
                if (decl.type != GL_UNSIGNED_INT_ATOMIC_COUNTER) continue;
                combinedCounters += atomicCounterElements(decl);
                if (decl.explicitBinding >= 0) {
                    stageBindings.insert(decl.explicitBinding);
                }
            }
            combinedBuffers += stageBindings.size();
        }
        GLint maxCombined = 0, maxCombinedBufs = 0;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(GL_MAX_COMBINED_ATOMIC_COUNTERS, &maxCombined);
            impl_->capabilities->queryInteger(GL_MAX_COMBINED_ATOMIC_COUNTER_BUFFERS, &maxCombinedBufs);
        }
        if (maxCombined > 0 && static_cast<GLint>(combinedCounters) > maxCombined) {
            programObject->linkLog = "atomic-counter count across stages "
                + std::to_string(combinedCounters) + " exceeds MAX_COMBINED_ATOMIC_COUNTERS="
                + std::to_string(maxCombined);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
        if (maxCombinedBufs > 0 && static_cast<GLint>(combinedBuffers) > maxCombinedBufs) {
            programObject->linkLog = "atomic-counter-buffer count across stages "
                + std::to_string(combinedBuffers)
                + " exceeds MAX_COMBINED_ATOMIC_COUNTER_BUFFERS="
                + std::to_string(maxCombinedBufs);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            return false;
        }
    }
    // ─── End AC / ACB limits check ──────────────────────────────────

    // ─── Subroutine uniform location validation (GL 4.6 §7.9) ───
    //
    // CTS `explicit_uniform_location.subroutine-loc-negative-link-*`
    // asserts that glLinkProgram sets GL_LINK_STATUS=FALSE when
    // any of the following appears in a subroutine uniform
    // declaration (per stage, independently):
    //   (a) Two `layout(location=N)` subroutine uniforms collide
    //       on the same location (or overlapping array ranges).
    //   (b) A `layout(location=N)` subroutine uniform's base
    //       location, or any location its array occupies, is
    //       >= GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS.
    //   (c) The linked program's total subroutine-uniform
    //       location count (sum of arraySizes + implicit) in
    //       any stage exceeds GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS.
    //
    // Parse `layout(location=K) subroutine uniform TYPE NAME [N];`
    // declarations straight from each attached shader's source.
    // We can't rely on `resourceSubroutineUniforms[]` here because
    // that table is populated *after* `linked = true` (see the
    // resource-introspection block below). This parse is
    // intentionally lightweight — just locations, array sizes,
    // and layout pins — and mirrors the full scanner in
    // `scanSubroutineDeclarations` for the pieces it needs.
    {
        GLint maxSrUnifLoc = 1024;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(
                GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS, &maxSrUnifLoc);
        }
        GLint maxSubroutines = 1024;
        if (impl_->capabilities != nullptr) {
            impl_->capabilities->queryInteger(GL_MAX_SUBROUTINES, &maxSubroutines);
        }
        // Per-stage parse. Returns false + sets linkLog on first
        // spec violation (so the link fails with a descriptive
        // message).
        auto stripComments = [](const std::string& s) {
            std::string out;
            out.reserve(s.size());
            for (std::size_t i = 0; i < s.size();) {
                if (i + 1 < s.size() && s[i] == '/' && s[i + 1] == '/') {
                    while (i < s.size() && s[i] != '\n') ++i;
                } else if (i + 1 < s.size() && s[i] == '/' && s[i + 1] == '*') {
                    i += 2;
                    while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/')) ++i;
                    if (i + 1 < s.size()) i += 2;
                } else {
                    out += s[i++];
                }
            }
            return out;
        };
        auto isIdentCh = [](unsigned char c) {
            return std::isalnum(c) || c == '_';
        };
        auto validateStage = [&](const std::string& sourceIn) -> bool {
            const std::string src = stripComments(sourceIn);
            SubroutineLayoutConstants layoutConstants;
            std::unordered_set<GLint> usedLocations;
            std::unordered_set<GLint> usedIndices;
            std::size_t totalLocations = 0;
            std::size_t totalSubroutines = 0;
            const std::string kw = "subroutine";
            std::size_t pos = 0;
            while ((pos = src.find(kw, pos)) != std::string::npos) {
                const bool lb = (pos == 0) ||
                    !isIdentCh(static_cast<unsigned char>(src[pos - 1]));
                const bool rb = (pos + kw.size() < src.size()) &&
                    !isIdentCh(static_cast<unsigned char>(src[pos + kw.size()]));
                if (!lb || !rb) { pos += kw.size(); continue; }
                // Walk backward for `layout(location=K)` qualifier.
                GLint explicitLoc = -1;
                GLint explicitIndex = -1;
                {
                    std::size_t back = pos;
                    while (back > 0 && std::isspace(
                        static_cast<unsigned char>(src[back - 1]))) --back;
                    if (back > 0 && src[back - 1] == ')') {
                        int pd = 1;
                        std::size_t bp = back - 1;
                        while (bp > 0 && pd > 0) {
                            --bp;
                            if (src[bp] == ')') ++pd;
                            else if (src[bp] == '(') --pd;
                        }
                        if (pd == 0 && bp >= 6) {
                            std::size_t lp = bp;
                            while (lp > 0 && std::isspace(
                                static_cast<unsigned char>(src[lp - 1]))) --lp;
                            if (lp >= 6 && src.compare(lp - 6, 6, "layout") == 0) {
                                std::string content = src.substr(
                                    bp + 1, (back - 1) - (bp + 1));
                                std::size_t loc = content.find("location");
                                if (loc != std::string::npos) {
                                    std::size_t eq = content.find('=', loc);
                                    if (eq != std::string::npos) {
                                        std::size_t nb = eq + 1;
                                        while (nb < content.size() &&
                                               std::isspace(static_cast<unsigned char>(content[nb]))) ++nb;
                                        std::size_t ne = nb;
                                        if (ne + 1 < content.size() && content[ne] == '0' &&
                                            (content[ne + 1] == 'x' || content[ne + 1] == 'X')) {
                                            ne += 2;
                                            while (ne < content.size() &&
                                                   std::isxdigit(static_cast<unsigned char>(content[ne]))) ++ne;
                                        } else {
                                            while (ne < content.size() &&
                                                   std::isdigit(static_cast<unsigned char>(content[ne]))) ++ne;
                                        }
                                        if (ne > nb) {
                                            explicitLoc = static_cast<GLint>(
                                                std::strtol(content.substr(nb, ne - nb).c_str(),
                                                            nullptr, 0));
                                        }
                                    }
                                }
                                std::size_t idx = content.find("index");
                                if (idx != std::string::npos) {
                                    std::size_t eq = content.find('=', idx);
                                    if (eq != std::string::npos) {
                                        std::size_t nb = eq + 1;
                                        while (nb < content.size() &&
                                               std::isspace(static_cast<unsigned char>(content[nb]))) ++nb;
                                        std::size_t ne = nb;
                                        if (ne + 1 < content.size() && content[ne] == '0' &&
                                            (content[ne + 1] == 'x' || content[ne + 1] == 'X')) {
                                            ne += 2;
                                            while (ne < content.size() &&
                                                   std::isxdigit(static_cast<unsigned char>(content[ne]))) ++ne;
                                        } else {
                                            while (ne < content.size() &&
                                                   std::isdigit(static_cast<unsigned char>(content[ne]))) ++ne;
                                        }
                                        if (ne > nb) {
                                            explicitIndex = static_cast<GLint>(
                                                std::strtol(content.substr(nb, ne - nb).c_str(),
                                                            nullptr, 0));
                                        }
                                    }
                                }
                                // With GLSL 4.40 or GL_ARB_enhanced_layouts a value may be an integral constant
                                // expression: the folded value replaces the leading literal read above.
                                for (const char* key : {"location", "index"}) {
                                    const std::size_t valueStart = subroutineLayoutValueStart(content, key);
                                    long long folded = 0;
                                    if (valueStart != std::string::npos &&
                                        foldSubroutineLayoutValue(content, valueStart, src, layoutConstants,
                                                                  folded)) {
                                        (std::string(key) == "index" ? explicitIndex : explicitLoc) =
                                            static_cast<GLint>(folded);
                                    }
                                }
                            }
                        }
                    }
                }
                std::size_t p = pos + kw.size();
                while (p < src.size() && std::isspace(static_cast<unsigned char>(src[p]))) ++p;
                if (p < src.size() && src[p] == '(') {
                    ++totalSubroutines;
                    if (static_cast<GLint>(totalSubroutines) > maxSubroutines) {
                        programObject->linkLog =
                            "subroutine count exceeds GL_MAX_SUBROUTINES="
                            + std::to_string(maxSubroutines);
                        return false;
                    }
                    if (explicitIndex >= 0) {
                        if (explicitIndex >= maxSubroutines) {
                            programObject->linkLog =
                                "subroutine index "
                                + std::to_string(explicitIndex)
                                + " >= GL_MAX_SUBROUTINES="
                                + std::to_string(maxSubroutines);
                            return false;
                        }
                        if (!usedIndices.insert(explicitIndex).second) {
                            programObject->linkLog =
                                "subroutine index "
                                + std::to_string(explicitIndex)
                                + " is reused across two declarations";
                            return false;
                        }
                    }
                }
                // Only `subroutine uniform …` shapes consume locations.
                if (p + 7 <= src.size() && src.compare(p, 7, "uniform") == 0 &&
                    (p + 7 == src.size() || !isIdentCh(static_cast<unsigned char>(src[p + 7])))) {
                    p += 7;
                    while (p < src.size() && std::isspace(static_cast<unsigned char>(src[p]))) ++p;
                    // Skip TYPE word.
                    while (p < src.size() && isIdentCh(static_cast<unsigned char>(src[p]))) ++p;
                    while (p < src.size() && std::isspace(static_cast<unsigned char>(src[p]))) ++p;
                    // Skip NAME word.
                    while (p < src.size() && isIdentCh(static_cast<unsigned char>(src[p]))) ++p;
                    while (p < src.size() && std::isspace(static_cast<unsigned char>(src[p]))) ++p;
                    // Optional `[N]` array subscript.
                    GLint arraySize = 1;
                    if (p < src.size() && src[p] == '[') {
                        ++p;
                        while (p < src.size() && std::isspace(
                            static_cast<unsigned char>(src[p]))) ++p;
                        const std::size_t nStart = p;
                        while (p < src.size() && std::isdigit(
                            static_cast<unsigned char>(src[p]))) ++p;
                        if (p > nStart) {
                            arraySize = std::atoi(src.substr(nStart, p - nStart).c_str());
                            if (arraySize < 1) arraySize = 1;
                        }
                    }
                    totalLocations += static_cast<std::size_t>(arraySize);
                    // (c) total-across-stage location cap.
                    if (static_cast<GLint>(totalLocations) > maxSrUnifLoc) {
                        programObject->linkLog =
                            "subroutine-uniform location count exceeds "
                            "GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS="
                            + std::to_string(maxSrUnifLoc);
                        return false;
                    }
                    if (explicitLoc >= 0) {
                        // (b) explicit location must be < max, for
                        // all array-consumed locations.
                        for (GLint k = 0; k < arraySize; ++k) {
                            const GLint slot = explicitLoc + k;
                            if (slot >= maxSrUnifLoc) {
                                programObject->linkLog =
                                    "subroutine uniform location "
                                    + std::to_string(slot)
                                    + " >= GL_MAX_SUBROUTINE_UNIFORM_LOCATIONS="
                                    + std::to_string(maxSrUnifLoc);
                                return false;
                            }
                            // (a) duplicate-location check.
                            if (!usedLocations.insert(slot).second) {
                                programObject->linkLog =
                                    "subroutine uniform location "
                                    + std::to_string(slot)
                                    + " is reused across two declarations";
                                return false;
                            }
                        }
                    }
                }
                pos = p;
            }
            return true;
        };
        for (GLuint shaderId : programObject->attachedShaders) {
            GLShaderObject* sh = impl_->objects->shaders().get(shaderId);
            if (sh == nullptr) continue;
            if (!validateStage(sh->source)) {
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }
        }
    }
    // ─── End subroutine uniform location validation ───

    // ─── GL 4.6 §7.4.2 cross-stage uniform-block matching ───
    // For each uniform block declared in multiple stages, the
    // instance-name presence must match. `uniform Data { ... };`
    // (no instance) in one stage and `uniform Data { ... } d;`
    // (with instance) in another is a link error.
    //
    // Members of no-instance-name blocks are promoted to the
    // default-uniform scope; their names must not collide with
    // other global uniforms nor with members of other no-instance-
    // name blocks that happen to have the same member name.
    //
    // CTS `shaders.uniform_block.common.name_matching` plants all
    // of these cases and expects link to fail on each mismatch.
    {
        // Scan `uniform <Name> { ... } [instance]?;` in a source.
        // Returns { blockName, hasInstance, memberIdentifiers }.
        struct BlockDecl {
            std::string blockName;
            bool hasInstance = false;
            std::vector<std::string> memberNames;
        };
        auto findUniformBlocks = [](const std::string& src) -> std::vector<BlockDecl> {
            std::vector<BlockDecl> blocks;
            std::size_t pos = 0;
            while (pos < src.size()) {
                // Locate the "uniform" keyword at a word boundary.
                std::size_t kw = src.find("uniform", pos);
                if (kw == std::string::npos) break;
                if (kw > 0) {
                    unsigned char prev = static_cast<unsigned char>(src[kw - 1]);
                    if (std::isalnum(prev) || prev == '_') {
                        pos = kw + 7;
                        continue;
                    }
                }
                std::size_t after = kw + 7;
                if (after < src.size()) {
                    unsigned char nx = static_cast<unsigned char>(src[after]);
                    if (std::isalnum(nx) || nx == '_') {
                        pos = after;
                        continue;
                    }
                }
                // Skip whitespace/newlines to the type / block-name token.
                while (after < src.size() && std::isspace(static_cast<unsigned char>(src[after]))) ++after;
                if (after >= src.size()) break;
                // Capture the identifier.
                std::size_t nameStart = after;
                while (after < src.size() &&
                       (std::isalnum(static_cast<unsigned char>(src[after])) || src[after] == '_')) {
                    ++after;
                }
                if (after == nameStart) { pos = after + 1; continue; }
                std::string name = src.substr(nameStart, after - nameStart);
                // Whitespace, then '{' for a block; otherwise it's a
                // plain uniform declaration like `uniform float f`.
                std::size_t braceStart = after;
                while (braceStart < src.size() && std::isspace(static_cast<unsigned char>(src[braceStart]))) ++braceStart;
                if (braceStart >= src.size() || src[braceStart] != '{') {
                    pos = after;
                    continue;
                }
                // Walk to the matching close brace.
                int depth = 1;
                std::size_t bodyStart = braceStart + 1;
                std::size_t cur = bodyStart;
                while (cur < src.size() && depth > 0) {
                    if (src[cur] == '{') ++depth;
                    else if (src[cur] == '}') --depth;
                    ++cur;
                }
                if (depth != 0) break;
                std::size_t bodyEnd = cur - 1;
                BlockDecl decl;
                decl.blockName = std::move(name);
                // Extract member identifiers from the block body by
                // scanning for `;`-terminated statements.
                std::size_t mp = bodyStart;
                while (mp < bodyEnd) {
                    std::size_t semi = src.find(';', mp);
                    if (semi == std::string::npos || semi >= bodyEnd) break;
                    // Walk backwards from the semi, skipping only
                    // whitespace + optional array-subscript block
                    // `[ ... ]`. The block may contain digits and
                    // whitespace. Previously we blindly stripped any
                    // trailing digits, which truncated `temp2;` to
                    // `temp`.
                    std::size_t e = semi;
                    auto skipWs = [&](std::size_t& p) {
                        while (p > mp) {
                            unsigned char c = static_cast<unsigned char>(src[p - 1]);
                            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                                --p;
                            } else break;
                        }
                    };
                    skipWs(e);
                    if (e > mp && src[e - 1] == ']') {
                        // Walk back through the array-subscript brackets.
                        // Just look for the matching `[` — anything between
                        // (digits, whitespace, identifiers for sized types
                        // or constants) is allowed by GLSL.
                        int depth = 1;
                        while (e > mp && depth > 0) {
                            --e;
                            if (src[e] == ']') ++depth;
                            else if (src[e] == '[') --depth;
                        }
                        skipWs(e);
                    }
                    std::size_t b = e;
                    while (b > mp) {
                        unsigned char c = static_cast<unsigned char>(src[b - 1]);
                        if (std::isalnum(c) || c == '_') {
                            --b;
                        } else {
                            break;
                        }
                    }
                    if (b < e) {
                        decl.memberNames.push_back(src.substr(b, e - b));
                    }
                    mp = semi + 1;
                }
                // Detect instance name immediately past the closing brace.
                std::size_t tail = cur;
                while (tail < src.size() && std::isspace(static_cast<unsigned char>(src[tail]))) ++tail;
                if (tail < src.size()) {
                    unsigned char c = static_cast<unsigned char>(src[tail]);
                    if (std::isalpha(c) || c == '_') decl.hasInstance = true;
                }
                blocks.push_back(std::move(decl));
                pos = tail;
            }
            return blocks;
        };
        // Scan for plain `uniform <type> <name>;` declarations (not blocks).
        auto findPlainUniforms = [](const std::string& src) -> std::vector<std::string> {
            std::vector<std::string> names;
            std::size_t pos = 0;
            while (pos < src.size()) {
                std::size_t kw = src.find("uniform", pos);
                if (kw == std::string::npos) break;
                if (kw > 0) {
                    unsigned char prev = static_cast<unsigned char>(src[kw - 1]);
                    if (std::isalnum(prev) || prev == '_') {
                        pos = kw + 7;
                        continue;
                    }
                }
                std::size_t after = kw + 7;
                while (after < src.size() && std::isspace(static_cast<unsigned char>(src[after]))) ++after;
                // Consume type identifier.
                std::size_t t0 = after;
                while (after < src.size() &&
                       (std::isalnum(static_cast<unsigned char>(src[after])) || src[after] == '_')) {
                    ++after;
                }
                if (after == t0) { pos = after + 1; continue; }
                while (after < src.size() && std::isspace(static_cast<unsigned char>(src[after]))) ++after;
                if (after < src.size() && src[after] == '{') {
                    // Block declaration — skip past it.
                    int d = 1;
                    ++after;
                    while (after < src.size() && d > 0) {
                        if (src[after] == '{') ++d;
                        else if (src[after] == '}') --d;
                        ++after;
                    }
                    pos = after;
                    continue;
                }
                // Parse the uniform name.
                std::size_t n0 = after;
                while (after < src.size() &&
                       (std::isalnum(static_cast<unsigned char>(src[after])) || src[after] == '_')) {
                    ++after;
                }
                if (n0 < after) {
                    names.push_back(src.substr(n0, after - n0));
                }
                pos = after;
            }
            return names;
        };

        std::unordered_map<std::string, std::vector<bool>> blockInstancePresence;
        std::unordered_map<std::string, std::vector<std::string>>
            noInstanceMemberNamesByBlock;
        std::unordered_set<std::string> plainUniformNames;
        for (GLuint shaderId : programObject->attachedShaders) {
            GLShaderObject* sh = impl_->objects->shaders().get(shaderId);
            if (sh == nullptr) continue;
            auto blocks = findUniformBlocks(sh->source);
            for (auto& b : blocks) {
                blockInstancePresence[b.blockName].push_back(b.hasInstance);
                if (!b.hasInstance) {
                    auto& list = noInstanceMemberNamesByBlock[b.blockName];
                    list.insert(list.end(), b.memberNames.begin(), b.memberNames.end());
                }
            }
            auto plain = findPlainUniforms(sh->source);
            for (auto& n : plain) plainUniformNames.insert(n);
        }

        // Rule 1: same block name across stages → instance presence must match.
        for (const auto& [bname, flags] : blockInstancePresence) {
            bool anyWithInstance = false, anyWithoutInstance = false;
            for (bool f : flags) {
                if (f) anyWithInstance = true; else anyWithoutInstance = true;
            }
            if (anyWithInstance && anyWithoutInstance) {
                programObject->linkLog = "uniform block '" + bname +
                    "' must use the same instance-name presence in every stage";
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                return false;
            }
        }

        // Rule 2: no-instance-name block members collide with plain
        // uniforms of the same name (different stages count too).
        for (const auto& [bname, members] : noInstanceMemberNamesByBlock) {
            for (const auto& m : members) {
                if (plainUniformNames.count(m)) {
                    programObject->linkLog = "uniform block member '" + m +
                        "' (in block '" + bname +
                        "') collides with plain uniform of the same name";
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", programObject->linkLog, "", false
                    });
                    return false;
                }
            }
        }

        // Rule 3: different no-instance-name blocks must not share
        // member names (both promote members into the default scope).
        std::unordered_map<std::string, std::string> memberOwner;  // memberName → blockName
        for (const auto& [bname, members] : noInstanceMemberNamesByBlock) {
            for (const auto& m : members) {
                auto it = memberOwner.find(m);
                if (it != memberOwner.end() && it->second != bname) {
                    programObject->linkLog = "no-instance-name blocks '" +
                        it->second + "' and '" + bname +
                        "' both declare a member '" + m + "'";
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", programObject->linkLog, "", false
                    });
                    return false;
                }
                memberOwner[m] = bname;
            }
        }
    }
    // ─── End cross-stage uniform-block matching ───

    if (std::getenv("APPGL_TRACE_PROGRAM_INTERFACE") != nullptr) {
        for (const auto& u : programObject->uniforms) {
            std::fprintf(stderr, "[APPGL_PIQ] link program=%u uniform name='%s' type=0x%X location=%d arraySize=%d explicitLocation=%d\n",
                         static_cast<unsigned>(program), u.name.c_str(), static_cast<unsigned>(u.type), static_cast<int>(u.location),
                         static_cast<int>(u.arraySize), static_cast<int>(u.explicitLocation));
        }
        std::fflush(stderr);
    }
    programObject->linked = true;
    programObject->linkLog = "ok";
    // Snapshot the separability request at link time. Program-pipeline
    // legality uses this linked-binary state rather than the current
    // request-level parameter.
    programObject->separableLinked = programObject->separable;
    // The locations the vertex outputs and the fragment inputs are placed at by
    // the sources, from each attached unit's own module (it carries only those;
    // the link numbers the rest). A unit loaded from a SPIR-V binary is matched
    // by location throughout and adds nothing here.
    {
        auto placedLocations = [](const std::vector<GLShaderObject*>& units,
                                  bool outputs) {
            std::vector<std::uint32_t> placed;
            for (const GLShaderObject* unit : units) {
                if (unit == nullptr || unit->isSpirvBinary || unit->spirv.empty()) {
                    continue;
                }
                const std::vector<std::uint32_t> unitPlaced =
                    appgl::spirvPlacedInterfaceLocations(
                        unit->spirv.data(), unit->spirv.size(), outputs);
                placed.insert(placed.end(), unitPlaced.begin(), unitPlaced.end());
            }
            std::sort(placed.begin(), placed.end());
            placed.erase(std::unique(placed.begin(), placed.end()), placed.end());
            return placed;
        };
        programObject->placedVertexOutputLocations =
            placedLocations(vertexShaderObjects, true);
        programObject->placedFragmentInputLocations =
            placedLocations(fragmentShaderObjects, false);
    }

    // Populate GL 4.3 program resource introspection tables from the
    // reflection data we already gathered above.
    programObject->resourceUniforms.clear();
    programObject->resourceUniformBlocks.clear();
    programObject->resourceInputs.clear();
    programObject->resourceOutputs.clear();
    programObject->resourceStorageBlocks.clear();
    programObject->resourceAtomicCounterBuffers.clear();
    programObject->resourceBufferVariables.clear();
    for (int s = 0; s < GLProgramObject::kSubroutineStageCount; ++s) {
        programObject->resourceSubroutines[s].clear();
        programObject->resourceSubroutineUniforms[s].clear();
        programObject->currentSubroutineSelections[s].clear();
    }
    programObject->subroutineDispatchUniformLocations.clear();
    programObject->subroutineSelectionsDirty = false;
    programObject->ssboBindingRemap.clear();

    // Per-stage "referenced by" bitmask for program-resource
    // introspection. GL 4.6 Table 23.40 defines
    // GL_REFERENCED_BY_<stage>_SHADER as a query property;
    // glGetProgramResourceiv returns 1 iff the resource is
    // referenced by the named stage. Previously we hard-coded
    // VS+FS (0x03) on every uniform, which tripped CTS
    // `geometry_shader.program_resource.program_resource`
    // whenever a GS-attached program queried the
    // GEOMETRY_SHADER bit. Derive the bitmask from each
    // attached stage's declaredUniforms so every stage the
    // scanner saw contributes a bit, and we pick up GS / TCS /
    // TES / compute automatically.
    const GLbitfield kBitVertex   = 0x01;
    const GLbitfield kBitFragment = 0x02;
    const GLbitfield kBitGeometry = 0x04;
    const GLbitfield kBitTessCtrl = 0x08;
    const GLbitfield kBitTessEval = 0x10;
    const GLbitfield kBitCompute  = 0x20;
    auto stageBitFor = [&](GLenum stage) -> GLbitfield {
        switch (stage) {
            case GL_VERTEX_SHADER:          return kBitVertex;
            case GL_FRAGMENT_SHADER:        return kBitFragment;
            case GL_GEOMETRY_SHADER:        return kBitGeometry;
            case GL_TESS_CONTROL_SHADER:    return kBitTessCtrl;
            case GL_TESS_EVALUATION_SHADER: return kBitTessEval;
            case GL_COMPUTE_SHADER:         return kBitCompute;
            // GL_EXT_mesh_shader: REFERENCED_BY_TASK_SHADER_EXT and
            // REFERENCED_BY_MESH_SHADER_EXT.
            case GL_TASK_SHADER_EXT:        return 0x40;
            case GL_MESH_SHADER_EXT:        return 0x80;
            default:                        return 0;
        }
    };
    // Build a GS-side "actually referenced" uniform-name set by
    // walking the GS SPIR-V at link time. Needed because our
    // per-stage scanner records DECLARATIONS, not USAGE — shared
    // common headers that declare a uniform in every stage would
    // spuriously set the stage bit for every stage even when the
    // GLSL body never uses the uniform. For VS/FS we get usage
    // via SPIRV-Cross's `get_active_interface_variables()` at
    // block granularity; for plain uniforms (default block) and
    // per-member accuracy we fall back to this raw walk.
    std::unordered_set<std::string> gsRefSet;
    if (geometryShader != nullptr && !geometryShader->spirv.empty()) {
        gsRefSet = appgl::scanStageReferencedUniforms(geometryShader->spirv);
    }

    auto computeStageMask = [&](const std::string& name) -> GLbitfield {
        GLbitfield mask = 0;
        for (GLuint shaderId : programObject->attachedShaders) {
            GLShaderObject* shaderObject = impl_->objects->shaders().get(shaderId);
            if (shaderObject == nullptr) continue;
            const GLbitfield bit = stageBitFor(shaderObject->stage);
            if (bit == 0) continue;
            for (const auto& decl : shaderObject->declaredUniforms) {
                if (decl.name == name) {
                    // For the GS stage, narrow by actual usage —
                    // the scanner reports declarations (shared
                    // common headers), SPIR-V tells us what's
                    // used. Without this, CTS
                    // `program_resource.program_resource` saw
                    // `uni_model_view_projection` (declared in
                    // both VS and GS via common header, used only
                    // by VS) as GS-referenced.
                    if (shaderObject->stage == GL_GEOMETRY_SHADER) {
                        if (gsRefSet.empty() || gsRefSet.count(name) != 0) {
                            mask |= bit;
                        }
                    } else {
                        mask |= bit;
                    }
                    break;
                }
            }
        }
        // If the uniform wasn't declared anywhere (shouldn't
        // happen — it's in the linked program's uniform table)
        // fall back to the old conservative VS+FS default.
        if (mask == 0) mask = kBitVertex | kBitFragment;
        return mask;
    };

    // ─── Resolve default-block uniform activity, once, here ───
    //
    // GL 4.6 §7.6: "a uniform is considered active if the linker
    // determines that it may be accessed". The linker in question is
    // glslang, and its answer is already in each stage's SPIR-V: the
    // `_DefaultUniforms` member slots an OpAccessChain reaches. Reading it
    // here -- rather than grepping the attached GLSL at query time --
    // decides activity ONCE, at link, so every query below answers out of
    // the same index space (§7.3.1.1) and attaching a further shader to an
    // already-linked program cannot change the answer afterwards.
    DefaultBlockUniformUsage defaultBlockUsage;
    // Every stage has to be readable before any of them may narrow: a
    // uniform declared in a stage we can read and used only in one we
    // cannot would otherwise read as inactive.
    bool everyStageModuleReadable = !programObject->attachedShaders.empty();
    for (GLuint shaderId : programObject->attachedShaders) {
        GLShaderObject* shaderObject = impl_->objects->shaders().get(shaderId);
        if (shaderObject == nullptr || shaderObject->spirv.empty()) {
            everyStageModuleReadable = false;
            break;
        }
    }
    if (everyStageModuleReadable) {
        for (GLuint shaderId : programObject->attachedShaders) {
            GLShaderObject* shaderObject = impl_->objects->shaders().get(shaderId);
            scanDefaultBlockUniformUsage(shaderObject->spirv, defaultBlockUsage);
        }
    }
    // `declared` names a member some stage's module carries; anything else
    // (no usable module at all, samplers/images/atomics that live outside
    // the default block, the linker's flattened aggregate leaves) is not
    // resolvable here and stays fully active.
    auto resolveDefaultBlockExtent =
        [&](const GLProgramUniformInfo& u, bool& active) -> GLint {
        const GLint declaredSize = std::max<GLint>(u.arraySize, 1);
        active = true;
        if (!everyStageModuleReadable) {
            return declaredSize;
        }
        if (defaultBlockUsage.declared.count(u.name) == 0) {
            return declaredSize;
        }
        // A uniform declared with an initializer stays active whether or
        // not a stage reads it: the application may still set it, and the
        // reference implementations keep it in the active set.
        if (!u.defaultFloats.empty() || !u.defaultInts.empty() ||
            !u.defaultUints.empty() || !u.defaultDoubles.empty() ||
            !u.defaultInt64s.empty() || !u.defaultUint64s.empty()) {
            return declaredSize;
        }
        if (defaultBlockUsage.referenced.count(u.name) == 0) {
            active = false;
            return 0;
        }
        // GL 2.1 §2.15.3, carried into GL 4.6 §7.6: an array uniform
        // reports "the highest array element index used, plus one".
        // Arrays-of-arrays flatten into one `arraySize` whose element
        // order the single SPIR-V subscript does not describe, so only
        // single-dimension arrays narrow.
        if (!u.isArray || u.arrayDimensions.size() > 1) {
            return declaredSize;
        }
        auto extentIt = defaultBlockUsage.constantExtent.find(u.name);
        if (extentIt == defaultBlockUsage.constantExtent.end() ||
            extentIt->second <= 0) {
            return declaredSize;
        }
        return std::min<GLint>(declaredSize, extentIt->second);
    };

    for (const auto& u : programObject->uniforms) {
        if (u.implementationInternal) {
            // Not a resource of the program. One that stands for built-in
            // uniform state the program reads is listed as that state:
            // under the GL name, without a location, and only while the
            // linked code reads it (the clip-plane array is declared for
            // every GLSL 1.30 vertex shader and read only by a shader
            // that uses gl_ClipPlane).
            bool elementMember = false;
            const std::vector<std::string> builtInNames =
                builtInUniformNamesFor(u, applicationCode, elementMember);
            if (builtInNames.empty()) {
                continue;
            }
            bool builtInActive = true;
            const GLint builtInExtent =
                resolveDefaultBlockExtent(u, builtInActive);
            if (!builtInActive) {
                continue;
            }
            const bool listedAsArray = u.isArray && !elementMember;
            for (const std::string& builtInName : builtInNames) {
                GLProgramResourceEntry builtIn;
                builtIn.name =
                    listedAsArray ? (builtInName + "[0]") : builtInName;
                builtIn.type = u.type;
                builtIn.location = -1;
                builtIn.arraySize =
                    listedAsArray ? std::max<GLint>(builtInExtent, 1) : 1;
                builtIn.isArray = listedAsArray;
                builtIn.referencedBy = computeStageMask(u.name);
                programObject->resourceUniforms.push_back(std::move(builtIn));
            }
            continue;
        }
        bool uniformActive = true;
        const GLint uniformActiveExtent = resolveDefaultBlockExtent(u, uniformActive);
        if (defaultBlockUsage.declared.count(u.name) != 0) {
            programObject->defaultBlockActiveExtent[u.name] =
                uniformActive ? std::max<GLint>(uniformActiveExtent, 1) : 0;
        }
        if (!uniformActive) {
            // Not in the active uniform index space at all -- so not in
            // the UNIFORM interface either, which is the same space.
            continue;
        }
        GLProgramResourceEntry entry;
        // GL 4.6 §7.3.1: array uniforms report their name with the
        // "[0]" suffix in the resource interface — EVEN for
        // 1-element arrays. CTS `program_interface_query.uniform-
        // types` declares `uniform uvec2 c[3];` / `uniform mat2
        // g[8];` and CTS `no-locations` declares `in vec4 c[1];`
        // — both expect `glGetProgramResourceName(GL_UNIFORM, …)`
        // to return "c[0]" / "g[0]". The `isArray` flag
        // distinguishes array declarations from plain scalars
        // (`arraySize` alone can't, since both non-arrays and
        // 1-element arrays have arraySize==1).
        entry.name = u.isArray ? (u.name + "[0]") : u.name;
        entry.type = u.type;
        entry.location = u.location;
        entry.binding = u.explicitBinding;  // RC-D08
        entry.arraySize = u.arraySize;
        entry.isArray = u.isArray;
        entry.arrayDimensions = u.arrayDimensions;
        entry.referencedBy = computeStageMask(u.name);
        if (u.type == GL_UNSIGNED_INT_ATOMIC_COUNTER) {
            // Offset defaults to 0 when the GLSL didn't carry
            // `layout(offset = N)` on the first counter of a binding
            // — this is close enough for CTS
            // `program_interface_query.atomic-counters` which always
            // supplies an explicit offset. atomicCounterBufferIndex
            // is filled in below after the ACB table is built.
            entry.atomicCounterOffset = u.explicitOffset >= 0 ? u.explicitOffset : 0;
        }
        programObject->resourceUniforms.push_back(std::move(entry));
    }

    // ─── End ATOMIC_COUNTER_BUFFER build ────────────────────────────────
    for (const auto& a : programObject->attributes) {
        // GL 4.6 §7.3.1: for array inputs, the resource name ends
        // with "[0]" — even for 1-element arrays like `in vec4
        // c[1]`. `a.isArray` is the authoritative "declared with
        // array syntax" flag (`a.arraySize==1` alone can't
        // distinguish non-arrays from 1-element arrays).
        if (a.arrayDimensions.size() > 1 && a.arrayDimensions[0] > 0) {
            const GLint innerArraySize =
                arrayElementCount(a.arrayDimensions, 1, 1);
            const GLuint slotsPerOuter =
                vertexInputLocationSlotCount(a.type, innerArraySize);
            for (GLint outer = 0; outer < a.arrayDimensions[0]; ++outer) {
                GLProgramResourceEntry entry;
                entry.name = a.name + "[" + std::to_string(outer) + "][0]";
                entry.type = a.type;
                entry.location = a.location >= 0
                    ? a.location + static_cast<GLint>(outer * slotsPerOuter)
                    : a.location;
                entry.arraySize = innerArraySize;
                entry.isArray = true;
                entry.arrayDimensions.assign(
                    a.arrayDimensions.begin() + 1,
                    a.arrayDimensions.end());
                entry.locationComponent = a.component;
                entry.referencedBy = 0x01; // vertex
                programObject->resourceInputs.push_back(std::move(entry));
            }
            continue;
        }

        GLProgramResourceEntry entry;
        entry.name = a.isArray ? (a.name + "[0]") : a.name;
        entry.type = a.type;
        entry.location = a.location;
        entry.locationComponent = a.component;
        entry.arraySize = a.arraySize;
        entry.isArray = a.isArray;
        entry.referencedBy = 0x01; // vertex
        programObject->resourceInputs.push_back(std::move(entry));
    }
    struct ApiBoundFragmentOutput {
        std::string name;
        GLint location = -1;
        GLint locationIndex = 0;
        GLint arraySize = 1;
    };
    std::vector<ApiBoundFragmentOutput> apiBoundFragmentOutputs;

    // Fragment outputs: populate from fragment shader declared outputs.
    for (GLuint shaderId : programObject->attachedShaders) {
        GLShaderObject* shaderObject = impl_->objects->shaders().get(shaderId);
        if (shaderObject == nullptr) continue;
        if (shaderObject->stage == GL_FRAGMENT_SHADER) {
            GLint nextOutputLoc = 0;
            for (const auto& output : shaderObject->declaredOutputs) {
                GLProgramResourceEntry entry;
                // GL 4.6 §7.3.1: array outputs report their name with
                // the "[0]" suffix (same convention as inputs). CTS
                // `output-types` expects "a[0]" / "c[0]" / "d[0]"
                // and `no-locations` has `out vec4 d[1]` which must
                // also report "d[0]" despite arraySize==1 — use
                // `isArray` to distinguish.
                entry.name = output.isArray
                    ? (output.name + "[0]") : output.name;
                entry.type = output.type;
                entry.arraySize = output.arraySize;
                entry.isArray = output.isArray;
                // Resolve location: per-name bind via
                // glBindFragDataLocation wins over the GLSL
                // `layout(location=…)` qualifier per GL 4.6 §15.2.
                // Only applied pre-link; the map is authoritative at
                // this point.
                GLint location = -1;
                auto bindIt = programObject->requestedFragDataLocations.find(output.name);
                const bool hasApiLocationBinding =
                    bindIt != programObject->requestedFragDataLocations.end();
                if (hasApiLocationBinding) {
                    location = static_cast<GLint>(bindIt->second);
                } else if (output.explicitLocation >= 0) {
                    location = output.explicitLocation;
                } else {
                    location = nextOutputLoc;
                }
                entry.location = location;
                entry.locationComponent = std::max<GLint>(output.explicitComponent, 0);
                // Dual-source-blend index set by
                // glBindFragDataLocationIndexed OR the GLSL-side
                // `layout(index=N)` qualifier (GL 4.6 §15.2). API
                // binding wins when both are present pre-link.
                auto idxIt = programObject->requestedFragDataLocationIndices.find(output.name);
                if (idxIt != programObject->requestedFragDataLocationIndices.end()) {
                    entry.locationIndex = static_cast<GLint>(idxIt->second);
                } else if (output.explicitIndex >= 0) {
                    entry.locationIndex = output.explicitIndex;
                }
                entry.referencedBy = 0x02; // fragment
                // GL 4.6 §15.2: array outputs consume `arraySize`
                // consecutive locations.
                const GLint consumed = std::max<GLint>(1, output.arraySize);
                if (location + consumed > nextOutputLoc) {
                    nextOutputLoc = location + consumed;
                }
                if (hasApiLocationBinding) {
                    // The declared-output scanner is intentionally light
                    // weight and can see the same output name in inactive
                    // preprocessor branches (Piglit's draw-buffers helper
                    // declares `frag_out_1` in both sides of a
                    // DUAL_SRC_BLEND conditional). Link validation should
                    // reason about the user-visible output once, not count
                    // scanner duplicates as aliases.
                    const bool alreadyTracked = std::any_of(
                        apiBoundFragmentOutputs.begin(),
                        apiBoundFragmentOutputs.end(),
                        [&](const ApiBoundFragmentOutput& prior) {
                            return prior.name == entry.name;
                        });
                    if (!alreadyTracked) {
                        apiBoundFragmentOutputs.push_back({
                            entry.name,
                            entry.location,
                            entry.locationIndex,
                            consumed
                        });
                    }
                }
                programObject->resourceOutputs.push_back(std::move(entry));
            }
        }
    }
    {
        GLint maxDrawBuffers = 0;
        if (impl_->capabilities != nullptr) {
            (void)impl_->capabilities->queryInteger(
                GL_MAX_DRAW_BUFFERS, &maxDrawBuffers);
        }
        auto failFragOutputLink = [&](std::string reason) {
            programObject->linkLog = std::move(reason);
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        };
        for (const auto& output : apiBoundFragmentOutputs) {
            if (output.location < 0) {
                continue;
            }
            const GLint consumed = std::max<GLint>(1, output.arraySize);
            if (maxDrawBuffers <= 0 ||
                output.location >= maxDrawBuffers ||
                consumed > maxDrawBuffers - output.location) {
                return failFragOutputLink(
                    "fragment output '" + output.name +
                    "' exceeds GL_MAX_DRAW_BUFFERS");
            }
        }
        for (std::size_t i = 0; i < apiBoundFragmentOutputs.size(); ++i) {
            const auto& a = apiBoundFragmentOutputs[i];
            if (a.location < 0) {
                continue;
            }
            const GLint aConsumed = std::max<GLint>(1, a.arraySize);
            const GLint aEnd = a.location + aConsumed;
            for (std::size_t j = i + 1; j < apiBoundFragmentOutputs.size(); ++j) {
                const auto& b = apiBoundFragmentOutputs[j];
                if (b.location < 0 ||
                    a.name == b.name ||
                    a.locationIndex != b.locationIndex) {
                    continue;
                }
                const GLint bConsumed = std::max<GLint>(1, b.arraySize);
                const GLint bEnd = b.location + bConsumed;
                if (a.location < bEnd && b.location < aEnd) {
                    return failFragOutputLink(
                        "fragment outputs '" + a.name + "' and '" +
                        b.name + "' alias the same location");
                }
            }
        }
        // GL 4.6 core and compatibility section 15.2.3: output binding
        // assignments make LinkProgram fail "if the program has an active
        // output assigned to a location greater than or equal to the value of
        // MAX_DUAL_SOURCE_DRAW_BUFFERS and has an active output assigned an
        // index greater than or equal to one". ARB_blend_func_extended (issue
        // 5) states it for the whole program: once an output feeds the second
        // input of the blend equation, no output may use a colour number at
        // or past that limit. An output is active when a fragment shader's
        // module writes it; its colour number and index are the ones assigned
        // above, and an array takes one colour number per element. The
        // modules are read only when some output has index one. Shader
        // objects given as SPIR-V binaries are not checked here.
        {
            GLint maxDualSourceDrawBuffers = 0;
            if (impl_->capabilities != nullptr) {
                (void)impl_->capabilities->queryInteger(
                    GL_MAX_DUAL_SOURCE_DRAW_BUFFERS, &maxDualSourceDrawBuffers);
            }
            const bool anySecondSource = std::any_of(
                programObject->resourceOutputs.begin(),
                programObject->resourceOutputs.end(),
                [](const GLProgramResourceEntry& entry) {
                    return (entry.referencedBy & 0x02) != 0 &&
                           entry.locationIndex >= 1;
                });
            std::unordered_set<std::string> writtenOutputs;
            if (maxDualSourceDrawBuffers > 0 && anySecondSource) {
                ShaderTranslator outputReflector;
                for (const GLShaderObject* unit : fragmentShaderObjects) {
                    if (unit == nullptr || unit->isSpirvBinary ||
                        unit->spirv.empty()) {
                        continue;
                    }
                    const StageVariableComponents written =
                        outputReflector.reflectStageOutputComponents(
                            unit->spirv.data(), unit->spirv.size(),
                            TranslatorOptions{});
                    for (const auto& output : written.variables) {
                        writtenOutputs.insert(output.name);
                    }
                }
            }
            const GLProgramResourceEntry* secondSource = nullptr;
            const GLProgramResourceEntry* pastLimit = nullptr;
            std::unordered_set<std::string> seenOutputs;
            for (const auto& entry : programObject->resourceOutputs) {
                if ((entry.referencedBy & 0x02) == 0 || entry.location < 0) {
                    continue;
                }
                std::string baseName = entry.name;
                if (entry.isArray && baseName.size() > 3 &&
                    baseName.compare(baseName.size() - 3, 3, "[0]") == 0) {
                    baseName.erase(baseName.size() - 3);
                }
                if (writtenOutputs.count(baseName) == 0 ||
                    !seenOutputs.insert(baseName).second) {
                    continue;
                }
                if (secondSource == nullptr && entry.locationIndex >= 1) {
                    secondSource = &entry;
                }
                const std::int64_t lastColour =
                    static_cast<std::int64_t>(entry.location) +
                    std::max<GLint>(1, entry.arraySize) - 1;
                if (pastLimit == nullptr &&
                    lastColour >= maxDualSourceDrawBuffers) {
                    pastLimit = &entry;
                }
            }
            if (secondSource != nullptr && pastLimit != nullptr) {
                return failFragOutputLink(
                    "fragment output '" + secondSource->name +
                    "' has blend index 1 and fragment output '" +
                    pastLimit->name + "' uses colour number " +
                    std::to_string(std::max<GLint>(pastLimit->location,
                                                   maxDualSourceDrawBuffers)) +
                    "; GL_MAX_DUAL_SOURCE_DRAW_BUFFERS is " +
                    std::to_string(maxDualSourceDrawBuffers));
            }
        }
    }

    // Built-in program input/output entries. GL 4.6 §7.3.1.1
    // treats built-ins used by the first-stage/last-stage as
    // program inputs/outputs respectively (e.g.
    // `gl_VertexID` / `gl_InstanceID` become GL_PROGRAM_INPUT
    // on a VS-first program, `gl_FragDepth` /
    // `gl_SampleMask[0]` become GL_PROGRAM_OUTPUT on an
    // FS-last program). User-declared inputs/outputs are
    // already populated above. A simple source-text scan
    // catches the common set used by CTS
    // `program_interface_query.input-built-in` /
    // `output-built-in`.
    {
        // Word-boundary presence check — avoids matching
        // "some_gl_VertexID_hack" or "// gl_VertexID" comments
        // by demanding the match lie between non-identifier
        // characters. CTS GLSL sources don't have such names
        // so a plain find() would also work for the test set,
        // but the word-boundary check costs nothing and
        // future-proofs.
        auto sourceUsesIdent = [](const std::string& src, const char* ident) {
            const std::size_t ilen = std::strlen(ident);
            std::size_t pos = 0;
            while ((pos = src.find(ident, pos)) != std::string::npos) {
                const bool leftBoundary = (pos == 0) ||
                    !(std::isalnum(static_cast<unsigned char>(src[pos - 1])) || src[pos - 1] == '_');
                const bool rightBoundary = (pos + ilen == src.size()) ||
                    !(std::isalnum(static_cast<unsigned char>(src[pos + ilen])) || src[pos + ilen] == '_');
                if (leftBoundary && rightBoundary) return true;
                pos += ilen;
            }
            return false;
        };
        // Helper: append a synthetic built-in entry if absent
        // from the table. Built-ins don't have user-visible
        // locations, so GL_LOCATION returns -1.
        auto addBuiltIn = [&](std::vector<GLProgramResourceEntry>& table,
                              const std::string& name, GLenum type,
                              GLbitfield referencedBy, bool isArray = false,
                              GLint arraySize = 1) {
            for (const auto& e : table) {
                if (e.name == name) return;  // already present
            }
            GLProgramResourceEntry entry;
            entry.name = name;
            entry.type = type;
            entry.location = -1;
            entry.arraySize = arraySize;
            entry.referencedBy = referencedBy;
            (void)isArray;   // array-ness is baked into the
                             // canonical name (e.g. "gl_SampleMask[0]")
            table.push_back(std::move(entry));
        };
        auto addActiveBuiltInAttribute = [&](const std::string& name,
                                             GLenum type,
                                             GLint backendLocation = -1,
                                             bool conventional = false) {
            for (const auto& attrib : programObject->attributes) {
                if (attrib.name == name) {
                    return;
                }
            }
            GLProgramAttributeInfo attrib;
            attrib.name = name;
            attrib.type = type;
            attrib.location = backendLocation;
            attrib.locationExplicit = backendLocation >= 0;
            attrib.conventionalBuiltin = conventional;
            attrib.arraySize = 1;
            attrib.isArray = false;
            programObject->attributes.push_back(std::move(attrib));
        };
        GLShaderObject* vsShader = nullptr;
        GLShaderObject* fsShader = nullptr;
        for (GLuint shaderId : programObject->attachedShaders) {
            GLShaderObject* s = impl_->objects->shaders().get(shaderId);
            if (s == nullptr) continue;
            if (s->stage == GL_VERTEX_SHADER)   vsShader = s;
            if (s->stage == GL_FRAGMENT_SHADER) fsShader = s;
        }
        if (vsShader != nullptr) {
            const auto& src = vsShader->source;
            // ARB_gl_spirv: a binary module has no source to scan, so the
            // built-in vertex inputs it names in its entry-point interface
            // (GL 4.6 Â§7.3.1 lists them under PROGRAM_INPUT) come from the
            // module's BuiltIn decorations instead. The draw path reads the
            // same table to keep the draw's first-vertex base on gl_VertexID.
            std::unordered_set<std::string> moduleVertexBuiltIns;
            if (vsShader->isSpirvBinary && !vsShader->spirv.empty()) {
                try {
                    spirv_cross::Compiler compiler(vsShader->spirv.data(),
                                                   vsShader->spirv.size());
                    // ARB_gl_spirv counts a variable as active when the entry
                    // point's interface names it, whether or not the body reads
                    // it, so walk that list rather than the pruned active set.
                    spirv_cross::SmallVector<spirv_cross::VariableID> interfaceIds;
                    const auto entryPoints = compiler.get_entry_points_and_stages();
                    for (const auto& ep : entryPoints) {
                        if (!vsShader->spirvEntryPoint.empty() &&
                            ep.name != vsShader->spirvEntryPoint) {
                            continue;
                        }
                        interfaceIds = compiler.get_entry_point(ep.name, ep.execution_model)
                                           .interface_variables;
                        break;
                    }
                    if (interfaceIds.empty() && !entryPoints.empty()) {
                        interfaceIds = compiler.get_entry_point(entryPoints[0].name,
                                                                entryPoints[0].execution_model)
                                           .interface_variables;
                    }
                    for (const spirv_cross::VariableID id : interfaceIds) {
                        if (compiler.get_storage_class(id) !=
                                spv::StorageClassInput ||
                            !compiler.has_decoration(id, spv::DecorationBuiltIn)) {
                            continue;
                        }
                        switch (static_cast<spv::BuiltIn>(
                            compiler.get_decoration(id, spv::DecorationBuiltIn))) {
                            case spv::BuiltInVertexId:
                            case spv::BuiltInVertexIndex:
                                moduleVertexBuiltIns.insert("gl_VertexID");
                                break;
                            case spv::BuiltInInstanceId:
                            case spv::BuiltInInstanceIndex:
                                moduleVertexBuiltIns.insert("gl_InstanceID");
                                break;
                            case spv::BuiltInDrawIndex:
                                moduleVertexBuiltIns.insert("gl_DrawID");
                                break;
                            case spv::BuiltInBaseVertex:
                                moduleVertexBuiltIns.insert("gl_BaseVertex");
                                break;
                            case spv::BuiltInBaseInstance:
                                moduleVertexBuiltIns.insert("gl_BaseInstance");
                                break;
                            default:
                                break;
                        }
                    }
                } catch (...) {
                }
            }
            auto usesVertexBuiltIn = [&](const char* ident) {
                if (vsShader->isSpirvBinary) {
                    return moduleVertexBuiltIns.count(ident) != 0;
                }
                return sourceUsesIdent(src, ident);
            };
            const CompatShaderRewriteResult legacyVertexView =
                rewriteCompatShader(src, GL_VERTEX_SHADER);
            // GL 2.1 section 2.15.3 (GL 4.6 compatibility section 11.1.1
            // likewise): the conventional attributes a vertex shader reads
            // (gl_Vertex, gl_Color, ...) are active attributes and program
            // inputs under their own gl_* names, and GetAttribLocation
            // returns -1 for them. The compatibility rewrite declares each
            // one it bridges as an input of its own at a fixed backend
            // location, and the scan of the rewritten source records that
            // input under its internal name. Retag the entry in place:
            // appending a second entry would double GL_ACTIVE_ATTRIBUTES and
            // leak the internal name. The record keeps the backend location
            // for vertex binding, and conventionalBuiltin makes
            // GetAttribLocation return -1.
            struct ConventionalAttribute {
                bool used;
                std::string internalName;
                const char* glName;
                GLenum type;
                GLint backendLocation;
            };
            std::vector<ConventionalAttribute> conventionalAttributes = {
                {legacyVertexView.legacy.attrVertex, "appgl_Vertex",
                 "gl_Vertex", GL_FLOAT_VEC4, 0},
                {legacyVertexView.legacy.attrNormal, "appgl_Normal",
                 "gl_Normal", GL_FLOAT_VEC3, 2},
                {legacyVertexView.legacy.attrColor, "appgl_Color",
                 "gl_Color", GL_FLOAT_VEC4, 3},
                {legacyVertexView.legacy.attrSecondaryColor,
                 "appgl_SecondaryColor", "gl_SecondaryColor",
                 GL_FLOAT_VEC4, 4},
                {legacyVertexView.legacy.attrFogCoord, "appgl_FogCoord",
                 "gl_FogCoord", GL_FLOAT, 5},
            };
            static const char* const kMultiTexCoordNames[8] = {
                "gl_MultiTexCoord0", "gl_MultiTexCoord1",
                "gl_MultiTexCoord2", "gl_MultiTexCoord3",
                "gl_MultiTexCoord4", "gl_MultiTexCoord5",
                "gl_MultiTexCoord6", "gl_MultiTexCoord7"};
            for (unsigned int unit = 0; unit < 8; ++unit) {
                conventionalAttributes.push_back(
                    {legacyVertexView.legacy.attrMultiTexCoord[unit],
                     std::string("appgl_") + (kMultiTexCoordNames[unit] + 3),
                     kMultiTexCoordNames[unit], GL_FLOAT_VEC4,
                     static_cast<GLint>(8 + unit)});
            }
            for (const ConventionalAttribute& conventional :
                 conventionalAttributes) {
                if (!conventional.used) {
                    continue;
                }
                const std::string& internalName = conventional.internalName;
                const std::string reflectedName = "_" + internalName;
                const std::string glName = conventional.glName;
                bool exposedAttribute = false;
                for (auto& attrib : programObject->attributes) {
                    if (attrib.name != internalName &&
                        attrib.name != reflectedName &&
                        attrib.name != glName) {
                        continue;
                    }
                    attrib.name = glName;
                    attrib.type = conventional.type;
                    attrib.location = conventional.backendLocation;
                    attrib.locationExplicit = true;
                    attrib.conventionalBuiltin = true;
                    exposedAttribute = true;
                    break;
                }
                if (!exposedAttribute) {
                    addActiveBuiltInAttribute(
                        glName, conventional.type,
                        conventional.backendLocation, true);
                }

                bool exposedResource = false;
                for (auto& input : programObject->resourceInputs) {
                    if (input.name != internalName &&
                        input.name != reflectedName &&
                        input.name != glName) {
                        continue;
                    }
                    input.name = glName;
                    input.type = conventional.type;
                    input.location = -1;
                    input.arraySize = 1;
                    input.isArray = false;
                    input.referencedBy |= 0x01;  // vertex
                    exposedResource = true;
                    break;
                }
                if (!exposedResource) {
                    addBuiltIn(programObject->resourceInputs, glName,
                               conventional.type, 0x01 /*vertex*/);
                }
            }
            if (usesVertexBuiltIn("gl_VertexID")) {
                addBuiltIn(programObject->resourceInputs,
                    "gl_VertexID", GL_INT, 0x01 /*vertex*/);
                addActiveBuiltInAttribute("gl_VertexID", GL_INT);
            }
            if (usesVertexBuiltIn("gl_InstanceID") ||
                usesVertexBuiltIn("gl_InstanceIDARB")) {
                addBuiltIn(programObject->resourceInputs,
                    "gl_InstanceID", GL_INT, 0x01);
                addActiveBuiltInAttribute("gl_InstanceID", GL_INT);
            }
            if (usesVertexBuiltIn("gl_DrawID") ||
                usesVertexBuiltIn("gl_DrawIDARB")) {
                addBuiltIn(programObject->resourceInputs,
                    "gl_DrawID", GL_INT, 0x01);
            }
            if (usesVertexBuiltIn("gl_BaseVertex") ||
                usesVertexBuiltIn("gl_BaseVertexARB")) {
                addBuiltIn(programObject->resourceInputs,
                    "gl_BaseVertex", GL_INT, 0x01);
            }
            if (usesVertexBuiltIn("gl_BaseInstance") ||
                usesVertexBuiltIn("gl_BaseInstanceARB")) {
                addBuiltIn(programObject->resourceInputs,
                    "gl_BaseInstance", GL_INT, 0x01);
            }
        }
        if (fsShader != nullptr) {
            const auto& src = fsShader->source;
            if (sourceUsesIdent(src, "gl_FragDepth")) {
                addBuiltIn(programObject->resourceOutputs,
                    "gl_FragDepth", GL_FLOAT, 0x02 /*fragment*/);
            }
            if (sourceUsesIdent(src, "gl_SampleMask")) {
                // `gl_SampleMask[0]` canonical name; array size
                // depends on MAX_SAMPLE_MASK_WORDS but is 1 on
                // most desktop / Apple Metal hardware.
                addBuiltIn(programObject->resourceOutputs,
                    "gl_SampleMask[0]", GL_INT, 0x02,
                    /*isArray=*/true, /*arraySize=*/1);
            }
        }
        // GL 4.6 core section 7.3.1.1: an input or output of a structure type
        // is listed member by member, and so are the members of an input or
        // output block that carries a location qualifier; the declaration
        // scan records them with their resource names and the locations GLSL
        // gives them (-1 when none was given). In a separable program they
        // are resources of its first or last stage like its plain inputs and
        // outputs.
        auto aggregateInterfaceEntry = [](const GLShaderDeclaration& leaf,
                                          GLbitfield stageBit) {
            GLProgramResourceEntry entry;
            entry.name = leaf.name;
            entry.type = leaf.type;
            entry.arraySize = leaf.arraySize;
            entry.isArray = leaf.isArray;
            entry.location = leaf.explicitLocation;
            entry.locationComponent = std::max<GLint>(leaf.explicitComponent, 0);
            entry.referencedBy = stageBit;
            entry.isPerPatch = leaf.perPatch;
            return entry;
        };
        // A block listed that way is not read again by the text scans of
        // input and output blocks below.
        auto scanListedBlock = [](const std::vector<GLShaderDeclaration>& leaves,
                                  const std::string& blockName) {
            return std::any_of(leaves.begin(), leaves.end(),
                               [&](const GLShaderDeclaration& leaf) {
                                   return leaf.interfaceBlockName == blockName;
                               });
        };
        // Separable FS: its `in` varyings become the program's
        // GL_PROGRAM_INPUT. For regular linked programs the FS
        // inputs are cross-stage varyings (consumed by linker, not
        // exposed as program inputs). But for a separable FS there's
        // no preceding-stage program, so the FS inputs ARE the
        // program inputs per GL 4.6 §7.3.1.1. CTS
        // `separate-programs-fragment` declares `in vec4 vs_color;`
        // and expects ACTIVE_RESOURCES=1 on GL_PROGRAM_INPUT.
        // A separable program whose first stage is a mesh stage
        // (GL_EXT_mesh_shader) has no such inputs: its own mesh stage feeds
        // its fragment inputs.
        if (programObject->separable && vsShader == nullptr &&
            geometryShader == nullptr && tessControlShader == nullptr &&
            tessEvalShader == nullptr && fsShader != nullptr &&
            meshStageShader == nullptr) {
            GLint nextInputLoc = 0;
            for (const auto& input : fsShader->declaredInputs) {
                GLProgramResourceEntry entry;
                entry.name = input.isArray
                    ? (input.name + "[0]") : input.name;
                entry.type = input.type;
                entry.arraySize = input.arraySize;
                entry.isArray = input.isArray;
                entry.location = input.explicitLocation >= 0
                    ? input.explicitLocation : nextInputLoc;
                entry.locationComponent = std::max<GLint>(input.explicitComponent, 0);
                entry.referencedBy = 0x02;  // fragment
                const GLint consumed = std::max<GLint>(1, input.arraySize);
                nextInputLoc = entry.location + consumed;
                programObject->resourceInputs.push_back(std::move(entry));
            }
            for (const auto& input : fsShader->declaredAggregateInputs) {
                programObject->resourceInputs.push_back(
                    aggregateInterfaceEntry(input, 0x02 /*fragment*/));
            }
        }
        // Separable GS / TCS / TES: their `in` interface blocks
        // (typically `in gl_PerVertex { … } gl_in[]`) become
        // GL_PROGRAM_INPUT. CTS `separate-programs-geometry`
        // declares `in gl_PerVertex { vec4 gl_Position; … } gl_in[];`
        // and queries `glGetProgramResourceIndex(GL_PROGRAM_INPUT,
        // "gl_PerVertex.gl_Position")`. Naming follows §7.3.1.1:
        // with an instance name (`gl_in` here, or bare), members
        // are prefixed with the block TYPE name.
        {
            GLShaderObject* firstNonVsStage = nullptr;
            if (programObject->separable && vsShader == nullptr) {
                for (GLuint shaderId : programObject->attachedShaders) {
                    GLShaderObject* s = impl_->objects->shaders().get(shaderId);
                    if (s == nullptr) continue;
                    if (s->stage == GL_GEOMETRY_SHADER ||
                        s->stage == GL_TESS_CONTROL_SHADER ||
                        s->stage == GL_TESS_EVALUATION_SHADER) {
                        firstNonVsStage = s;
                        break;
                    }
                }
            }
            if (firstNonVsStage != nullptr) {
                const GLbitfield stageBit =
                    (firstNonVsStage->stage == GL_GEOMETRY_SHADER)        ? 0x04 :
                    (firstNonVsStage->stage == GL_TESS_CONTROL_SHADER)    ? 0x08 :
                    (firstNonVsStage->stage == GL_TESS_EVALUATION_SHADER) ? 0x10 : 0;
                const std::string& src = firstNonVsStage->source;
                GLint nextInputLoc = 0;
                auto pushInputIfMissing = [&](GLProgramResourceEntry entry) {
                    const auto existing = std::find_if(
                        programObject->resourceInputs.begin(),
                        programObject->resourceInputs.end(),
                        [&](const GLProgramResourceEntry& e) {
                            return e.name == entry.name;
                        });
                    if (existing == programObject->resourceInputs.end()) {
                        programObject->resourceInputs.push_back(std::move(entry));
                    }
                };
                for (const auto& input : firstNonVsStage->declaredInputs) {
                    GLProgramResourceEntry entry;
                    entry.name = input.isArray
                        ? (input.name + "[0]") : input.name;
                    entry.type = input.type;
                    entry.arraySize = input.arraySize;
                    entry.isArray = input.isArray;
                    entry.location = input.explicitLocation >= 0
                        ? input.explicitLocation : nextInputLoc;
                    entry.locationComponent = std::max<GLint>(input.explicitComponent, 0);
                    entry.referencedBy = stageBit;
                    const GLint consumed = std::max<GLint>(1, input.arraySize);
                    nextInputLoc = entry.location + consumed;
                    pushInputIfMissing(std::move(entry));
                }
                for (const auto& input : firstNonVsStage->declaredAggregateInputs) {
                    pushInputIfMissing(aggregateInterfaceEntry(input, stageBit));
                }
                // Per-stage built-in inputs exposed on separable
                // programs. GL 4.6 §7.3.1.1 treats these as
                // GL_PROGRAM_INPUT when the stage is the first stage
                // of its own program. CTS
                // `separate-programs-tess-control` expects
                // `gl_InvocationID` in the input list (length 16).
                auto sourceUsesIdent2 = [](const std::string& s, const char* ident) {
                    const std::size_t ilen = std::strlen(ident);
                    std::size_t pos = 0;
                    while ((pos = s.find(ident, pos)) != std::string::npos) {
                        const bool lb = (pos == 0) ||
                            !(std::isalnum(static_cast<unsigned char>(s[pos - 1])) || s[pos - 1] == '_');
                        const bool rb = (pos + ilen == s.size()) ||
                            !(std::isalnum(static_cast<unsigned char>(s[pos + ilen])) || s[pos + ilen] == '_');
                        if (lb && rb) return true;
                        pos += ilen;
                    }
                    return false;
                };
                auto pushBuiltinInput = [&](const char* name, GLenum type) {
                    GLProgramResourceEntry entry;
                    entry.name = name;
                    entry.type = type;
                    entry.location = -1;
                    entry.arraySize = 1;
                    entry.referencedBy = stageBit;
                    pushInputIfMissing(std::move(entry));
                };
                if (firstNonVsStage->stage == GL_TESS_CONTROL_SHADER ||
                    firstNonVsStage->stage == GL_TESS_EVALUATION_SHADER) {
                    if (sourceUsesIdent2(src, "gl_InvocationID")) {
                        pushBuiltinInput("gl_InvocationID", GL_INT);
                    }
                    if (sourceUsesIdent2(src, "gl_PatchVerticesIn")) {
                        pushBuiltinInput("gl_PatchVerticesIn", GL_INT);
                    }
                    if (sourceUsesIdent2(src, "gl_PrimitiveID")) {
                        pushBuiltinInput("gl_PrimitiveID", GL_INT);
                    }
                }
                if (firstNonVsStage->stage == GL_TESS_EVALUATION_SHADER) {
                    if (sourceUsesIdent2(src, "gl_TessCoord")) {
                        pushBuiltinInput("gl_TessCoord", GL_FLOAT_VEC3);
                    }
                    if (sourceUsesIdent2(src, "gl_TessLevelOuter")) {
                        pushBuiltinInput("gl_TessLevelOuter", GL_FLOAT);
                    }
                    if (sourceUsesIdent2(src, "gl_TessLevelInner")) {
                        pushBuiltinInput("gl_TessLevelInner", GL_FLOAT);
                    }
                }
                if (firstNonVsStage->stage == GL_GEOMETRY_SHADER) {
                    if (sourceUsesIdent2(src, "gl_PrimitiveIDIn")) {
                        pushBuiltinInput("gl_PrimitiveIDIn", GL_INT);
                    }
                    if (sourceUsesIdent2(src, "gl_InvocationID")) {
                        pushBuiltinInput("gl_InvocationID", GL_INT);
                    }
                }
                // Source-text scan for `in <BlockName> { <members> } [<inst>] ;`
                // — mirrors the output-block scan in the VS/TES/GS
                // separable output path below.
                const std::string inKw = "in ";
                std::size_t sp = 0;
                while ((sp = src.find(inKw, sp)) != std::string::npos) {
                    const bool lb = (sp == 0) ||
                        !(std::isalnum(static_cast<unsigned char>(src[sp - 1])) || src[sp - 1] == '_');
                    if (!lb) { sp += inKw.size(); continue; }
                    std::size_t p = sp + inKw.size();
                    while (p < src.size() && (src[p] == ' ' || src[p] == '\t')) ++p;
                    const std::size_t nameStart = p;
                    while (p < src.size() &&
                           (std::isalnum(static_cast<unsigned char>(src[p])) || src[p] == '_')) ++p;
                    const std::string blockName = src.substr(nameStart, p - nameStart);
                    if (blockName.empty()) { sp += inKw.size(); continue; }
                    while (p < src.size() &&
                           (src[p] == ' ' || src[p] == '\t' || src[p] == '\n' || src[p] == '\r')) ++p;
                    if (p >= src.size() || src[p] != '{') {
                        sp += inKw.size();
                        continue;
                    }
                    const std::size_t bodyStart = p + 1;
                    int depth = 1;
                    std::size_t q = bodyStart;
                    while (q < src.size() && depth > 0) {
                        if (src[q] == '{') ++depth;
                        else if (src[q] == '}') --depth;
                        ++q;
                    }
                    if (depth != 0) { sp = p + 1; continue; }
                    if (scanListedBlock(firstNonVsStage->declaredAggregateInputs, blockName)) {
                        sp = q;
                        continue;
                    }
                    const std::string body = src.substr(bodyStart, q - 1 - bodyStart);
                    std::size_t stmtStart = 0;
                    while (stmtStart < body.size()) {
                        const std::size_t semi = body.find(';', stmtStart);
                        if (semi == std::string::npos) break;
                        std::string stmt = body.substr(stmtStart, semi - stmtStart);
                        stmtStart = semi + 1;
                        auto lstrip = [](std::string& s) {
                            std::size_t i = 0;
                            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
                            s.erase(0, i);
                        };
                        auto rstrip = [](std::string& s) {
                            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
                        };
                        lstrip(stmt); rstrip(stmt);
                        if (stmt.empty()) continue;
                        // Parse "TYPE name[ array ]".
                        std::size_t ws = 0;
                        while (ws < stmt.size() && !std::isspace(static_cast<unsigned char>(stmt[ws]))) ++ws;
                        const std::string typeWord = stmt.substr(0, ws);
                        std::string rest = stmt.substr(ws);
                        lstrip(rest);
                        GLenum memberType = GL_FLOAT;
                        if (typeWord == "float")      memberType = GL_FLOAT;
                        else if (typeWord == "vec2")  memberType = GL_FLOAT_VEC2;
                        else if (typeWord == "vec3")  memberType = GL_FLOAT_VEC3;
                        else if (typeWord == "vec4")  memberType = GL_FLOAT_VEC4;
                        else if (typeWord == "int")   memberType = GL_INT;
                        else if (typeWord == "ivec2") memberType = GL_INT_VEC2;
                        else if (typeWord == "ivec3") memberType = GL_INT_VEC3;
                        else if (typeWord == "ivec4") memberType = GL_INT_VEC4;
                        else if (typeWord == "uint")  memberType = GL_UNSIGNED_INT;
                        else if (typeWord == "uvec2") memberType = GL_UNSIGNED_INT_VEC2;
                        else if (typeWord == "uvec3") memberType = GL_UNSIGNED_INT_VEC3;
                        else if (typeWord == "uvec4") memberType = GL_UNSIGNED_INT_VEC4;
                        else if (typeWord == "mat2")  memberType = GL_FLOAT_MAT2;
                        else if (typeWord == "mat3")  memberType = GL_FLOAT_MAT3;
                        else if (typeWord == "mat4")  memberType = GL_FLOAT_MAT4;
                        // Walk the rest token-by-token: comma-separated
                        // names, each optionally followed by `[size]`.
                        std::size_t namePos = 0;
                        while (namePos < rest.size()) {
                            while (namePos < rest.size() && std::isspace(static_cast<unsigned char>(rest[namePos]))) ++namePos;
                            std::size_t nameEnd = namePos;
                            while (nameEnd < rest.size() &&
                                   (std::isalnum(static_cast<unsigned char>(rest[nameEnd])) ||
                                    rest[nameEnd] == '_')) ++nameEnd;
                            if (nameEnd == namePos) break;
                            const std::string memberName = rest.substr(namePos, nameEnd - namePos);
                            namePos = nameEnd;
                            // Skip array subscript if present.
                            while (namePos < rest.size() && std::isspace(static_cast<unsigned char>(rest[namePos]))) ++namePos;
                            if (namePos < rest.size() && rest[namePos] == '[') {
                                int bd = 1; ++namePos;
                                while (namePos < rest.size() && bd > 0) {
                                    if (rest[namePos] == '[') ++bd;
                                    else if (rest[namePos] == ']') --bd;
                                    ++namePos;
                                }
                            }
                            GLProgramResourceEntry entry;
                            entry.name = blockName + "." + memberName;
                            entry.type = memberType;
                            entry.arraySize = 1;
                            entry.location = nextInputLoc++;
                            entry.referencedBy = stageBit;
                            pushInputIfMissing(std::move(entry));
                            // Advance past any trailing `,`.
                            while (namePos < rest.size() &&
                                   (rest[namePos] == ' ' || rest[namePos] == '\t' ||
                                    rest[namePos] == ',')) ++namePos;
                        }
                    }
                    sp = q;
                }
            }
        }
        // Separable programs: the last vertex-processing stage's
        // outputs become the program's `GL_PROGRAM_OUTPUT`. For a
        // separable VS / GS / TES-only program those stages' built-in
        // `gl_Position` (and user-declared varyings / output blocks)
        // are the program outputs. CTS
        // `program_interface_query.separate-programs-vertex` declares
        // `out Color { float r, g, b; vec4 iLikePie; } vs_color;` and
        // `out gl_PerVertex { vec4 gl_Position; };` in the VS and
        // expects ACTIVE_RESOURCES=5 on GL_PROGRAM_OUTPUT.
        if (programObject->separable && fsShader == nullptr) {
            // "Last vertex-processing stage" is a PIPELINE-ORDER property, not
            // an attachment-order one. Scanning attachedShaders and overwriting
            // on every match returns whichever stage happened to be attached
            // last, which for a TCS+TES program is the TCS when the app attached
            // it second. Rank the stages and keep the maximum.
            auto vsStageRank = [](GLenum stage) -> int {
                switch (stage) {
                    case GL_VERTEX_SHADER:          return 0;
                    case GL_TESS_CONTROL_SHADER:    return 1;
                    case GL_TESS_EVALUATION_SHADER: return 2;
                    case GL_GEOMETRY_SHADER:        return 3;
                    default:                        return -1;
                }
            };
            GLShaderObject* lastVsStage = nullptr;
            int lastVsStageRank = -1;
            for (GLuint shaderId : programObject->attachedShaders) {
                GLShaderObject* s = impl_->objects->shaders().get(shaderId);
                if (s == nullptr) continue;
                const int rank = vsStageRank(s->stage);
                if (rank > lastVsStageRank) {
                    lastVsStageRank = rank;
                    lastVsStage = s;
                }
            }
            if (lastVsStage != nullptr) {
                // `gl_Position` is always an output of the last vertex-
                // processing stage (GL 4.6 §11.1). Canonical name +
                // type, no location. For TCS/TES/GS the stage
                // re-declares `out gl_PerVertex { ... } gl_out[]`, so
                // spec §7.3.1.1 names the output `gl_PerVertex.gl_Position`
                // — see the output-block scan below.
                const GLbitfield stageBit =
                    (lastVsStage->stage == GL_VERTEX_SHADER) ? 0x01 :
                    (lastVsStage->stage == GL_TESS_CONTROL_SHADER) ? 0x08 :
                    (lastVsStage->stage == GL_TESS_EVALUATION_SHADER) ? 0x10 :
                    (lastVsStage->stage == GL_GEOMETRY_SHADER) ? 0x04 : 0;
                // Only VS exposes bare `gl_Position`; other stages
                // get the member named through the out-gl_PerVertex block.
                if (lastVsStage->stage == GL_VERTEX_SHADER) {
                    addBuiltIn(programObject->resourceOutputs,
                               "gl_Position", GL_FLOAT_VEC4, stageBit);
                }
                // User varyings declared as simple `out TYPE name;` in
                // VS are already picked up by the scanner's
                // declaredOutputs. We'd push them into resourceOutputs
                // below; but the existing FS loop skips non-FS stages.
                // Mirror it here for the VS-only separable case.
                GLint nextVaryingLoc = 0;
                // Pre-scan the stage source for `patch out ... NAME`
                // patterns so we can mark matching entries as
                // isPerPatch=true. TCS declares these for per-patch
                // outputs; TES can `patch in ...` but that's inputs.
                std::set<std::string> perPatchOutputNames;
                if (lastVsStage->stage == GL_TESS_CONTROL_SHADER) {
                    const std::string& s = lastVsStage->source;
                    const std::string patchKw = "patch ";
                    std::size_t pp = 0;
                    while ((pp = s.find(patchKw, pp)) != std::string::npos) {
                        const bool lb = (pp == 0) ||
                            !(std::isalnum(static_cast<unsigned char>(s[pp - 1])) || s[pp - 1] == '_');
                        if (!lb) { pp += patchKw.size(); continue; }
                        std::size_t q2 = pp + patchKw.size();
                        while (q2 < s.size() && std::isspace(static_cast<unsigned char>(s[q2]))) ++q2;
                        // Expect "out".
                        if (q2 + 3 < s.size() && s.compare(q2, 3, "out") == 0 &&
                            !(std::isalnum(static_cast<unsigned char>(s[q2 + 3])) || s[q2 + 3] == '_')) {
                            q2 += 3;
                            while (q2 < s.size() && std::isspace(static_cast<unsigned char>(s[q2]))) ++q2;
                            // Read the type identifier.
                            while (q2 < s.size() &&
                                   (std::isalnum(static_cast<unsigned char>(s[q2])) || s[q2] == '_')) ++q2;
                            while (q2 < s.size() && std::isspace(static_cast<unsigned char>(s[q2]))) ++q2;
                            // Read the variable name.
                            std::size_t nameStart = q2;
                            while (q2 < s.size() &&
                                   (std::isalnum(static_cast<unsigned char>(s[q2])) || s[q2] == '_')) ++q2;
                            if (q2 > nameStart) {
                                perPatchOutputNames.insert(s.substr(nameStart, q2 - nameStart));
                            }
                        }
                        pp = q2;
                    }
                }
                for (const auto& output : lastVsStage->declaredOutputs) {
                    GLProgramResourceEntry entry;
                    entry.name = output.isArray
                        ? (output.name + "[0]") : output.name;
                    entry.type = output.type;
                    entry.arraySize = output.arraySize;
                    entry.isArray = output.isArray;
                    // GL 4.6 §7.3.1.1: a resource with no assigned location
                    // reports -1. Only VS inputs and FS outputs receive
                    // linker-assigned locations; a TCS/TES/GS varying that the
                    // GLSL never gave `layout(location=)` has none, so inventing
                    // a sequential one is wrong. Gated on the stage actually
                    // being past the VS so separable VS-only programs keep
                    // today's behaviour and only the newly-reachable tess/GS
                    // shape changes.
                    const bool linkerAssignsLocation =
                        lastVsStage != nullptr &&
                        lastVsStage->stage == GL_VERTEX_SHADER;
                    entry.location = output.explicitLocation >= 0
                        ? output.explicitLocation
                        : (linkerAssignsLocation ? nextVaryingLoc : -1);
                    entry.locationComponent = std::max<GLint>(output.explicitComponent, 0);
                    entry.referencedBy = stageBit;
                    // GL 4.6 §7.3.1: GL_LOCATION_INDEX is meaningful
                    // only for fragment shader outputs (dual-source
                    // blend index). VS / GS / TES outputs report -1.
                    entry.locationIndex = -1;
                    entry.isPerPatch = perPatchOutputNames.count(output.name) != 0;
                    const GLint consumed = std::max<GLint>(1, output.arraySize);
                    nextVaryingLoc = entry.location + consumed;
                    programObject->resourceOutputs.push_back(std::move(entry));
                }
                for (const auto& output : lastVsStage->declaredAggregateOutputs) {
                    GLProgramResourceEntry entry = aggregateInterfaceEntry(output, stageBit);
                    // LOCATION_INDEX belongs to fragment outputs only.
                    entry.locationIndex = -1;
                    programObject->resourceOutputs.push_back(std::move(entry));
                }
                // Output interface blocks — the scanner can't see
                // them through its brace-depth bug, so do a focused
                // source-text scan for `out BlockName { members } inst;`.
                // Per GL 4.6 §7.3.1.1, members of a block WITH an
                // instance name are named "BlockTypeName.member".
                const std::string& vsSrc = lastVsStage->source;
                const std::string outKw = "out ";
                std::size_t scanPos = 0;
                while ((scanPos = vsSrc.find(outKw, scanPos)) != std::string::npos) {
                    const bool leftBoundary = (scanPos == 0) ||
                        !(std::isalnum(static_cast<unsigned char>(vsSrc[scanPos - 1])) ||
                          vsSrc[scanPos - 1] == '_');
                    if (!leftBoundary) { scanPos += outKw.size(); continue; }
                    // Parse the next identifier (block type name).
                    std::size_t p = scanPos + outKw.size();
                    while (p < vsSrc.size() &&
                           (vsSrc[p] == ' ' || vsSrc[p] == '\t')) { ++p; }
                    const std::size_t nameStart = p;
                    while (p < vsSrc.size() &&
                           (std::isalnum(static_cast<unsigned char>(vsSrc[p])) || vsSrc[p] == '_')) { ++p; }
                    const std::string blockName = vsSrc.substr(nameStart, p - nameStart);
                    if (blockName.empty()) { scanPos += outKw.size(); continue; }
                    // Expect '{' (possibly after whitespace).
                    while (p < vsSrc.size() &&
                           (vsSrc[p] == ' ' || vsSrc[p] == '\t' ||
                            vsSrc[p] == '\n' || vsSrc[p] == '\r')) { ++p; }
                    if (p >= vsSrc.size() || vsSrc[p] != '{') {
                        scanPos += outKw.size();
                        continue;
                    }
                    // Skip `out gl_PerVertex { ... };` ONLY for VS —
                    // bare `gl_Position` was already added via the
                    // built-in path. For TCS/TES/GS the test expects
                    // `gl_PerVertex.gl_Position` (block-member naming).
                    if (blockName == "gl_PerVertex" &&
                        lastVsStage->stage == GL_VERTEX_SHADER) {
                        scanPos = p + 1;
                        continue;
                    }
                    const std::size_t bodyStart = p + 1;
                    int depth = 1;
                    std::size_t q = bodyStart;
                    while (q < vsSrc.size() && depth > 0) {
                        if (vsSrc[q] == '{') ++depth;
                        else if (vsSrc[q] == '}') --depth;
                        ++q;
                    }
                    if (depth != 0) { scanPos = p + 1; continue; }
                    if (scanListedBlock(lastVsStage->declaredAggregateOutputs, blockName)) {
                        scanPos = q;
                        continue;
                    }
                    // Detect instance name after the closing `}`. If
                    // `} inst;` or `} inst[N];` → members use block-type-
                    // name prefix. If `} ;` (no instance) → bare member
                    // names. Per GL 4.6 §7.3.1.1.
                    std::size_t afterClose = q;
                    while (afterClose < vsSrc.size() &&
                           std::isspace(static_cast<unsigned char>(vsSrc[afterClose]))) ++afterClose;
                    const bool hasInstance = afterClose < vsSrc.size() &&
                        (std::isalpha(static_cast<unsigned char>(vsSrc[afterClose])) ||
                         vsSrc[afterClose] == '_');
                    // Body is vsSrc[bodyStart, q-1). Split on ';'.
                    const std::string body = vsSrc.substr(bodyStart, q - 1 - bodyStart);
                    std::size_t stmtStart = 0;
                    while (stmtStart < body.size()) {
                        const std::size_t semi = body.find(';', stmtStart);
                        if (semi == std::string::npos) break;
                        std::string stmt = body.substr(stmtStart, semi - stmtStart);
                        stmtStart = semi + 1;
                        // Tokenize: strip leading/trailing ws.
                        auto lstrip = [](std::string& s) {
                            std::size_t i = 0;
                            while (i < s.size() &&
                                   (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
                            s.erase(0, i);
                        };
                        auto rstrip = [](std::string& s) {
                            while (!s.empty() &&
                                   (s.back() == ' ' || s.back() == '\t' ||
                                    s.back() == '\n' || s.back() == '\r')) s.pop_back();
                        };
                        lstrip(stmt); rstrip(stmt);
                        if (stmt.empty()) continue;
                        // Parse "TYPE name1[, name2, ...]".
                        std::size_t sp = 0;
                        while (sp < stmt.size() &&
                               !(stmt[sp] == ' ' || stmt[sp] == '\t')) ++sp;
                        const std::string typeWord = stmt.substr(0, sp);
                        std::string rest = stmt.substr(sp);
                        lstrip(rest);
                        GLenum memberType = GL_FLOAT;
                        if (typeWord == "float")      memberType = GL_FLOAT;
                        else if (typeWord == "vec2")  memberType = GL_FLOAT_VEC2;
                        else if (typeWord == "vec3")  memberType = GL_FLOAT_VEC3;
                        else if (typeWord == "vec4")  memberType = GL_FLOAT_VEC4;
                        else if (typeWord == "int")   memberType = GL_INT;
                        else if (typeWord == "ivec2") memberType = GL_INT_VEC2;
                        else if (typeWord == "ivec3") memberType = GL_INT_VEC3;
                        else if (typeWord == "ivec4") memberType = GL_INT_VEC4;
                        else if (typeWord == "uint")  memberType = GL_UNSIGNED_INT;
                        else if (typeWord == "uvec2") memberType = GL_UNSIGNED_INT_VEC2;
                        else if (typeWord == "uvec3") memberType = GL_UNSIGNED_INT_VEC3;
                        else if (typeWord == "uvec4") memberType = GL_UNSIGNED_INT_VEC4;
                        else if (typeWord == "mat2")  memberType = GL_FLOAT_MAT2;
                        else if (typeWord == "mat3")  memberType = GL_FLOAT_MAT3;
                        else if (typeWord == "mat4")  memberType = GL_FLOAT_MAT4;
                        // Multiple comma-separated names.
                        std::size_t namePos = 0;
                        while (namePos < rest.size()) {
                            std::size_t nameEnd = namePos;
                            while (nameEnd < rest.size() &&
                                   (std::isalnum(static_cast<unsigned char>(rest[nameEnd])) ||
                                    rest[nameEnd] == '_')) ++nameEnd;
                            if (nameEnd == namePos) break;
                            const std::string memberName =
                                rest.substr(namePos, nameEnd - namePos);
                            GLProgramResourceEntry entry;
                            // With-instance blocks use block-type-
                            // name prefix per §7.3.1.1; no-instance
                            // blocks use bare member names.
                            entry.name = hasInstance
                                ? (blockName + "." + memberName)
                                : memberName;
                            entry.type = memberType;
                            entry.arraySize = 1;
                            entry.location = nextVaryingLoc++;
                            entry.referencedBy = stageBit;
                            // VS varying block members: LOCATION_INDEX
                            // is only meaningful for FS outputs.
                            entry.locationIndex = -1;
                            programObject->resourceOutputs.push_back(std::move(entry));
                            namePos = nameEnd;
                            // Skip whitespace + optional ',' or trailing.
                            while (namePos < rest.size() &&
                                   (rest[namePos] == ' ' || rest[namePos] == ',' ||
                                    rest[namePos] == '\t' || rest[namePos] == '\n')) ++namePos;
                        }
                    }
                    scanPos = q;
                }
            }
        }
    }

    // GL 4.0 subroutines — populate per-stage
    // `resourceSubroutines[stage]` / `resourceSubroutineUniforms[stage]`
    // from each attached shader's GLSL source. No SPIR-V path: we
    // don't emulate Metal-side subroutine dispatch yet, but
    // introspection queries work so `glGetSubroutineUniformLocation`
    // / `glGetActiveSubroutineUniformiv` / PIQ's
    // `GL_*_SUBROUTINE*` interfaces all report spec-correct metadata.
    // CTS `program_interface_query.subroutines-{vertex,tcs,tes,gs,fragment,compute}`
    // exercise these six stages independently.
    {
        auto stageIndex = [](GLenum st) -> int {
            switch (st) {
                case GL_VERTEX_SHADER:          return 0;
                case GL_TESS_CONTROL_SHADER:    return 1;
                case GL_TESS_EVALUATION_SHADER: return 2;
                case GL_GEOMETRY_SHADER:        return 3;
                case GL_FRAGMENT_SHADER:        return 4;
                case GL_COMPUTE_SHADER:         return 5;
                // GL_EXT_mesh_shader 7.10 (tables 7.9 and 7.10).
                case GL_TASK_SHADER_EXT:        return 6;
                case GL_MESH_SHADER_EXT:        return 7;
                default:                        return -1;
            }
        };
        for (GLuint shaderId : programObject->attachedShaders) {
            GLShaderObject* sh = impl_->objects->shaders().get(shaderId);
            if (sh == nullptr) continue;
            const int si = stageIndex(sh->stage);
            if (si < 0) continue;
            scanSubroutineDeclarations(
                sh->source,
                programObject->resourceSubroutines[si],
                programObject->resourceSubroutineUniforms[si]);
        }
        resetProgramSubroutineSelections(*programObject, false);
    }

    // Run SPIRV-Cross on each attached stage's cached SPIR-V (compiled by
    // GLContext::compileShader and stashed on the shader object). This is
    // best-effort: if translation fails the program still links and falls
    // back to the hardcoded solid-color draw path, but the diagnostic
    // record captures the SPIRV-Cross error so BAR sees what happened.
    resetTranslatedExecutable();

    ShaderTranslator translator;
    {
        // ARB_shading_language_include: the link re-parses every attached
        // source, so it resolves #include with the union of the attached
        // shaders' search points over the context's named-string tree.
        std::vector<std::string> includeSearchPaths;
        for (GLuint attachedId : programObject->attachedShaders) {
            if (const GLShaderObject* attached = impl_->objects->shaders().get(attachedId)) {
                includeSearchPaths.insert(includeSearchPaths.end(),
                                          attached->includeSearchPaths.begin(),
                                          attached->includeSearchPaths.end());
            }
        }
        impl_->namedStringResolver.tree = &impl_->namedStrings;
        translator.setIncludeEnvironment(&impl_->namedStringResolver, std::move(includeSearchPaths));
    }
    BindingMap bindings;
    ExtensionContext fp64ExtensionContext(*this);
    const bool fp64EmulationAvailable =
        extensions::fp64::shaderTranslationSupported(fp64ExtensionContext);

    // R08 secondary/two-side: fragment compatibility lowering consumes a
    // complete four-slot front/back primary/secondary interface even when a
    // Piglit producer writes only one requested member. Per-shader compilation
    // cannot see that consumer, so rebuild only the actual final GLSL producer
    // (GS, otherwise TES, otherwise VS) with declaration-only padding at the
    // locations coordinated with the rewritten fragment inputs. Do not append
    // assignments: unwritten legacy outputs retain their ordinary undefined
    // value semantics.
    bool hasCompatColorFinalProducerPair = false;
    auto padCompatColorFinalProducer = [&]() -> bool {
        if (fragmentShader == nullptr || fragmentShader->isSpirvBinary) {
            return true;
        }
        const CompatShaderRewriteResult fsRewrite =
            rewriteCompatShader(fragmentShader->source, GL_FRAGMENT_SHADER);
        const bool needsPrimary = fsRewrite.legacy.usesFragmentColor;
        const bool needsSecondary =
            fsRewrite.legacy.usesFragmentSecondaryColor;
        if (!needsPrimary && !needsSecondary) {
            return true;
        }

        GLShaderObject* producer = geometryShader != nullptr
            ? geometryShader
            : (tessEvalShader != nullptr ? tessEvalShader : vertexShader);
        if (producer == nullptr || producer->isSpirvBinary) {
            return true;
        }

        const GLenum producerStage = producer->stage;
        // Every other compilation unit of the producer stage links alongside
        // the padded one (main may sit in any of them); each takes the same
        // source rewrites the same-stage link applies.
        std::vector<std::string> producerCompanions;
        int declaredProducerSourceVersion = glslDeclaredSourceVersion(producer->source);
        {
            const std::vector<GLShaderObject*>& producerUnits =
                producerStage == GL_GEOMETRY_SHADER ? geometryShaderObjects
                : producerStage == GL_TESS_EVALUATION_SHADER ? tessEvalShaderObjects
                : vertexShaderObjects;
            for (const GLShaderObject* unit : producerUnits) {
                if (unit == nullptr || unit == producer || unit->isSpirvBinary) {
                    continue;
                }
                declaredProducerSourceVersion = std::min(
                    declaredProducerSourceVersion, glslDeclaredSourceVersion(unit->source));
                CompatShaderRewriteResult unitRewrite =
                    rewriteCompatShader(unit->source, producerStage);
                std::string unitSource =
                    unitRewrite.didRewrite ? unitRewrite.source : unit->source;
                unitSource = rewriteShaderDrawParametersForSpirv(
                    unitSource, producerStage);
                unitSource = rewriteUnsizedUniformArrayInitializersForSpirv(
                    unitSource);
                unitSource = rewriteImageSamplesForSpirv(unitSource);
                if (producerStage == GL_VERTEX_SHADER) {
                    unitSource = rewriteDuplicateVertexInputLocationsForSpirv(
                        std::move(unitSource));
                }
                producerCompanions.push_back(std::move(unitSource));
            }
        }
        CompatShaderRewriteResult producerRewrite;
        std::string paddedSource;
        if (hasGeometryShader4LinkView &&
            producerStage == GL_GEOMETRY_SHADER) {
            paddedSource = producer->source;
        } else {
            producerRewrite = rewriteCompatShader(
                producer->source, producerStage);
            paddedSource = producerRewrite.didRewrite
                ? std::move(producerRewrite.source)
                : producer->source;
        }
        // First pad declarations without forcing locations. Pair the actual
        // final producer directly with the rewritten fragment shader in one
        // glslang program; link+mapIO then assigns a collision-free shared
        // location table that includes unrelated user varyings.
        ensureCompatColorProducerOutputs(
            paddedSource, needsPrimary, needsSecondary,
            fsRewrite.legacy.fragmentColorInterpolationQualifier,
            fsRewrite.legacy.fragmentSecondaryColorInterpolationQualifier);
        paddedSource = rewriteShaderDrawParametersForSpirv(
            paddedSource, producerStage);
        paddedSource = rewriteUnsizedUniformArrayInitializersForSpirv(
            paddedSource);
        paddedSource = rewriteImageSamplesForSpirv(paddedSource);
        if (producerStage == GL_VERTEX_SHADER) {
            paddedSource = rewriteDuplicateVertexInputLocationsForSpirv(
                std::move(paddedSource));
        }

        // GLSL 1.30 §4.3.7 (unchanged through 4.x for these builtins): when
        // the fragment shader statically uses gl_Color, its interpolation
        // qualifier must match statically-used gl_FrontColor/gl_BackColor in
        // the last vertex stage; likewise the secondary set. glslang allows
        // cross-stage interpolation mismatches by design and the pair link
        // below succeeds, so the check has to live here. "Statically used"
        // excludes a bare redeclaration; an unredeclared builtin carries the
        // empty qualifier, which is distinct from an explicit "smooth".
        if (producerStage == GL_VERTEX_SHADER) {
            const auto& vsLegacy = producerRewrite.legacy;
            const auto& fsLegacy = fsRewrite.legacy;
            auto setMismatch = [](bool fsUsed, const std::string& fsQual,
                                  bool frontUsed, const std::string& frontQual,
                                  bool backUsed, const std::string& backQual) {
                if (!fsUsed) {
                    return false;
                }
                if (frontUsed && frontQual != fsQual) {
                    return true;
                }
                if (backUsed && backQual != fsQual) {
                    return true;
                }
                return false;
            };
            const bool primaryMismatch = setMismatch(
                fsLegacy.fragmentColorStaticallyUsed,
                fsLegacy.fragmentColorInterpolationQualifier,
                vsLegacy.frontColorStaticallyUsed,
                vsLegacy.frontColorInterpolationQualifier,
                vsLegacy.backColorStaticallyUsed,
                vsLegacy.backColorInterpolationQualifier);
            const bool secondaryMismatch = setMismatch(
                fsLegacy.fragmentSecondaryColorStaticallyUsed,
                fsLegacy.fragmentSecondaryColorInterpolationQualifier,
                vsLegacy.frontSecondaryColorStaticallyUsed,
                vsLegacy.frontSecondaryColorInterpolationQualifier,
                vsLegacy.backSecondaryColorStaticallyUsed,
                vsLegacy.backSecondaryColorInterpolationQualifier);
            if (primaryMismatch || secondaryMismatch) {
                programObject->linkLog = primaryMismatch
                    ? "error: interpolation qualifiers of gl_Color and "
                      "gl_FrontColor/gl_BackColor must match "
                      "(GLSL 1.30 §4.3.7)"
                    : "error: interpolation qualifiers of gl_SecondaryColor "
                      "and gl_FrontSecondaryColor/gl_BackSecondaryColor "
                      "must match (GLSL 1.30 §4.3.7)";
                Runtime::shared().recordShaderTranslation({
                    programTag + "-compat-color-interp-match", "link",
                    quickHash(paddedSource), linkVertexHash, linkFragmentHash,
                    programObject->linkLog, "", false
                });
                restorePriorExecutableForFailedRelink();
                return false;
            }
        }

        std::string fragmentLinkSource = fsRewrite.didRewrite
            ? fsRewrite.source
            : fragmentShader->source;
        fragmentLinkSource = rewriteShaderDrawParametersForSpirv(
            fragmentLinkSource, GL_FRAGMENT_SHADER);
        fragmentLinkSource = rewriteUnsizedUniformArrayInitializersForSpirv(
            fragmentLinkSource);
        fragmentLinkSource = rewriteImageSamplesForSpirv(fragmentLinkSource);

        std::string compileLog;
        std::vector<std::string> producerSources;
        producerSources.reserve(1 + producerCompanions.size());
        producerSources.push_back(paddedSource);
        for (std::string& companion : producerCompanions) {
            producerSources.push_back(std::move(companion));
        }
        LinkedStagePairSpirv linkedPair = translator.compileGLSLStagePair(
            producerSources, producerStage, fragmentLinkSource, 330, &compileLog,
            declaredProducerSourceVersion,
            glslDeclaredSourceVersion(fragmentShader->source));
        if (!linkedPair.linkSucceeded) {
            programObject->linkLog =
                "compatibility color final-producer padding failed";
            if (!compileLog.empty()) {
                programObject->linkLog += ": " + compileLog;
            }
            Runtime::shared().recordShaderTranslation({
                programTag + "-compat-color-final-producer", "link",
                quickHash(paddedSource), linkVertexHash, linkFragmentHash,
                programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
        GLShaderObject* sharedProducer = producer;
        compatColorFinalProducerLinkObject = *sharedProducer;
        compatColorFinalProducerLinkObject.spirv =
            std::move(linkedPair.producerSpirv);
        compatColorFinalProducerLinkObject.compiled = true;
        compatColorFinalProducerLinkObject.compileLog.clear();
        producer = &compatColorFinalProducerLinkObject;
        auto replaceFinalProducerView = [&](GLShaderObject*& selected,
                                            std::vector<GLShaderObject*>& stages) {
            if (selected != sharedProducer) {
                return;
            }
            selected = producer;
            stages.clear();
            stages.push_back(producer);
        };
        replaceFinalProducerView(geometryShader, geometryShaderObjects);
        replaceFinalProducerView(tessEvalShader, tessEvalShaderObjects);
        replaceFinalProducerView(vertexShader, vertexShaderObjects);
        for (GLShaderObject*& stage : attachedShaderObjects) {
            if (stage == sharedProducer) {
                stage = producer;
            }
        }
        GLShaderObject* sharedFragment = fragmentShader;
        compatColorFragmentLinkObject = *sharedFragment;
        compatColorFragmentLinkObject.spirv =
            std::move(linkedPair.fragmentSpirv);
        compatColorFragmentLinkObject.compiled = true;
        compatColorFragmentLinkObject.compileLog.clear();
        fragmentShader = &compatColorFragmentLinkObject;
        fragmentShaderObjects.clear();
        fragmentShaderObjects.push_back(fragmentShader);
        for (GLShaderObject*& stage : attachedShaderObjects) {
            if (stage == sharedFragment) {
                stage = fragmentShader;
            }
        }
        hasCompatColorFinalProducerPair = true;
        Runtime::shared().recordShaderTranslation({
            programTag + "-compat-color-final-producer", "link",
            quickHash(paddedSource), linkVertexHash, linkFragmentHash,
            "ok", "", true
        });
        return true;
    };

    if (!padCompatColorFinalProducer()) {
        return false;
    }

    // Cross-stage link-failure classification, shared by every boundary
    // that is checked through a front-end pair link: only the GL-spec
    // interface mismatches the front end reports fail glLinkProgram, and
    // everything else keeps the per-stage fallback. Interface-block and
    // array-shape mismatches (member count, order, names or types; block
    // instance array sizes; unsized arrays with different implicit sizes;
    // member component qualifiers) count as well. The default uniform
    // block is merged through the same checks and may report a benign
    // difference there, so a message whose block is the default block is
    // not a mismatch.
    auto crossStageLinkLogIsSpecMismatch = [](const std::string& lg) -> bool {
        auto interfaceMismatchOutsideDefaultBlock = [&lg](const char* needle) {
            std::size_t at = 0;
            while ((at = lg.find(needle, at)) != std::string::npos) {
                const std::size_t next = lg.find("ERROR:", at + 1);
                const std::string_view detail(
                    lg.data() + at,
                    (next == std::string::npos ? lg.size() : next) - at);
                // The legacy clip-plane synthesis appends gl_ClipDistance to a
                // stage's redeclared out gl_PerVertex block; the next stage's
                // redeclared in block may not list it. That difference is the
                // rewrite's, not the application's, and keeps the per-stage
                // route rather than failing the link.
                const bool synthesizedClipDistanceMember =
                    detail.find("Block: gl_PerVertex") != std::string_view::npos &&
                    detail.find("gl_ClipDistance") != std::string_view::npos;
                if (detail.find("_DefaultUniforms") == std::string_view::npos &&
                    !synthesizedClipDistanceMember) {
                    return true;
                }
                at += 1;
            }
            return false;
        };
        return lg.find("Layout binding qualifier must match") != std::string::npos ||
               lg.find("Layout location qualifier must match") != std::string::npos ||
               lg.find("Layout offset qualifier must match") != std::string::npos ||
               lg.find("Layout component qualifier must match") != std::string::npos ||
               lg.find("Layout index qualifier must match") != std::string::npos ||
               lg.find("Interpolation and auxiliary storage qualifiers must match") !=
                   std::string::npos ||
               interfaceMismatchOutsideDefaultBlock("Array sizes must be compatible:") ||
               interfaceMismatchOutsideDefaultBlock("Member names and types must match:") ||
               interfaceMismatchOutsideDefaultBlock("block member has no corresponding member in") ||
               interfaceMismatchOutsideDefaultBlock(
                   "Implicit size of unsized array doesn't match same symbol among multiple shaders") ||
               interfaceMismatchOutsideDefaultBlock(
                   "Interface block member layout component qualifier must match:") ||
               interfaceMismatchOutsideDefaultBlock("Layout packing qualifier must match") ||
               interfaceMismatchOutsideDefaultBlock("Layout matrix qualifier must match") ||
               interfaceMismatchOutsideDefaultBlock(
                   "Interface block member layout matrix qualifier must match:");
    };

    // The same classification restricted to the front end's block merge.
    // A message the pair link reports for one stage ("Linking fragment
    // stage:") comes from merging the program's uniform and buffer
    // blocks, which must agree in every stage of the program; a message
    // naming two stages ("Linking vertex and fragment stages:") is the
    // stage-to-stage interface matcher, which only applies to adjacent
    // stages and says nothing when another stage sits between them.
    auto crossStageBlockMergeIsSpecMismatch =
        [&crossStageLinkLogIsSpecMismatch](const std::string& lg) -> bool {
        std::string singleStageMessages;
        std::size_t at = 0;
        while ((at = lg.find("ERROR:", at)) != std::string::npos) {
            const std::size_t next = lg.find("ERROR:", at + 6);
            const std::size_t end = (next == std::string::npos) ? lg.size() : next;
            const std::string_view segment(lg.data() + at, end - at);
            const std::size_t linking = segment.find("Linking ");
            const std::size_t colon = (linking == std::string::npos)
                ? std::string::npos : segment.find(':', linking);
            if (linking != std::string::npos && colon != std::string::npos &&
                segment.substr(linking, colon - linking).find(" and ") ==
                    std::string_view::npos) {
                singleStageMessages.append(segment.data(), segment.size());
            }
            at = end;
        }
        return !singleStageMessages.empty() &&
               crossStageLinkLogIsSpecMismatch(singleStageMessages);
    };

    // The vertex-to-geometry boundary is never pair-linked for its SPIR-V
    // (the geometry stage runs from its own module), so its interface was
    // never checked: a geometry input block or array that does not match
    // the vertex output linked anyway. Link the pair through the front end
    // for the verdict alone, on the same rewritten sources the pair link
    // uses, and fail the program only on a spec mismatch; a pair the
    // validation cannot parse (each stage did compile) gives no verdict.
    // A tessellated program feeds the geometry stage from evaluation, not
    // from the vertex stage, and is left to its own path; so is a legacy
    // geometry_shader4 program, whose link view transports the vertex
    // outputs through an interface of its own that the front end's
    // matcher does not model.
    if (vertexShader != nullptr && geometryShader != nullptr &&
        tessControlShader == nullptr && tessEvalShader == nullptr &&
        !hasGeometryShader4LinkView &&
        !vertexShader->isSpirvBinary && !geometryShader->isSpirvBinary) {
        auto validationSourceFor = [&](const GLShaderObject* stageObject,
                                       GLenum stage) -> std::string {
            CompatShaderRewriteResult rewrite =
                rewriteCompatShader(stageObject->source, stage);
            std::string source =
                rewrite.didRewrite ? rewrite.source : stageObject->source;
            source = rewriteShaderDrawParametersForSpirv(source, stage);
            source = rewriteUnsizedUniformArrayInitializersForSpirv(source);
            if (stage == GL_VERTEX_SHADER) {
                source = rewriteDuplicateVertexInputLocationsForSpirv(
                    std::move(source));
            }
            return source;
        };
        const std::string vertexValidationSource =
            validationSourceFor(vertexShader, GL_VERTEX_SHADER);
        const std::string geometryValidationSource =
            validationSourceFor(geometryShader, GL_GEOMETRY_SHADER);
        std::string validationLog;
        const bool pairLinks = translator.validateGLSLStagePair(
            vertexValidationSource, GL_VERTEX_SHADER,
            geometryValidationSource, GL_GEOMETRY_SHADER, 330, &validationLog,
            glslDeclaredSourceVersion(vertexShader->source),
            glslDeclaredSourceVersion(geometryShader->source));
        if (!pairLinks && validationLog.rfind("link: ", 0) == 0 &&
            crossStageLinkLogIsSpecMismatch(validationLog)) {
            APPGL_LOG(SHADER, @"[GL] linkProgram-fail program=%u reason=cross-stage-spec-mismatch log=%s",
                  program, validationLog.c_str());
            programObject->linkLog = validationLog;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", "", "", validationLog, "", false
            });
            return false;
        }
    }

    auto linkSameStageSourceObjects =
        [&](std::vector<GLShaderObject*>& stageObjects,
            GLenum stage,
            GLShaderObject* selected,
            const char* stageName) -> bool {
        if (selected == nullptr || stageObjects.empty()) {
            return true;
        }
        bool needsStageLink = stageObjects.size() > 1 || selected->spirv.empty();
        bool hasSpirvBinary = false;
        for (const GLShaderObject* shader : stageObjects) {
            if (shader != nullptr && shader->isSpirvBinary) {
                hasSpirvBinary = true;
                break;
            }
        }
        if (!needsStageLink || hasSpirvBinary) {
            return true;
        }
        std::vector<std::string> sources;
        sources.reserve(stageObjects.size());
        std::string linkedSource;
        int declaredSourceVersion = 0;
        for (const GLShaderObject* shader : stageObjects) {
            if (shader == nullptr) {
                continue;
            }
            const int declared = glslDeclaredSourceVersion(shader->source);
            declaredSourceVersion = declaredSourceVersion == 0
                ? declared : std::min(declaredSourceVersion, declared);
            CompatShaderRewriteResult rewrite =
                rewriteCompatShader(shader->source, stage);
            std::string source = rewrite.didRewrite ? rewrite.source : shader->source;
            source = rewriteShaderDrawParametersForSpirv(source, stage);
            source = rewriteUnsizedUniformArrayInitializersForSpirv(source);
            if (stage == GL_VERTEX_SHADER) {
                source = rewriteDuplicateVertexInputLocationsForSpirv(
                    std::move(source));
            }
            if (!linkedSource.empty()) {
                linkedSource += "\n";
            }
            linkedSource += source;
            sources.push_back(std::move(source));
        }
        std::string linkedLog;
        std::vector<std::uint32_t> linkedSpirv =
            translator.compileGLSLStageProgram(sources, stage, 330, &linkedLog,
                                               declaredSourceVersion);
        if (linkedSpirv.empty()) {
            programObject->linkLog = std::string(stageName) +
                " same-stage link failed";
            if (!linkedLog.empty()) {
                programObject->linkLog += ": " + linkedLog;
            }
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag + "-" + stageName + "-stage-link",
                stageName,
                quickHash(linkedSource),
                linkVertexHash,
                linkFragmentHash,
                programObject->linkLog,
                "",
                false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
        selected->spirv = std::move(linkedSpirv);
        selected->compiled = true;
        selected->compileLog.clear();
        Runtime::shared().recordShaderTranslation({
            programTag + "-" + stageName + "-stage-link",
            stageName,
            quickHash(linkedSource),
            linkVertexHash,
            linkFragmentHash,
            "",
            "",
            true
        });
        return true;
    };

    if (!linkSameStageSourceObjects(vertexShaderObjects, GL_VERTEX_SHADER,
                                    vertexShader, "vertex") ||
        !linkSameStageSourceObjects(tessControlShaderObjects,
                                    GL_TESS_CONTROL_SHADER,
                                    tessControlShader, "tess-control") ||
        !linkSameStageSourceObjects(tessEvalShaderObjects,
                                    GL_TESS_EVALUATION_SHADER,
                                    tessEvalShader, "tess-eval") ||
        !linkSameStageSourceObjects(geometryShaderObjects, GL_GEOMETRY_SHADER,
                                    geometryShader, "geometry") ||
        !linkSameStageSourceObjects(fragmentShaderObjects, GL_FRAGMENT_SHADER,
                                    fragmentShader, "fragment") ||
        !linkSameStageSourceObjects(taskShaderObjects, GL_TASK_SHADER_EXT,
                                    taskStageShader, "task") ||
        !linkSameStageSourceObjects(meshShaderObjects, GL_MESH_SHADER_EXT,
                                    meshStageShader, "mesh")) {
        return false;
    }

    // The default-block space (GL 4.6 section 7.6) of the stages that the
    // count after the uniform locations left to their linked module: each is
    // counted on the module the program runs, final here. The compute stage
    // is counted where its own link produces its module.
    {
        const std::pair<GLenum, const GLShaderObject*> linkedStages[] = {
            { GL_VERTEX_SHADER, vertexShader },
            { GL_TESS_CONTROL_SHADER, tessControlShader },
            { GL_TESS_EVALUATION_SHADER, tessEvalShader },
            { GL_GEOMETRY_SHADER, geometryShader },
            { GL_FRAGMENT_SHADER, fragmentShader },
            { GL_TASK_SHADER_EXT, taskStageShader },
            { GL_MESH_SHADER_EXT, meshStageShader },
        };
        for (const auto& [stage, shader] : linkedStages) {
            if (shader == nullptr || shader->isSpirvBinary ||
                stagesCountedOnLinkedModule.count(stage) == 0) {
                continue;
            }
            std::string overLimit = defaultBlockOverLimitLog(
                stage, shader->spirv.data(), shader->spirv.size(), "linked");
            if (!overLimit.empty()) {
                programObject->linkLog = std::move(overLimit);
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", programObject->linkLog, "", false
                });
                restorePriorExecutableForFailedRelink();
                return false;
            }
        }
    }

    // GL 4.6 section 7.3 lists among the reasons a link fails "More active
    // uniform or active sampler variables are used in program than allowed",
    // and section 7.11 (GL 2.1 section 2.15.3) fails the link when "the count
    // of active samplers exceeds the allowable limits (these limits can be
    // different for different types of shaders)". The limits are each stage's
    // MAX_*_TEXTURE_IMAGE_UNITS and, for all stages together,
    // MAX_COMBINED_TEXTURE_IMAGE_UNITS (section 11.1.3.5). Every stage's
    // module is final here (the same-stage links above); a stage given as a
    // SPIR-V binary is not counted, and the compute stage is checked where
    // its own link produces its module.
    {
        struct StageSamplerLimit {
            const GLShaderObject* shader;
            const char* name;
            GLenum limit;
        };
        const StageSamplerLimit stageSamplerLimits[] = {
            { vertexShader, "vertex", GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS },
            { tessControlShader, "tessellation control", GL_MAX_TESS_CONTROL_TEXTURE_IMAGE_UNITS },
            { tessEvalShader, "tessellation evaluation", GL_MAX_TESS_EVALUATION_TEXTURE_IMAGE_UNITS },
            { geometryShader, "geometry", GL_MAX_GEOMETRY_TEXTURE_IMAGE_UNITS },
            { fragmentShader, "fragment", GL_MAX_TEXTURE_IMAGE_UNITS },
            { taskStageShader, "task", GL_MAX_TASK_TEXTURE_IMAGE_UNITS_EXT },
            { meshStageShader, "mesh", GL_MAX_MESH_TEXTURE_IMAGE_UNITS_EXT },
        };
        std::uint64_t combinedSamplers = 0;
        std::string samplerLimitLog;
        for (const StageSamplerLimit& stage : stageSamplerLimits) {
            if (stage.shader == nullptr || stage.shader->isSpirvBinary) continue;
            const std::uint64_t used = countActiveSamplerSlots(
                stage.shader->spirv.data(), stage.shader->spirv.size());
            combinedSamplers += used;
            GLint limit = 0;
            if (used == 0 || !samplerLimitLog.empty() || impl_->capabilities == nullptr ||
                !impl_->capabilities->queryInteger(stage.limit, &limit) || limit <= 0) {
                continue;
            }
            if (used > static_cast<std::uint64_t>(limit)) {
                samplerLimitLog = std::string("too many active samplers in the ") +
                    stage.name + " shader: " + std::to_string(used) +
                    " (the stage allows " + std::to_string(limit) + ")";
            }
        }
        GLint combinedLimit = 0;
        if (samplerLimitLog.empty() && combinedSamplers > 0 &&
            impl_->capabilities != nullptr &&
            impl_->capabilities->queryInteger(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,
                                              &combinedLimit) &&
            combinedLimit > 0 &&
            combinedSamplers > static_cast<std::uint64_t>(combinedLimit)) {
            samplerLimitLog = "too many active samplers in the program's stages together: " +
                std::to_string(combinedSamplers) + " (the program allows " +
                std::to_string(combinedLimit) + ")";
        }
        if (!samplerLimitLog.empty()) {
            programObject->linkLog = samplerLimitLog;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", linkVertexHash, linkFragmentHash,
                programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
    }

    // GL_NV_viewport_array2 (viewportArray2Use above). A shader that assigns
    // both gl_ViewportIndex and gl_ViewportMask[], or that redeclares gl_Layer
    // viewport_relative and writes neither, is an error the extension makes a
    // compile or link error. A program whose vertex shader writes the mask and
    // is its last vertex processing stage, with a fragment shader and not
    // separable, is drawn once for each viewport (vertexViewportBroadcast:
    // its vertex text takes the form vertexMslWithViewportBroadcast writes,
    // below). Every other use of the mask or of a viewport_relative gl_Layer
    // is not drawn and the program is refused here, with the reason in its
    // log, rather than linked to draw each primitive into a single viewport.
    bool vertexViewportBroadcast = false;
    bool vertexViewportBroadcastRelativeLayer = false;
    {
        const bool vertexIsLastStageOfDraw =
            vertexShader != nullptr && fragmentShader != nullptr &&
            tessControlShader == nullptr && tessEvalShader == nullptr &&
            geometryShader == nullptr && meshStageShader == nullptr &&
            taskStageShader == nullptr && !programObject->separable;
        const std::pair<const GLShaderObject*, const char*> broadcastStages[] = {
            { vertexShader, "vertex" },
            { tessControlShader, "tessellation control" },
            { tessEvalShader, "tessellation evaluation" },
            { geometryShader, "geometry" },
            { meshStageShader, "mesh" },
        };
        for (const auto& [shader, stageName] : broadcastStages) {
            if (shader == nullptr) continue;
            const ViewportArray2Use use =
                viewportArray2Use(shader->spirv.data(), shader->spirv.size());
            if (!use.viewportMask && !use.relativeLayer) continue;
            const char* reason = nullptr;
            std::string log;
            if (use.viewportMask && use.viewportIndex) {
                reason = "viewport-array2-index-and-mask";
                log = std::string("GL_NV_viewport_array2: the ") + stageName +
                    " shader assigns both gl_ViewportIndex and gl_ViewportMask[], "
                    "which a shader may not do, so the program is not linked";
            } else if (use.relativeLayer && !use.viewportMask && !use.viewportIndex) {
                reason = "viewport-array2-relative-layer-unselected";
                log = std::string("GL_NV_viewport_array2: the ") + stageName +
                    " shader redeclares gl_Layer viewport_relative and writes neither "
                    "gl_ViewportIndex nor gl_ViewportMask[], so the program is not linked";
            } else if (shader == vertexShader && vertexIsLastStageOfDraw &&
                       use.viewportMask) {
                vertexViewportBroadcast = true;
                vertexViewportBroadcastRelativeLayer = use.relativeLayer;
                continue;
            } else {
                reason = "viewport-array2-not-drawn";
                const bool lastVertexStage =
                    shader == vertexShader && vertexIsLastStageOfDraw;
                log = std::string("GL_NV_viewport_array2: the ") + stageName +
                    " shader uses " +
                    (use.viewportMask ? "gl_ViewportMask[]"
                                      : "a gl_Layer redeclared viewport_relative") +
                    (lastVertexStage
                         ? ", which this implementation draws only with "
                           "gl_ViewportMask[]"
                         : ", which this implementation draws only from the vertex "
                           "shader of a program whose other stage is a fragment "
                           "shader") +
                    ", so the program is not linked";
            }
            programObject->linkLog = log;
            programObject->linked = false;
            APPGL_LOG(SHADER, @"[GL] linkProgram-fail program=%u reason=%s stage=%s",
                  program, reason, stageName);
            Runtime::shared().recordShaderTranslation({
                programTag, "link", "", linkVertexHash, linkFragmentHash,
                programObject->linkLog, "", false
            });
            restorePriorExecutableForFailedRelink();
            return false;
        }
    }

    auto spirvNeedsArgumentBuffers = [](const std::uint32_t* spirvData,
                                        std::size_t spirvWords) -> bool {
        if (spirvData == nullptr || spirvWords == 0) return false;
        try {
            spirv_cross::Compiler compiler(spirvData, spirvWords);
            const auto resources = compiler.get_shader_resources();
            std::uint32_t directSlotSpan = 0;
            for (const auto& ssbo : resources.storage_buffers) {
                auto hasAtomicCounterName = [](const std::string& name) {
                    return name.find("AtomicCounter") != std::string::npos ||
                           name.find("atomicCounter") != std::string::npos;
                };
                if (hasAtomicCounterName(ssbo.name)) continue;
                try {
                    const auto& type = compiler.get_type(ssbo.base_type_id);
                    if (hasAtomicCounterName(compiler.get_name(type.self))) continue;
                } catch (...) {
                }
                std::uint32_t slotSpan = 1;
                try {
                    // One direct slot per element of every dimension, as
                    // the direct allocator reserves them: an array of
                    // arrays of blocks is one flattened array of buffers.
                    const auto& type = compiler.get_type(ssbo.type_id);
                    for (const auto dim : type.array) {
                        slotSpan *= dim > 0 ? static_cast<std::uint32_t>(dim) : 1u;
                    }
                } catch (...) {
                }
                directSlotSpan += slotSpan;
            }
            // Direct graphics SSBO slots occupy 28..30. Only force argument
            // buffers when the translated stage would outgrow that range.
            if (directSlotSpan > 3) {
                return true;
            }
            // Metal's direct function-parameter path accepts only eight
            // read_write texture arguments per stage. GL 4.6 exposes 16 image
            // uniforms, and the translator/runtime argbuf path already packs
            // storage images at [[id(128+)]]. Flip only active storage-image
            // stages whose array-expanded span would exceed Metal's direct
            // read_write cap, preserving the direct path for the smaller
            // shader_image_load_store cases.
            const auto activeVars = compiler.get_active_interface_variables();
            std::uint32_t activeStorageImageSpan = 0;
            for (const auto& image : resources.storage_images) {
                if (activeVars.find(image.id) == activeVars.end()) {
                    continue;
                }
                std::uint32_t slotSpan = 1;
                try {
                    const auto& type = compiler.get_type(image.type_id);
                    if (!type.array.empty() && type.array[0] > 0) {
                        slotSpan = type.array[0];
                    }
                } catch (...) {
                }
                activeStorageImageSpan += slotSpan;
            }
            return activeStorageImageSpan > 8;
        } catch (...) {
            return false;
        }
    };

    auto collectFlatFragmentInputs = [](const std::string& source) {
        std::vector<std::string> names;
        std::string cleaned;
        cleaned.reserve(source.size());
        bool lineComment = false;
        bool blockComment = false;
        for (std::size_t i = 0; i < source.size(); ++i) {
            const char c = source[i];
            const char next = (i + 1 < source.size()) ? source[i + 1] : '\0';
            if (lineComment) {
                if (c == '\n') {
                    lineComment = false;
                    cleaned.push_back(c);
                } else {
                    cleaned.push_back(' ');
                }
                continue;
            }
            if (blockComment) {
                if (c == '*' && next == '/') {
                    blockComment = false;
                    cleaned.append("  ");
                    ++i;
                } else {
                    cleaned.push_back(std::isspace(static_cast<unsigned char>(c)) ? c : ' ');
                }
                continue;
            }
            if (c == '/' && next == '/') {
                lineComment = true;
                cleaned.append("  ");
                ++i;
                continue;
            }
            if (c == '/' && next == '*') {
                blockComment = true;
                cleaned.append("  ");
                ++i;
                continue;
            }
            cleaned.push_back(c);
        }

        auto isIdentChar = [](unsigned char c) {
            return std::isalnum(c) || c == '_';
        };
        auto isNumberToken = [](const std::string& token) {
            return !token.empty() &&
                std::all_of(token.begin(), token.end(), [](unsigned char c) {
                    return std::isdigit(c);
                });
        };
        auto isNonNameToken = [](const std::string& token) {
            return token == "flat" || token == "in" || token == "out" ||
                   token == "smooth" || token == "noperspective" ||
                   token == "centroid" || token == "sample" ||
                   token == "invariant" || token == "patch" ||
                   token == "layout" || token == "location" ||
                   token == "index" || token == "highp" ||
                   token == "mediump" || token == "lowp" ||
                   token == "const" || token == "readonly" ||
                   token == "writeonly" || token == "coherent" ||
                   token == "volatile" || token == "restrict";
        };
        auto appendStatement = [&](std::string_view stmt) {
            std::vector<std::string> tokens;
            for (std::size_t p = 0; p < stmt.size();) {
                while (p < stmt.size() &&
                       !isIdentChar(static_cast<unsigned char>(stmt[p]))) {
                    ++p;
                }
                const std::size_t start = p;
                while (p < stmt.size() &&
                       isIdentChar(static_cast<unsigned char>(stmt[p]))) {
                    ++p;
                }
                if (p > start) {
                    tokens.emplace_back(stmt.substr(start, p - start));
                }
            }
            const bool hasFlat = std::find(tokens.begin(), tokens.end(), "flat") != tokens.end();
            const bool hasIn = std::find(tokens.begin(), tokens.end(), "in") != tokens.end();
            if (!hasFlat || !hasIn) {
                return;
            }
            for (auto it = tokens.rbegin(); it != tokens.rend(); ++it) {
                if (!isNumberToken(*it) && !isNonNameToken(*it)) {
                    names.push_back(*it);
                    return;
                }
            }
        };

        std::size_t stmtStart = 0;
        for (std::size_t pos = 0; pos <= cleaned.size(); ++pos) {
            if (pos == cleaned.size() || cleaned[pos] == ';') {
                appendStatement(std::string_view(cleaned).substr(stmtStart, pos - stmtStart));
                stmtStart = pos + 1;
            }
        }
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        return names;
    };

    auto rewriteFlatCentroidPullModelMSL =
        [](std::string& msl, const std::vector<std::string>& flatInputs) {
        if (flatInputs.empty() ||
            msl.find("interpolate_at_centroid()") == std::string::npos) {
            return;
        }
        for (const std::string& name : flatInputs) {
            const std::string from = "." + name + ".interpolate_at_centroid()";
            const std::string to = "." + name + ".interpolate_at_center()";
            std::size_t pos = 0;
            while ((pos = msl.find(from, pos)) != std::string::npos) {
                msl.replace(pos, from.size(), to);
                pos += to.size();
            }
        }
    };

    auto applyResolvedVertexInputSourceLocations =
        [&](ShaderReflection& reflection) {
        if (reflection.vertexInputs.empty() ||
            programObject->attributes.empty()) {
            return;
        }
        std::unordered_map<std::string, GLuint> locationsByName;
        for (const auto& attr : programObject->attributes) {
            if (!attr.name.empty() && attr.location >= 0) {
                locationsByName[attr.name] = static_cast<GLuint>(attr.location);
            }
        }
        if (locationsByName.empty()) {
            return;
        }
        // An array/matrix vertex input is reflected as one entry per element
        // and per column (`value1[0]`, `value1[1]`, ...), and the translator
        // has already spaced their `sourceLocation`/`location` correctly
        // (`spirvLocation + arrayIndex * columnCount + column`). GL attribute
        // names carry no subscript, so resolving `value1[N]` falls back to the
        // base name `value1` — and assigning `it->second` to every element
        // COLLAPSES the aggregate onto its base location. For fp64 that is not
        // cosmetic: `prepareFp64VertexSidecars` matches a GL attribute location
        // against `sourceLocation` to decide whether to lower GL_DOUBLE into
        // the df64 uint-pair transport, so a collapsed element 1 is never
        // found, never lowered, and fetches raw double bytes as a uint pair.
        // Preserve each entry's offset within its aggregate; the delta is 0
        // for scalars, so non-array inputs are unaffected.
        auto baseNameOf = [](const std::string& name) -> std::string {
            const std::size_t bracket = name.find('[');
            return bracket == std::string::npos ? name : name.substr(0, bracket);
        };
        std::unordered_map<std::string, GLuint> minSourceByBase;
        std::unordered_map<std::string, GLuint> minMetalByBase;
        for (const auto& input : reflection.vertexInputs) {
            const std::string base = baseNameOf(input.name);
            auto src = minSourceByBase.find(base);
            if (src == minSourceByBase.end() || input.sourceLocation < src->second) {
                minSourceByBase[base] = input.sourceLocation;
            }
            auto metal = minMetalByBase.find(base);
            if (metal == minMetalByBase.end() || input.location < metal->second) {
                minMetalByBase[base] = input.location;
            }
        }
        for (auto& input : reflection.vertexInputs) {
            bool resolvedViaBaseName = false;
            auto it = locationsByName.find(input.name);
            if (it == locationsByName.end()) {
                const std::size_t bracket = input.name.find('[');
                if (bracket != std::string::npos) {
                    it = locationsByName.find(input.name.substr(0, bracket));
                    resolvedViaBaseName = (it != locationsByName.end());
                }
            }
            if (it != locationsByName.end()) {
                GLuint sourceDelta = 0;
                GLuint metalDelta = 0;
                // The offset within the aggregate must be preserved however the
                // name resolved, not only via the base name. An ARRAY element is
                // reflected as `value1[0]`, `value1[1]`, so it misses the exact
                // lookup and falls back to the base name -- but a MATRIX's
                // columns all carry the plain name (the translator appends the
                // subscript only when arrayCount > 1), so `value1` matches
                // exactly, `resolvedViaBaseName` stays false, and every column
                // collapses onto the base location. That is the exact collapse
                // this function was written to prevent, reached by the other
                // door. The delta is 0 for a scalar -- it is the only entry
                // under its base name -- so unconditional computation leaves
                // non-aggregate inputs untouched.
                (void)resolvedViaBaseName;
                const std::string base = baseNameOf(input.name);
                const auto src = minSourceByBase.find(base);
                if (src != minSourceByBase.end() &&
                    input.sourceLocation >= src->second) {
                    sourceDelta = input.sourceLocation - src->second;
                }
                const auto metal = minMetalByBase.find(base);
                if (metal != minMetalByBase.end() &&
                    input.location >= metal->second) {
                    metalDelta = input.location - metal->second;
                }
                if (hasCompatSynthesizedVertexAttribLocations) {
                    input.location = it->second + metalDelta;
                }
                input.sourceLocation = it->second + sourceDelta;
            }
        }
    };

    // Translate one stage: spirvToMSL + reflect. Writes the result into the
    // provided output slots on success, records a diagnostic in both the
    // success and failure cases. Returns true iff MSL was produced.
    //
    // Phase 8X Group 4d follow-up⁵ — refactored to take SPIR-V data
    // directly (rather than reading `stage->spirv` from the shader object)
    // so the VS/FS path can pass the cross-stage-linked SPIR-V from
    // `compileGLSLProgram` instead of the per-stage cached blobs that
    // `compileShader` produced via independent `compileGLSL` invocations.
    // The other stages (compute, geometry, tess) still use the cached
    // per-stage SPIR-V — only VS+FS need cross-stage location coordination
    // for the Metal pipeline-state validator.
    // A stage that fails to translate is otherwise invisible through the GL
    // API: linkLog is already "ok" and programObject->linked already true long
    // before translation runs, so GL_LINK_STATUS stays TRUE and every draw
    // using the program is silently dropped -- the only symptom is the
    // framebuffer keeping its clear colour. Collect the reasons the translator
    // already computes so the link can report them.
    std::vector<std::string> stageTranslationFailures;
    auto noteTranslationFailure = [&](const char* failedStage, std::string why) {
        stageTranslationFailures.push_back(std::string(failedStage) + ": " + std::move(why));
    };
    // ARB_gl_spirv: per-stage side tables produced by the intake repack —
    // member index (in _DefaultUniforms order) → location/initializer.
    std::unordered_map<std::string, std::vector<SpirvRepackedUniform>>
        spirvRepackedByStage;
    // ... and the sampler members the intake hoisted out of struct uniforms
    // under arrays, by the hoisted array's name (every stage that declares
    // the struct hoists it alike).
    std::unordered_map<std::string, SpirvHoistedOpaqueLeaf>
        spirvHoistedOpaqueLeaves;
    auto translateStage = [&](const char* stageName,
                              const std::uint32_t* spirvData,
                              std::size_t spirvWords,
                              const std::string& sourceText,
                              std::string& mslOut,
                              ShaderReflection& reflectionOut,
                              const appgl::TranslatorOptions& optionsIn = {}) -> bool {
        if (spirvData == nullptr || spirvWords == 0) {
            // This exit reported nothing anywhere -- not even to the
            // translation recorder the other five exits use.
            noteTranslationFailure(stageName, "no SPIR-V for stage");
            return false;
        }
        // ARB_gl_spirv: normalize user SPIR-V so every downstream consumer
        // sees the glslang shape (_DefaultUniforms Block). Runs on every
        // (re)entry — a module with nothing to repack returns unchanged —
        // so the TF-relink stash path sees the same normalization.
        std::vector<std::uint32_t> repackedSpirv;
        if (linkedFromSpirvBinary) {
            repackedSpirv.assign(spirvData, spirvData + spirvWords);
            // A struct uniform holding a sampler or image becomes one
            // uniform per member first; its plain members then repack.
            std::vector<SpirvHoistedOpaqueLeaf> hoistedOpaqueLeaves;
            const bool splitOpaqueStructs =
                splitSpirvOpaqueStructUniforms(repackedSpirv, &hoistedOpaqueLeaves);
            for (auto& hoisted : hoistedOpaqueLeaves) {
                const std::string key = hoisted.variableName;
                spirvHoistedOpaqueLeaves[key] = std::move(hoisted);
            }
            // A draw parameter the module reads through a built-in input
            // becomes a uniform first; it then repacks with the others.
            const bool loweredDrawParameters =
                lowerSpirvDrawParameterBuiltIns(repackedSpirv);
            std::string repackDiag;
            std::vector<SpirvRepackedUniform> repacked;
            if (repackSpirvPlainUniformsIntoDefaultBlock(
                    repackedSpirv, repacked, &repackDiag)) {
                spirvData = repackedSpirv.data();
                spirvWords = repackedSpirv.size();
                spirvRepackedByStage[stageName] = std::move(repacked);
            } else if (!repackDiag.empty()) {
                noteTranslationFailure(stageName, repackDiag);
                return false;
            } else if (splitOpaqueStructs || loweredDrawParameters) {
                spirvData = repackedSpirv.data();
                spirvWords = repackedSpirv.size();
            }
        }
        const std::string stageTag = programTag + "-" + stageName;
        const std::string hash = quickHash(sourceText);

        // Sprint 17 Day 3+ BONUS-1 [clip_control]: snapshot the
        // current `glClipControl` depth mode into the per-link
        // translator options so SPIRV-Cross's `vertex.fixup_clipspace`
        // tracks GL state at link time. Caller-provided overrides
        // (e.g. tess opts, mesh-GS opts) preserved by copy-then-amend.
        appgl::TranslatorOptions options = optionsIn;
        options.fp64EmulationAvailable = fp64EmulationAvailable;
        options.clipDepthMode = impl_->state->clipDepthMode();
        // Widening fp64 stage varyings to carry both limbs is only safe when
        // the vertex output lands directly on the fragment input. A
        // tessellation or geometry stage in between reads that output through
        // a rewrite that still uses float transport, so widening one side
        // leaves the two ends of the boundary disagreeing and the draw emits
        // garbage. Measured: KHR-GL46.gpu_shader_fp64.fp64.varyings (a
        // VS->TCS->TES->GS->FS pipeline) went green->red on 2026-08-31.
        // Only a self-contained VS+FS program knows, at link time, that its
        // vertex output lands on its own fragment input. A SEPARABLE program
        // does not: glCreateShaderProgramv(GL_FRAGMENT_SHADER, ...) links a
        // program whose linkedStageBits holds GL_FRAGMENT_SHADER_BIT alone, so
        // testing only for tess/geom bits would widen it, and glUseProgramStages
        // can then put it behind a tessellation or geometry program whose own
        // output was translated with this flag false. The tess synth path pairs
        // exactly those two: it takes fsProg->fragmentMSL as linked, while
        // translating the TES from a fresh TranslatorOptions. Widened FS input
        // against float TES output is the same mismatched boundary that
        // KHR-GL46.gpu_shader_fp64.fp64.varyings caught, and it is silent.
        //
        // Transform feedback is excluded for a second reason: widening changes
        // a captured varying's width (float->uint2, float2->uint4), which the
        // TF writer's stride and the GetTransformFeedbackVarying reflection
        // would have to agree about. They have not been taught to.
        const GLbitfield linkedStages = programObject->linkedStageBits;
        const bool selfContainedVsFs =
            (linkedStages & GL_VERTEX_SHADER_BIT) != 0 &&
            (linkedStages & GL_FRAGMENT_SHADER_BIT) != 0 &&
            (linkedStages & (GL_TESS_CONTROL_SHADER_BIT |
                             GL_TESS_EVALUATION_SHADER_BIT |
                             GL_GEOMETRY_SHADER_BIT)) == 0;
        options.fp64VaryingsReachFragmentDirectly =
            selfContainedVsFs &&
            programObject->transformFeedbackVaryingNames.empty();
        if (std::strcmp(stageName, "vertex") == 0) {
            // OVR_multiview: a draw into a multiview framebuffer goes to
            // every view, whether or not a shader reads gl_ViewID_OVR. The
            // vertex function places each view in its layer, so a program
            // that declares more than one view asks for that form even when
            // its vertex shader never reads the view index. A program with a
            // tessellation or geometry stage is left as it is: the extension
            // makes drawing it into a multiview framebuffer an error.
            options.vertexBroadcastsToViews =
                programObject->ovrMultiviewNumViews > 1 &&
                (linkedStages & (GL_TESS_CONTROL_SHADER_BIT |
                                 GL_TESS_EVALUATION_SHADER_BIT |
                                 GL_GEOMETRY_SHADER_BIT)) == 0;
            // The vertex function of a program whose vertex stage is its
            // last vertex-processing stage takes the sign of y each draw
            // binds (GL 4.6 core section 13.8: y_d = f y_c / w_c): a draw
            // into a framebuffer object stores window row y in row y of
            // the image, a draw into the default framebuffer stores its
            // rows top-first, whatever the framebuffer bound at the link.
            // The sign changes the position's y alone, after the stage
            // wrote its clip distances. A program that captures its
            // vertices by transform feedback is left as it is.
            if ((linkedStages & (GL_TESS_CONTROL_SHADER_BIT |
                                 GL_TESS_EVALUATION_SHADER_BIT |
                                 GL_GEOMETRY_SHADER_BIT)) == 0 &&
                programObject->transformFeedbackVaryingNames.empty()) {
                options.enableClipControlYSignFixup = true;
                options.clipControlYSignFixupWithClipDistances = true;
            }
        }
        if (std::strcmp(stageName, "fragment") == 0) {
            options.fragmentCoordOriginUpperLeft =
                sourceDeclaresFragCoordOriginUpperLeft(sourceText);
        }

        // Phase 8X Group 4d follow-up²³ — sub-step marker + C++ exception
        // guard around spirvToMSL. SPIRV-Cross can throw `spirv_cross_error`
        // on ill-formed SPIR-V or unsupported decoration patterns; if that
        // escapes into this Objective-C++ frame unhandled, std::terminate
        // fires and the process SIGABRTs. Catch here so a throw becomes a
        // clean translation failure (MSL empty + diagnostic record) instead
        // of the fw²² Sky-program-28 crash signature.
        APPGL_LOG(SHADER, @"[GL] linkProgram-step=spirv-to-msl program=%u stage=%s", program, stageName);
        fflush(stderr);
        std::string mslLog;
        std::string msl;
        try {
            msl = translator.spirvToMSL(
                spirvData, spirvWords, bindings, &mslLog, options);
        } catch (const std::exception& e) {
            APPGL_LOG(SHADER, @"[GL] linkProgram-step=spirv-to-msl program=%u stage=%s THREW: %s",
                  program, stageName, e.what());
            fflush(stderr);
            Runtime::shared().recordShaderTranslation({
                stageTag, stageName, hash, linkVertexHash, linkFragmentHash,
                std::string("spirvToMSL threw std::exception: ") + e.what(),
                "", false
            });
            noteTranslationFailure(stageName, std::string("spirvToMSL threw: ") + e.what());
            return false;
        } catch (...) {
            APPGL_LOG(SHADER, @"[GL] linkProgram-step=spirv-to-msl program=%u stage=%s THREW unknown exception",
                  program, stageName);
            fflush(stderr);
            Runtime::shared().recordShaderTranslation({
                stageTag, stageName, hash, linkVertexHash, linkFragmentHash,
                "spirvToMSL threw unknown exception", "", false
            });
            noteTranslationFailure(stageName, "spirvToMSL threw unknown exception");
            return false;
        }
        if (msl.empty()) {
            Runtime::shared().recordShaderTranslation({
                stageTag, stageName, hash, linkVertexHash, linkFragmentHash,
                mslLog.empty() ? "spirvToMSL returned empty MSL" : mslLog,
                "", false
            });
            noteTranslationFailure(stageName, mslLog.empty() ? std::string("spirvToMSL returned empty MSL") : mslLog);
            return false;
        }
        if (std::strcmp(stageName, "fragment") == 0) {
            rewriteFlatCentroidPullModelMSL(
                msl, collectFlatFragmentInputs(sourceText));
        }

        // Phase 8X Group 4d follow-up²³ — sub-step marker + exception guard
        // around reflect. SPIRV-Cross reflection re-walks the SPIR-V and is
        // the other plausible throw site in the translator's critical path.
        APPGL_LOG(SHADER, @"[GL] linkProgram-step=reflect program=%u stage=%s", program, stageName);
        fflush(stderr);
        try {
            reflectionOut = translator.reflect(
                spirvData, spirvWords, bindings, nullptr, options);
            if (std::strcmp(stageName, "vertex") == 0) {
                applyResolvedVertexInputSourceLocations(reflectionOut);
                if (hasCompatSynthesizedVertexAttribLocations) {
                    const std::size_t structPos = msl.find("struct main0_in");
                    if (structPos != std::string::npos) {
                        const std::size_t bodyStart = msl.find('{', structPos);
                        std::size_t bodyEnd = msl.find("};", bodyStart);
                        if (bodyStart != std::string::npos &&
                            bodyEnd != std::string::npos) {
                            auto isIdentChar = [](char c) {
                                return c == '_' ||
                                    (c >= '0' && c <= '9') ||
                                    (c >= 'A' && c <= 'Z') ||
                                    (c >= 'a' && c <= 'z');
                            };
                            for (const auto& input :
                                 reflectionOut.vertexInputs) {
                                if (input.name.empty()) {
                                    continue;
                                }
                                std::size_t pos = bodyStart;
                                while ((pos = msl.find(input.name, pos)) !=
                                       std::string::npos && pos < bodyEnd) {
                                    const std::size_t end =
                                        pos + input.name.size();
                                    const bool leftOk = pos == 0 ||
                                        !isIdentChar(msl[pos - 1]);
                                    const bool rightOk = end >= msl.size() ||
                                        !isIdentChar(msl[end]);
                                    if (!leftOk || !rightOk) {
                                        pos = end;
                                        continue;
                                    }
                                    const std::size_t semi =
                                        msl.find(';', end);
                                    if (semi == std::string::npos ||
                                        semi >= bodyEnd) {
                                        break;
                                    }
                                    const std::string attr =
                                        "[[attribute(" +
                                        std::to_string(input.location) +
                                        ")]]";
                                    const std::size_t existing =
                                        msl.find("[[attribute(", end);
                                    if (existing == std::string::npos ||
                                        existing > semi) {
                                        const std::string inserted =
                                            " " + attr;
                                        msl.insert(semi, inserted);
                                        bodyEnd += inserted.size();
                                    } else {
                                        const std::size_t existingEnd =
                                            msl.find(")]]", existing);
                                        if (existingEnd != std::string::npos &&
                                            existingEnd < semi) {
                                            const std::size_t replaceEnd =
                                                existingEnd + 3u;
                                            const std::size_t oldSize =
                                                replaceEnd - existing;
                                            msl.replace(
                                                existing, oldSize, attr);
                                            if (attr.size() > oldSize) {
                                                bodyEnd +=
                                                    attr.size() - oldSize;
                                            } else {
                                                bodyEnd -=
                                                    oldSize - attr.size();
                                            }
                                        }
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
                // F74: fit main0_in into Metal's 31 attribute slots (remap
                // out-of-range attribute numbers; pull inputs past 31). A
                // refusal keeps today's MSL and route.
                if (!options.forceVertexForTessellation) {
                    std::string budgetDiagnostic;
                    if (appgl::finalizeVertexAttributeBudget(
                            msl, reflectionOut, &budgetDiagnostic)) {
                        APPGL_LOG(SHADER, @"[GL] vertex-attribute-budget program=%u applied pulls=%u",
                                  program, static_cast<unsigned>(reflectionOut.vertexPullCount));
                    } else if (!budgetDiagnostic.empty()) {
                        std::fprintf(stderr,
                            "[APPGL] vertex-attribute-budget program=%u refused: %s\n",
                            program, budgetDiagnostic.c_str());
                    }
                }
            }
        } catch (const std::exception& e) {
            APPGL_LOG(SHADER, @"[GL] linkProgram-step=reflect program=%u stage=%s THREW: %s",
                  program, stageName, e.what());
            fflush(stderr);
            Runtime::shared().recordShaderTranslation({
                stageTag, stageName, hash, linkVertexHash, linkFragmentHash,
                std::string("reflect threw std::exception: ") + e.what(),
                "", false
            });
            noteTranslationFailure(stageName, std::string("reflect threw: ") + e.what());
            return false;
        } catch (...) {
            APPGL_LOG(SHADER, @"[GL] linkProgram-step=reflect program=%u stage=%s THREW unknown exception",
                  program, stageName);
            fflush(stderr);
            Runtime::shared().recordShaderTranslation({
                stageTag, stageName, hash, linkVertexHash, linkFragmentHash,
                "reflect threw unknown exception", "", false
            });
            noteTranslationFailure(stageName, "reflect threw unknown exception");
            return false;
        }
        mslOut = std::move(msl);
        // Phase 8X Group 4d follow-up⁵ — §6b: when the stage *succeeds*
        // we keep the 200-byte preview because the full MSL is large and
        // the translator records are only useful to humans on failure.
        // The matching failure-case mslPreview enlargement happens in the
        // pipeline-build branch (MetalFrameGraph.mm), where the rejected
        // MSL is what BAR actually wants to see — by which point the
        // pipeline-state NSError has already named the failing stage.
        Runtime::shared().recordShaderTranslation({
            stageTag, stageName, hash, linkVertexHash, linkFragmentHash,
            "ok", mslOut.substr(0, 200), true
        });
        return true;
    };

    // Helper: invoke translateStage against a per-stage cached SPIR-V blob
    // on a GLShaderObject. Used by every case below other than VS+FS, where
    // the VS+FS cross-stage-linked path takes over.
    auto applyShaderSpirvOptions = [&](appgl::TranslatorOptions& options,
                                       const GLShaderObject* stage) {
        if (stage == nullptr || !stage->isSpirvBinary) {
            return;
        }
        options.spirvEntryPointName = stage->spirvEntryPoint;
        options.specializationConstants = stage->spirvSpecializationConstants;
        // The module's OriginUpperLeft / OriginLowerLeft execution mode is
        // the gl_FragCoord origin authority for a binary stage; the GLSL
        // source scan that fills fragmentCoordOriginUpperLeft has no
        // source to read.
        options.fragmentCoordOriginFromModule = true;
        // Its blocks are laid out by its own strides.
        options.explicitLayoutBlockDataSize = true;
    };

    auto spirvEntryPointNameFor = [](const GLShaderObject* stage)
        -> const std::string* {
        if (stage == nullptr || !stage->isSpirvBinary ||
            stage->spirvEntryPoint.empty()) {
            return nullptr;
        }
        return &stage->spirvEntryPoint;
    };

    auto spirvSpecializationConstantsFor = [](const GLShaderObject* stage)
        -> const std::unordered_map<std::uint32_t, std::uint32_t>* {
        if (stage == nullptr || !stage->isSpirvBinary ||
            stage->spirvSpecializationConstants.empty()) {
            return nullptr;
        }
        return &stage->spirvSpecializationConstants;
    };

    auto stashVertexSpirv = [&](const GLShaderObject* stage) {
        if (stage == nullptr || stage->spirv.empty()) {
            return;
        }
        programObject->vertexSpirv = stage->spirv;
        if (stage->isSpirvBinary) {
            programObject->vertexSpirvEntryPoint = stage->spirvEntryPoint;
            programObject->vertexSpirvSpecializationConstants =
                stage->spirvSpecializationConstants;
        } else {
            programObject->vertexSpirvEntryPoint.clear();
            programObject->vertexSpirvSpecializationConstants.clear();
        }
    };

    auto translateCachedStage = [&](const char* stageName,
                                    GLShaderObject* stage,
                                    std::string& mslOut,
                                    ShaderReflection& reflectionOut,
                                    const appgl::TranslatorOptions& options = {}) -> bool {
        if (stage == nullptr) {
            return false;
        }
        appgl::TranslatorOptions stageOptions = options;
        applyShaderSpirvOptions(stageOptions, stage);
        return translateStage(stageName,
                              stage->spirv.data(), stage->spirv.size(),
                              stage->source, mslOut, reflectionOut, stageOptions);
    };

    // Phase 8X Group 4d follow-up⁵ — VS+FS cross-stage-linked SPIR-V path.
    // Produces both stage SPIR-V blobs from a single glslang::TProgram
    // link + mapIO pass so cross-stage varying locations get coordinated.
    // Returns the linked SPIR-V on success, or empty blobs on failure (in
    // which case the caller falls back to the per-stage cached SPIR-V on
    // the GLShaderObject — same path as pre-followup⁵).
    //
    // The source we pass in is the rewritten compat form, matching exactly
    // what `compileShader` already compiled per-stage: `compileShader`
    // runs `rewriteCompatShader` on `object->source` and feeds the result
    // to `compileGLSL`, but doesn't cache the rewritten string anywhere
    // — so we re-run the rewriter here. `rewriteCompatShader` is a cheap
    // string scan and is idempotent, so re-running it at link time is
    // free.
    auto compileLinkedVsFs = [&](GLShaderObject* vsStage,
                                  GLShaderObject* fsStage) -> LinkedProgramSpirv {
        if (vsStage == nullptr || fsStage == nullptr) {
            return {};
        }
        CompatShaderRewriteResult vsRewrite =
            rewriteCompatShader(vsStage->source, GL_VERTEX_SHADER);
        CompatShaderRewriteResult fsRewrite =
            rewriteCompatShader(fsStage->source, GL_FRAGMENT_SHADER);
        std::string vsLinkSource =
            vsRewrite.didRewrite ? vsRewrite.source : vsStage->source;
        std::string fsLinkSource =
            fsRewrite.didRewrite ? fsRewrite.source : fsStage->source;
        ensureCompatColorProducerOutputs(
            vsLinkSource,
            fsRewrite.legacy.usesFragmentColor,
            fsRewrite.legacy.usesFragmentSecondaryColor,
            fsRewrite.legacy.fragmentColorInterpolationQualifier,
            fsRewrite.legacy.fragmentSecondaryColorInterpolationQualifier);
        std::string vsDrawIDLinkSource =
            rewriteShaderDrawParametersForSpirv(vsLinkSource, GL_VERTEX_SHADER);
        std::string fsDrawIDLinkSource =
            rewriteShaderDrawParametersForSpirv(fsLinkSource, GL_FRAGMENT_SHADER);
        vsDrawIDLinkSource =
            rewriteUnsizedUniformArrayInitializersForSpirv(vsDrawIDLinkSource);
        fsDrawIDLinkSource =
            rewriteUnsizedUniformArrayInitializersForSpirv(fsDrawIDLinkSource);
        std::string vsProgramLinkSource = vsDrawIDLinkSource;
        std::string fsProgramLinkSource = fsDrawIDLinkSource;
        const std::size_t explicitAttribLocationCount =
            countExplicitResolvedVertexAttribLocations();
        const bool hasTransformFeedbackVaryings =
            !programObject->transformFeedbackVaryingNames.empty();
        const bool vsDeclaresXfbLayout =
            sourceDeclaresTransformFeedbackLayout(vsProgramLinkSource);
        const bool fsDeclaresXfbLayout =
            sourceDeclaresTransformFeedbackLayout(fsProgramLinkSource);
        const bool mayInjectResolvedVertexAttribLocations =
            (explicitAttribLocationCount > 0 ||
             hasCompatSynthesizedVertexAttribLocations) &&
            !hasTransformFeedbackVaryings &&
            !vsDeclaresXfbLayout &&
            !fsDeclaresXfbLayout &&
            geometryShader == nullptr &&
            tessControlShader == nullptr &&
            tessEvalShader == nullptr;
        VertexAttribInjectionTrace attribInjectionTrace;
        if (mayInjectResolvedVertexAttribLocations) {
            vsProgramLinkSource =
                injectResolvedVertexAttribLocationsForSpirv(
                    std::move(vsProgramLinkSource),
                    programObject->attributes,
                    true,
                    &attribInjectionTrace);
        }
        vsProgramLinkSource =
            rewriteDuplicateVertexInputLocationsForSpirv(
                std::move(vsProgramLinkSource));
        if (traceAttribInjection) {
            std::fprintf(stderr,
                "[APPGL_ATTRIB] program=%u link-gate mayInject=%d "
                "explicit=%zu attrs=%zu tfVaryings=%zu vsXfb=%d fsXfb=%d "
                "gs=%d tcs=%d tes=%d vsHash=%s fsHash=%s\n",
                static_cast<unsigned>(program),
                mayInjectResolvedVertexAttribLocations ? 1 : 0,
                explicitAttribLocationCount,
                programObject->attributes.size(),
                programObject->transformFeedbackVaryingNames.size(),
                vsDeclaresXfbLayout ? 1 : 0,
                fsDeclaresXfbLayout ? 1 : 0,
                geometryShader != nullptr ? 1 : 0,
                tessControlShader != nullptr ? 1 : 0,
                tessEvalShader != nullptr ? 1 : 0,
                linkVertexHash.c_str(),
                linkFragmentHash.c_str());
            std::fprintf(stderr,
                "[APPGL_ATTRIB] program=%u inject-result resolved=%zu "
                "explicit=%zu map=%zu matched=%zu injected=%zu "
                "attribute-keywords=%zu\n",
                static_cast<unsigned>(program),
                attribInjectionTrace.resolvedCount,
                attribInjectionTrace.explicitCount,
                attribInjectionTrace.locationMapCount,
                attribInjectionTrace.matchedDeclarationCount,
                attribInjectionTrace.injectedCount,
                attribInjectionTrace.keywordRewriteCount);
            for (const auto& name : attribInjectionTrace.matchedNames) {
                std::fprintf(stderr,
                    "[APPGL_ATTRIB]   matched-decl name=%s\n",
                    name.c_str());
            }
            for (const auto& name : attribInjectionTrace.injectedNames) {
                std::fprintf(stderr,
                    "[APPGL_ATTRIB]   injected name=%s\n",
                    name.c_str());
            }
            std::fflush(stderr);
        }
        // Phase 8X Group 4d follow-up²³ — sub-step marker before the
        // glslang cross-stage link. First candidate on the abort-site ladder
        // is glslang's TProgram::link re-entry, since that's the first heavy
        // operation inside this lambda.
        APPGL_LOG(SHADER, @"[GL] linkProgram-step=compile-glsl-program program=%u", program);
        fflush(stderr);
        std::string linkErrorLog;
        LinkedProgramSpirv linked = translator.compileGLSLProgram(
            vsProgramLinkSource, fsProgramLinkSource, 330, &linkErrorLog,
            glslDeclaredSourceVersion(vsStage->source),
            glslDeclaredSourceVersion(fsStage->source));
        APPGL_LOG(SHADER, @"[GL] compileGLSLProgram: program=%u success=%d log=%s",
              program, linked.linkSucceeded ? 1 : 0,
              linkErrorLog.c_str());
        if (traceAttribInjection) {
            std::fprintf(stderr,
                "[APPGL_ATTRIB] program=%u linked-spirv success=%d log=%s\n",
                static_cast<unsigned>(program),
                linked.linkSucceeded ? 1 : 0,
                linkErrorLog.empty() ? "(empty)" : linkErrorLog.c_str());
            std::fflush(stderr);
        }
        fflush(stderr);
        if (!linked.linkSucceeded) {
            // Record the cross-stage link failure so BAR can see why the
            // VS+FS path is degrading back to per-stage SPIR-V. The fall
            // back is intentional: the per-stage cached SPIR-V may still
            // produce usable MSL (and at worst surfaces the same Metal
            // varying-mismatch the pre-followup⁵ build was already
            // showing), so degrading is strictly no-worse than the prior
            // behaviour.
            //
            // No positive `link-spirv` record on success — the per-stage
            // vertex/fragment records that follow this lambda already
            // carry success=true, and the post-link
            // `[GL] linkProgram: ... translationOk=1` NSLog line covers
            // the "did the linked path run" question. Adding a success
            // record here would also break the
            // `phase-a.shader-program-lifecycle` scene's exact-count
            // assertion (it expects per-link pushes == 2, vertex +
            // fragment).
            Runtime::shared().recordShaderTranslation({
                programTag + "-link-spirv", "link",
                linkVertexHash, linkVertexHash, linkFragmentHash,
                linkErrorLog.empty()
                    ? "compileGLSLProgram failed (no log)"
                    : linkErrorLog,
                "", false
            });
        }
        return linked;
    };

    // GL_EXT_mesh_shader (ProgramKind::MeshPipeline): translate and compile
    // the stages of a program linked from a mesh shader, an optional task
    // shader and an optional fragment shader, or of a separable program
    // linked from a task shader alone (its object function only; a program
    // pipeline draws it with another program's mesh stage).
    //  - The mesh shader is first linked with the fragment shader through the
    //    front end, so that outputs and inputs without a location qualifier
    //    take matching locations (GL 4.6, section 7.4.1). A mismatch the
    //    front end reports as one the specification makes a link error fails
    //    the link; any other failure of that link leaves each stage its own
    //    module, as for vertex and fragment shaders.
    //  - The object (task) and mesh functions take the compute stage's buffer
    //    slots (makeMeshStageBindingMap); the fragment function the graphics
    //    ones, as in every other program.
    //  - The extension's limits on the invocations of a local work group and
    //    on the payload and shared memory of a work group are checked with
    //    the sizes the Metal layout gives the variables.
    //  - A mesh function that reads the work group count takes 16 bytes of
    //    the payload's storage on this GPU family, and Metal builds such a
    //    pipeline without a word and then reads the payload wrong. A program
    //    whose payload does not leave those 16 bytes free under Metal's
    //    payload limit of 16,384 bytes is refused here instead.
    //  - The three Metal functions are compiled now: a function Metal refuses
    //    fails the link with the compiler's message. The render pipeline is
    //    made at the first draw, when the framebuffer's formats are known.
    auto linkMeshPipelineStages = [&]() -> bool {
        auto& mesh = programObject->meshPipeline;
        auto refuse = [&](const std::string& reason) -> bool {
            releaseMeshPipelineMetalObjects(mesh);
            mesh = GLProgramObject::MeshPipelineExecutable{};
            programObject->fragmentMSL.clear();
            programObject->fragmentReflection = ShaderReflection{};
            programObject->linkLog = reason;
            programObject->linked = false;
            Runtime::shared().recordShaderTranslation({
                programTag + "-mesh-pipeline", "mesh",
                quickHash(meshStageShader != nullptr ? meshStageShader->source
                                                     : std::string()),
                linkVertexHash, linkFragmentHash, reason, "", false
            });
            return false;
        };
        if (meshStageShader == nullptr && !programObject->separable) {
            return refuse("a program with a task shader needs a mesh shader");
        }
        if (impl_->frameGraph == nullptr) {
            return refuse("no Metal device to compile the program's mesh pipeline functions");
        }

        // The modules: the mesh and fragment pair, or each stage's own.
        const bool hasMeshStage = meshStageShader != nullptr;
        const std::uint32_t* meshSpirvData =
            hasMeshStage ? meshStageShader->spirv.data() : nullptr;
        std::size_t meshSpirvWords = hasMeshStage ? meshStageShader->spirv.size() : 0;
        const std::uint32_t* fragmentSpirvData =
            fragmentShader != nullptr ? fragmentShader->spirv.data() : nullptr;
        std::size_t fragmentSpirvWords =
            fragmentShader != nullptr ? fragmentShader->spirv.size() : 0;
        LinkedStagePairSpirv pairedModules;
        if (fragmentShader != nullptr && fragmentShaderObjects.size() == 1) {
            // A unit whose compile rewrote its subroutines is linked from the
            // text that rewrite produced (the front end has no subroutines),
            // so its outputs and inputs without a location still pair.
            auto linkSource = [](const GLShaderObject* unit, GLenum stage) {
                const CompatShaderRewriteResult rewrite =
                    rewriteCompatShader(unit->source, stage);
                std::string source = !unit->subroutineRewrittenSource.empty()
                    ? unit->subroutineRewrittenSource
                    : (rewrite.didRewrite ? rewrite.source : unit->source);
                source = rewriteShaderDrawParametersForSpirv(source, stage);
                return rewriteUnsizedUniformArrayInitializersForSpirv(source);
            };
            std::vector<std::string> meshSources;
            meshSources.reserve(meshShaderObjects.size());
            int declaredMeshSourceVersion = 0;
            for (const GLShaderObject* unit : meshShaderObjects) {
                const int declared = glslDeclaredSourceVersion(unit->source);
                declaredMeshSourceVersion = declaredMeshSourceVersion == 0
                    ? declared : std::min(declaredMeshSourceVersion, declared);
                meshSources.push_back(linkSource(unit, GL_MESH_SHADER_EXT));
            }
            const std::string fragmentSource =
                linkSource(fragmentShader, GL_FRAGMENT_SHADER);
            std::string pairLog;
            pairedModules = translator.compileGLSLStagePair(
                meshSources, GL_MESH_SHADER_EXT, fragmentSource, 330, &pairLog,
                declaredMeshSourceVersion,
                glslDeclaredSourceVersion(fragmentShader->source));
            if (!pairedModules.linkSucceeded && !pairedModules.linkLog.empty() &&
                crossStageLinkLogIsSpecMismatch(pairedModules.linkLog)) {
                return refuse(pairedModules.linkLog);
            }
            if (pairedModules.linkSucceeded && !pairedModules.producerSpirv.empty() &&
                !pairedModules.fragmentSpirv.empty()) {
                meshSpirvData = pairedModules.producerSpirv.data();
                meshSpirvWords = pairedModules.producerSpirv.size();
                fragmentSpirvData = pairedModules.fragmentSpirv.data();
                fragmentSpirvWords = pairedModules.fragmentSpirv.size();
            }
        }
        if (fragmentShader != nullptr &&
            spirvNeedsArgumentBuffers(fragmentSpirvData, fragmentSpirvWords)) {
            return refuse("a fragment shader with more storage blocks than the direct "
                          "buffer slots hold is not linked yet in a program with a mesh shader");
        }

        // The translation.
        std::string taskMSL;
        std::string meshMSL;
        std::string fragmentMSL;
        ShaderReflection taskReflection;
        ShaderReflection meshReflection;
        ShaderReflection fragmentReflection;
        const BindingMap graphicsBindings = bindings;
        bindings = makeMeshStageBindingMap();
        // OVR_multiview: a draw of a mesh pipeline into a multiview
        // framebuffer is repeated once per view, and a stage that reads
        // gl_ViewID_OVR takes the view from the view mask that draw binds.
        appgl::TranslatorOptions meshPipelineStageOptions;
        meshPipelineStageOptions.viewIndexFromViewMask = true;
        bool translated = true;
        if (taskStageShader != nullptr) {
            translated = translateStage("task", taskStageShader->spirv.data(),
                                        taskStageShader->spirv.size(),
                                        taskStageShader->source, taskMSL,
                                        taskReflection, meshPipelineStageOptions);
        }
        if (translated && hasMeshStage) {
            translated = translateStage("mesh", meshSpirvData, meshSpirvWords,
                                        meshStageShader->source, meshMSL,
                                        meshReflection, meshPipelineStageOptions);
        }
        bindings = graphicsBindings;
        if (translated && fragmentShader != nullptr) {
            translated = translateStage("fragment", fragmentSpirvData,
                                        fragmentSpirvWords, fragmentShader->source,
                                        fragmentMSL, fragmentReflection,
                                        meshPipelineStageOptions);
        }
        if (!translated) {
            std::string reasons;
            for (const std::string& failure : stageTranslationFailures) {
                if (!reasons.empty()) {
                    reasons += "; ";
                }
                reasons += failure;
            }
            return refuse("a stage did not translate to the Metal shading language: " +
                          reasons);
        }

        // What the modules declare, against the limits.
        // Without a mesh stage the defaults (one invocation, no payload, no
        // shared memory) pass the mesh stage's limits below.
        const MeshStageModes meshModes = hasMeshStage
            ? extractMeshStageModes(meshSpirvData, meshSpirvWords)
            : MeshStageModes{};
        MeshStageModes taskModes;
        if (taskStageShader != nullptr) {
            taskModes = extractMeshStageModes(taskStageShader->spirv.data(),
                                              taskStageShader->spirv.size());
        }
        auto limitOf = [&](GLenum pname, GLint minimum) -> std::uint64_t {
            GLint value = 0;
            if (impl_->capabilities != nullptr &&
                impl_->capabilities->queryInteger(pname, &value) && value > 0) {
                return static_cast<std::uint64_t>(value);
            }
            return static_cast<std::uint64_t>(minimum);
        };
        auto invocationsOf = [](const MeshStageModes& modes) -> std::uint64_t {
            return std::uint64_t{modes.localSizeX} * modes.localSizeY * modes.localSizeZ;
        };
        auto overLimit = [&](const char* what, std::uint64_t value, const char* limitName,
                             std::uint64_t limit) -> std::string {
            if (value <= limit) {
                return std::string();
            }
            return std::string(what) + " is " + std::to_string(value) + "; " +
                   limitName + " is " + std::to_string(limit);
        };
        std::string overLimitReason;
        if (taskStageShader != nullptr) {
            overLimitReason = overLimit(
                "the task shader's local work group size in invocations",
                invocationsOf(taskModes), "MAX_TASK_WORK_GROUP_INVOCATIONS_EXT",
                limitOf(GL_MAX_TASK_WORK_GROUP_INVOCATIONS_EXT, 128));
            if (overLimitReason.empty()) {
                overLimitReason = overLimit(
                    "the task payload in bytes", taskModes.payloadBytes,
                    "MAX_TASK_PAYLOAD_SIZE_EXT",
                    limitOf(GL_MAX_TASK_PAYLOAD_SIZE_EXT, 16384));
            }
            if (overLimitReason.empty()) {
                overLimitReason = overLimit(
                    "the task shader's shared memory in bytes", taskModes.sharedBytes,
                    "MAX_TASK_SHARED_MEMORY_SIZE_EXT",
                    limitOf(GL_MAX_TASK_SHARED_MEMORY_SIZE_EXT, 32768));
            }
            if (overLimitReason.empty()) {
                overLimitReason = overLimit(
                    "the task payload and shared memory in bytes",
                    taskModes.payloadBytes + taskModes.sharedBytes,
                    "MAX_TASK_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT",
                    limitOf(GL_MAX_TASK_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT, 32768));
            }
        }
        if (overLimitReason.empty()) {
            overLimitReason = overLimit(
                "the mesh shader's local work group size in invocations",
                invocationsOf(meshModes), "MAX_MESH_WORK_GROUP_INVOCATIONS_EXT",
                limitOf(GL_MAX_MESH_WORK_GROUP_INVOCATIONS_EXT, 128));
        }
        if (overLimitReason.empty()) {
            overLimitReason = overLimit(
                "the mesh shader's shared memory in bytes", meshModes.sharedBytes,
                "MAX_MESH_SHARED_MEMORY_SIZE_EXT",
                limitOf(GL_MAX_MESH_SHARED_MEMORY_SIZE_EXT, 28672));
        }
        if (overLimitReason.empty()) {
            overLimitReason = overLimit(
                "the mesh shader's payload and shared memory in bytes",
                meshModes.payloadBytes + meshModes.sharedBytes,
                "MAX_MESH_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT",
                limitOf(GL_MAX_MESH_PAYLOAD_AND_SHARED_MEMORY_SIZE_EXT, 28672));
        }
        if (!overLimitReason.empty()) {
            return refuse(overLimitReason);
        }
        constexpr std::uint64_t kMetalPayloadBytes = 16384;
        constexpr std::uint64_t kWorkGroupCountPayloadBytes = 16;
        const bool meshReadsWorkGroupCount =
            meshMSL.find("[[threadgroups_per_grid]]") != std::string::npos ||
            meshMSL.find("[[threads_per_grid]]") != std::string::npos;
        const std::uint64_t payloadStorage =
            std::max(taskModes.payloadBytes, meshModes.payloadBytes);
        if (taskStageShader != nullptr && meshReadsWorkGroupCount &&
            (!taskModes.sizesKnown || !meshModes.sizesKnown ||
             payloadStorage + kWorkGroupCountPayloadBytes > kMetalPayloadBytes)) {
            return refuse(
                "the mesh shader reads gl_NumWorkGroups next to a task payload of " +
                (taskModes.sizesKnown && meshModes.sizesKnown
                     ? std::to_string(payloadStorage) + " bytes"
                     : std::string("a size not known at link")) +
                ": on this GPU family the work group count takes 16 of the 16,384 bytes "
                "of payload storage, so such a payload cannot be larger than 16,368 bytes");
        }

        // The Metal functions. Each is kept as soon as it is made, so that a
        // refusal releases the ones made before it.
        auto compileFunction = [&](const char* stage, const std::string& msl,
                                   void*& function) -> bool {
            std::string error;
            function = impl_->frameGraph->compileMeshStageMSLFunction(msl, &error);
            if (function != nullptr) {
                return true;
            }
            return refuse(std::string("the ") + stage +
                          " stage's Metal function did not compile: " + error);
        };
        // One task work group cannot start more mesh work groups than one
        // Metal mesh grid holds (Metal feature set tables, "Maximum
        // threadgroups per mesh shader grid": 1,024 on Apple7 and Apple8),
        // fewer than the 2^22 GL reports. The object function keeps each
        // launch within that limit, the work groups nearest the origin, and
        // counts the launches it cut; the draw path names them on stderr.
        // A function this cannot be added to is linked as it is, and its
        // draws name that once.
        if (taskStageShader != nullptr) {
            std::string clamped;
            std::string why;
            if (impl_->frameGraph->meshTaskGridClampMSL(taskMSL, clamped, why)) {
                if (!clamped.empty()) {
                    taskMSL = std::move(clamped);
                }
            } else {
                mesh.taskGridClampRefusal = why;
            }
        }
        if (taskStageShader != nullptr &&
            !compileFunction("task", taskMSL, mesh.taskFunction)) {
            return false;
        }
        if (hasMeshStage && !compileFunction("mesh", meshMSL, mesh.meshFunction)) {
            return false;
        }
        if (fragmentShader != nullptr &&
            !compileFunction("fragment", fragmentMSL, mesh.fragmentFunction)) {
            return false;
        }

        mesh.kind = !hasMeshStage
            ? GLProgramObject::MeshPipelineExecutable::Kind::Task
            : taskStageShader != nullptr
                ? GLProgramObject::MeshPipelineExecutable::Kind::TaskMesh
                : GLProgramObject::MeshPipelineExecutable::Kind::Mesh;
        mesh.hasFragmentStage = fragmentShader != nullptr;
        mesh.taskMSL = std::move(taskMSL);
        mesh.meshMSL = std::move(meshMSL);
        mesh.taskReflection = std::move(taskReflection);
        mesh.meshReflection = std::move(meshReflection);
        if (taskStageShader != nullptr) {
            mesh.taskLocalSize = {taskModes.localSizeX, taskModes.localSizeY,
                                  taskModes.localSizeZ};
        }
        mesh.meshLocalSize = {meshModes.localSizeX, meshModes.localSizeY,
                              meshModes.localSizeZ};
        mesh.maxVertices = meshModes.maxVertices;
        mesh.maxPrimitives = meshModes.maxPrimitives;
        mesh.outputType = meshModes.outputType;
        mesh.taskPayloadBytes = static_cast<std::uint32_t>(taskModes.payloadBytes);
        mesh.meshPayloadBytes = static_cast<std::uint32_t>(meshModes.payloadBytes);
        mesh.taskSharedBytes = static_cast<std::uint32_t>(taskModes.sharedBytes);
        mesh.meshSharedBytes = static_cast<std::uint32_t>(meshModes.sharedBytes);
        mesh.meshReadsWorkGroupCount = meshReadsWorkGroupCount;
        mesh.taskSizesKnown = taskModes.sizesKnown;
        mesh.meshSizesKnown = meshModes.sizesKnown;
        programObject->fragmentMSL = std::move(fragmentMSL);
        programObject->fragmentReflection = std::move(fragmentReflection);
        return true;
    };

    std::string fragmentOnlySyntheticVertexSourceForReflection;
    std::string vertexOnlySyntheticFragmentSourceForReflection;
    bool rasterTranslationOk = false;
    switch (kind) {
        case ProgramKind::MeshPipeline: {
            if (!linkMeshPipelineStages()) {
                return false;
            }
            break;
        }
        case ProgramKind::VertexFragment: {
            // Run the cross-stage link first. On success, both stages
            // share the linked TProgram's coordinated SPIR-V; on failure,
            // each stage falls back to its per-stage cached SPIR-V —
            // EXCEPT for explicit GL-spec link-validation errors that
            // glslang's TProgram::link() detects and the per-stage path
            // can't recover from (cross-stage binding/location mismatch,
            // type mismatch on shared uniforms, etc.). For those, fail
            // glLinkProgram outright per GL 4.6 §7.3.
            const bool canLinkGlslSources =
                vertexShader != nullptr && fragmentShader != nullptr &&
                !vertexShader->isSpirvBinary && !fragmentShader->isSpirvBinary;
            LinkedProgramSpirv linked = canLinkGlslSources
                ? (!hasCompatColorFinalProducerPair
                       ? compileLinkedVsFs(vertexShader, fragmentShader)
                       : LinkedProgramSpirv{})
                : LinkedProgramSpirv{};
            // Sprint 8 B Cluster F F1 Day 7 (CKPT79): cross-stage link-
            // validation gating. When glslang's link() rejects with a
            // GL-spec qualifier mismatch, propagate as a real
            // glLinkProgram failure. The string-match below targets the
            // canonical glslang error message strings emitted by
            // mergeErrorCheck (linkValidate.cpp ~line 1497) so we don't
            // accidentally fail on recoverable mapIO inconsistencies.
            //
            // Required by KHR-GL46.layout_binding.*.binding_link_errors
            // sub-section: VS+FS declare same sampler name with
            // conflicting `layout(binding=N)` values; spec mandates
            // link failure.
            if (!linked.linkSucceeded && !linked.linkLog.empty()) {
                const auto& lg = linked.linkLog;
                // The classification is the one shared with the
                // vertex-to-geometry validation above.
                const bool hasSpecMismatch = crossStageLinkLogIsSpecMismatch(lg);
                if (hasSpecMismatch) {
                    APPGL_LOG(SHADER, @"[GL] linkProgram-fail program=%u reason=cross-stage-spec-mismatch log=%s",
                          program, lg.c_str());
                    programObject->linkLog = lg;
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", lg, "", false
                    });
                    return false;
                }
            }
            const std::uint32_t* vsSpirvData;
            std::size_t vsSpirvWords;
            const std::uint32_t* fsSpirvData;
            std::size_t fsSpirvWords;
            if (linked.linkSucceeded) {
                vsSpirvData = linked.vertexSpirv.data();
                vsSpirvWords = linked.vertexSpirv.size();
                fsSpirvData = linked.fragmentSpirv.data();
                fsSpirvWords = linked.fragmentSpirv.size();
            } else {
                vsSpirvData = vertexShader->spirv.data();
                vsSpirvWords = vertexShader->spirv.size();
                fsSpirvData = fragmentShader->spirv.data();
                fsSpirvWords = fragmentShader->spirv.size();
            }
            // Sprint 17 Day 7+ Bank-Group-H Path B Component A2: detect
            // VS cull-distance writes before VS translation so the
            // `disableCullDistanceClipRouting` option suppresses the
            // ShaderTranslator gl_CullDistance → [[clip_distance]] HW
            // routing for this program. CPU pre-pass at draw time
            // performs §14.6.3 culling instead. Phase 2 §1.1 confirmed
            // Option β (keep routing) refutation.
            const bool vsCullPrepass =
                appgl::vsSpirvWritesCullDistance(
                    vsSpirvData, vsSpirvWords,
                    spirvEntryPointNameFor(vertexShader),
                    spirvSpecializationConstantsFor(vertexShader));
            // The CPU pre-pass culls only a glDrawArrays / glDrawElements that
            // has a named vertex array object, reading the vertices from its
            // generic attributes. Under the compatibility profile a draw may
            // also use vertex array object zero, the client arrays or
            // immediate mode, which the pre-pass skips or does not read. A
            // program linked there also routes its cull distances into its
            // vertex function's clip distances, in the whole-primitive form:
            // it removes the primitives the pre-pass removes and keeps the
            // others whole, so a draw that both apply to is unchanged.
            const bool vsCullInVertexFunction =
                vsCullPrepass && appglCompatProfileEnabled();
            // Sprint 18 Item42: graphics SSBOs use Metal argument buffers
            // to avoid direct buffer-index overflow when slot expansion
            // reaches past Metal's 0..30 range. Apply per-program so VS
            // and FS share one resource-binding mode.
            const bool forceRasterArgBuf =
                spirvNeedsArgumentBuffers(vsSpirvData, vsSpirvWords) ||
                spirvNeedsArgumentBuffers(fsSpirvData, fsSpirvWords);
            appgl::TranslatorOptions vsOptions;
            vsOptions.disableCullDistanceClipRouting =
                vsCullPrepass && !vsCullInVertexFunction;
            vsOptions.cullDistanceRoutingWholePrimitive = vsCullInVertexFunction;
            vsOptions.cullDistanceRoutingTakesLegacyClipPlaneSlots =
                vsCullInVertexFunction &&
                programObject->vertexClipDistanceSynthesized;
            vsOptions.forceArgumentBuffers = forceRasterArgBuf;
            appgl::TranslatorOptions fsOptions;
            fsOptions.forceArgumentBuffers = forceRasterArgBuf;
            applyShaderSpirvOptions(vsOptions, vertexShader);
            applyShaderSpirvOptions(fsOptions, fragmentShader);

            // GL 4.6 section 11.1.2.1: when a program's only stages are a
            // vertex and a fragment shader, the components of the vertex
            // shader's outputs and the fragment shader's inputs, gl_Position
            // aside, count against MAX_VARYING_COMPONENTS, and a program
            // over that limit may fail to link. A vector or matrix counts
            // each of its components, an array each element, a
            // double-precision component two. A Metal fragment function takes
            // at most 124 input components, the value this limit reports: a
            // program over it would link and then draw nothing. Counted here:
            // the inputs the fragment shader reads, built-ins aside. The
            // inputs the implementation declares in the program's source to
            // carry the built-in colours, texture coordinates and fog
            // coordinate are not the program's and are not counted, so a
            // program that reads those built-ins is held to less than the
            // limit's full count.
            {
                GLint maxVaryingComponents = 0;
                if (impl_->capabilities != nullptr) {
                    impl_->capabilities->queryInteger(
                        GL_MAX_VARYING_COMPONENTS, &maxVaryingComponents);
                }
                const StageVariableComponents fragmentInputs =
                    maxVaryingComponents > 0
                        ? translator.reflectStageInputComponents(
                              fsSpirvData, fsSpirvWords, fsOptions)
                        : StageVariableComponents{};
                std::uint64_t readComponents = 0;
                for (const auto& input : fragmentInputs.variables) {
                    if (namedByImplementation(input.name) ||
                        input.name.compare(0, 3, "gl_") == 0) {
                        continue;
                    }
                    readComponents =
                        input.components > UINT64_MAX - readComponents
                            ? UINT64_MAX
                            : readComponents + input.components;
                }
                if (fragmentInputs.valid &&
                    readComponents >
                        static_cast<std::uint64_t>(maxVaryingComponents)) {
                    programObject->linkLog =
                        "the fragment shader reads " +
                        std::to_string(readComponents) +
                        " components of varying variables; "
                        "GL_MAX_VARYING_COMPONENTS is " +
                        std::to_string(maxVaryingComponents);
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "",
                        programObject->linkLog, "", false
                    });
                    restorePriorExecutableForFailedRelink();
                    return false;
                }
            }

            ShaderReflection vsRefl, fsRefl;
            const bool vsOk = translateStage(
                "vertex", vsSpirvData, vsSpirvWords, vertexShader->source,
                programObject->vertexMSL, vsRefl, vsOptions);
            const bool fsOk = translateStage(
                "fragment", fsSpirvData, fsSpirvWords, fragmentShader->source,
                programObject->fragmentMSL, fsRefl, fsOptions);
            if (vsOk && fsOk) {
                // GL_EXT_fragment_shading_rate: a fragment shader that reads
                // gl_ShadingRateEXT takes it from the vertex stage, whether
                // or not the vertex shader writes gl_PrimitiveShadingRateEXT.
                (void)supplyVertexShadingRateForFragment(
                    programObject->vertexMSL, programObject->fragmentMSL);
                if (!programObject->spirvInterfaceByLocation) {
                    rewriteMslOutputLocationsForFragmentInputs(
                        programObject->vertexMSL, programObject->fragmentMSL,
                        programObject->placedVertexOutputLocations,
                        programObject->placedFragmentInputLocations);
                }
                // GL_NV_viewport_array2: a vertex shader that writes
                // gl_ViewportMask[] as the program's last vertex processing
                // stage (decided above) is drawn once for each viewport, by
                // the form of its vertex text that sends each copy's vertices
                // to the copy's viewport when the mask selects it.
                if (vertexViewportBroadcast) {
                    const char* declined = nullptr;
                    if (!vertexMslWithViewportBroadcast(
                            programObject->vertexMSL,
                            vertexViewportBroadcastRelativeLayer, &declined)) {
                        programObject->linkLog =
                            std::string("GL_NV_viewport_array2: the vertex function "
                                        "of the program is not in the form whose "
                                        "copies are drawn into each viewport its "
                                        "gl_ViewportMask[] selects (") +
                            (declined != nullptr ? declined : "unknown") +
                            "), so the program is not linked";
                        programObject->linked = false;
                        APPGL_LOG(SHADER, @"[GL] linkProgram-fail program=%u reason=viewport-array2-vertex-text declined=%s",
                              program, declined != nullptr ? declined : "unknown");
                        Runtime::shared().recordShaderTranslation({
                            programTag, "link", "", "", "",
                            programObject->linkLog, "", false
                        });
                        restorePriorExecutableForFailedRelink();
                        return false;
                    }
                }
                programObject->vertexReflection = std::move(vsRefl);
                programObject->fragmentReflection = std::move(fsRefl);
                programObject->hasTranslatedPipeline = true;
                rasterTranslationOk = true;
            }
            // Sprint 7 #9 (CKPT65): preserve VS SPIR-V on the
            // VertexFragment program kind so the VS-only TF emulation
            // helper (drawArrays / drawElements) can run the VS on CPU
            // for transform-feedback capture. Without this, programs
            // with TF varyings + no GS/tess + non-separable VS+FS land
            // with `vertexSpirv.empty()` and the helper bails — TF
            // buffer stays at zero-init, breaking
            // `transform_feedback.{capture,query,discard}_vertex_*`.
            if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                stashVertexSpirv(vertexShader);
            }
            // Sprint 17 Day 7+ Bank-Group-H Path B Component A1: commit
            // the VS cull-distance flag detected above (pre-translation)
            // onto the program object. VertexFragment kind guarantees
            // !gsPresent && !hasTessellation here; if a later relink
            // attaches GS or tess, line 21430's reset clears this flag.
            programObject->needsCullDistancePrepass = vsCullPrepass;
            // The work one vertex invocation does for certain, read from the
            // vertex SPIR-V the CPU interpreter would run.
            if (!programObject->vertexSpirv.empty()) {
                const appgl::VertexStageCost vertexCost = appgl::estimateVertexStageCost(
                    programObject->vertexSpirv.data(), programObject->vertexSpirv.size(),
                    programObject->vertexSpirvEntryPoint.empty()
                        ? nullptr : &programObject->vertexSpirvEntryPoint,
                    programObject->vertexSpirvSpecializationConstants.empty()
                        ? nullptr : &programObject->vertexSpirvSpecializationConstants);
                const std::uint64_t cpuThreshold = appgl::vertexStageCpuThreshold();
                programObject->vertexStageCostEstimate = vertexCost.instructions;
                programObject->vertexStageOnCpu = vertexCost.parsed && cpuThreshold != 0 &&
                                                  vertexCost.instructions >= cpuThreshold;
                if (programObject->vertexStageOnCpu) {
                    std::fprintf(stderr,
                                 "[APPGL][VERTEX-CPU] program=%u estimate=%llu threshold=%llu: caught at link\n",
                                 program, static_cast<unsigned long long>(vertexCost.instructions),
                                 static_cast<unsigned long long>(cpuThreshold));
                }
                if (std::getenv("APPGL_TRACE_VERTEX_STAGE_COST") != nullptr) {
                    std::fprintf(stderr,
                                 "[APPGL][VERTEX-COST] program=%u parsed=%d estimate=%llu loops=%u "
                                 "counted=%u most-iterations=%llu threshold=%llu on-cpu=%d\n",
                                 program, vertexCost.parsed ? 1 : 0,
                                 static_cast<unsigned long long>(vertexCost.instructions),
                                 vertexCost.loops, vertexCost.countedLoops,
                                 static_cast<unsigned long long>(vertexCost.mostIterations),
                                 static_cast<unsigned long long>(cpuThreshold),
                                 programObject->vertexStageOnCpu ? 1 : 0);
                }
            }
            // Sprint 15 Q3-Option-B Phase 1 [metal-tf-vs]: VS-as-compute
            // MSL emit + PSO build for VS+FS+TF programs (no GS, no
            // tess). Sister-pattern reuse of the existing metal-tess-TF
            // VS-compute groundwork — `forceVertexForTessellation`
            // emits the VS as a Metal compute kernel that captures
            // per-vertex outputs into a buffer (Phase 2 will plumb the
            // TF buffer binding; Phase 3 will swap draw-time routing).
            //
            // Phase 1 lays groundwork only — no draw-time behaviour
            // change. CPU `emulateVsOnlyDrawForTf` remains the
            // authoritative TF capture path until Phase 3 routes
            // around it. Master gate: APPGL_ENABLE_METAL_TF_VS=1
            // (still off by default for this separate VS-only TF
            // path). Read once at link time so a relink under
            // different env settings re-evaluates cleanly.
            //
            // Pre-conditions:
            //   • VS+FS translation succeeded (vsOk && fsOk)
            //   • TF varyings declared via glTransformFeedbackVaryings
            //   • VS SPIR-V preserved (just stashed above)
            //   • impl_->frameGraph present (Metal device available)
            //
            // Outcomes:
            //   • tier=VsAsCompute + retained PSO: Phase 3 eligible
            //     directly (gl_VertexID-only VS, no [[stage_in]])
            //   • tier=VsAsCompute + metalVsTfNeedsDescriptor=true:
            //     Phase 3 builds per-VAO PSO at draw time via
            //     metalVsTfComputePSOCache
            //   • tier=None: gate skipped OR translation/build failed
            //     for non-descriptor reasons → CPU fallback preserved
            if (vsOk && fsOk &&
                !programObject->transformFeedbackVaryingNames.empty() &&
                !programObject->tfLayoutFromShader &&
                !programObject->vertexSpirv.empty() &&
                impl_->frameGraph != nullptr &&
                std::getenv("APPGL_ENABLE_METAL_TF_VS") != nullptr) {
                appgl::TranslatorOptions vsTfOpts;
                vsTfOpts.forceVertexForTessellation = true;
                applyShaderSpirvOptions(vsTfOpts, vertexShader);
                ShaderReflection vsTfRefl;
                std::string vsTfMSL;
                const bool vsTfTrOk = translateStage(
                    "vertex-tf-compute", vsSpirvData, vsSpirvWords,
                    vertexShader->source, vsTfMSL, vsTfRefl, vsTfOpts);
                if (vsTfTrOk && !vsTfMSL.empty()) {
                    programObject->vsTfAsComputeMSL = std::move(vsTfMSL);
                    programObject->vsTfAsComputeReflection =
                        std::move(vsTfRefl);
                    std::string vsTfPsoErr;
                    void* vsTfPSO =
                        impl_->frameGraph->buildComputePipelineState(
                            programObject->vsTfAsComputeMSL, &vsTfPsoErr,
                            nullptr, nullptr);
                    if (vsTfPSO != nullptr) {
                        programObject->metalVsTfComputePipelineState =
                            vsTfPSO;
                        programObject->metalVsTfTier =
                            GLProgramObject::MetalVsTfTier::VsAsCompute;
                    } else if (vsTfPsoErr.find("stage_in") !=
                               std::string::npos) {
                        // VS declares [[stage_in]] — defer PSO build to
                        // draw time when the bound VAO's
                        // MTLStageInputOutputDescriptor is known. Phase
                        // 3's draw-time path will lookup-or-build a
                        // per-VAO PSO via metalVsTfComputePSOCache.
                        programObject->metalVsTfNeedsDescriptor = true;
                        programObject->metalVsTfTier =
                            GLProgramObject::MetalVsTfTier::VsAsCompute;
                    } else {
                        // Compile failed for non-descriptor reasons —
                        // surface via diagnostic + leave tier=None so
                        // draw-time stays on the CPU helper.
                        Runtime::shared().recordShaderTranslation({
                            programTag + "-vs-tf-compute-pipeline",
                            "vertex",
                            quickHash(vertexShader->source),
                            linkVertexHash, linkFragmentHash,
                            std::string("metal-tf-vs PSO build failed: ")
                                + vsTfPsoErr,
                            "", false
                        });
                        programObject->vsTfAsComputeMSL.clear();
                        programObject->vsTfAsComputeReflection =
                            ShaderReflection{};
                    }
                    // Sprint 15 Q3-Option-B Phase 2 [metal-tf-vs]:
                    // reflect the VS-as-compute output struct layout +
                    // pre-resolve each declared TF varying name to a
                    // (struct-offset, GL-packed-bytes) pair. Done once
                    // at link time so Phase 3's draw-time TF writer
                    // doesn't repeat the name lookup per dispatch.
                    // Reflection runs whenever tier=VsAsCompute (both
                    // direct-PSO and deferred-descriptor branches);
                    // the layout is independent of stage_in attributes
                    // (those affect input descriptor, not output struct).
                    if (programObject->metalVsTfTier ==
                            GLProgramObject::MetalVsTfTier::VsAsCompute) {
                        programObject->vsTfOutputLayout =
                            translator.reflectStageOutputLayout(
                                vsSpirvData, vsSpirvWords, vsTfOpts);
                        const auto& layout =
                            programObject->vsTfOutputLayout;
                        const auto& tfNames =
                            programObject->transformFeedbackVaryingNames;
                        programObject->vsTfResolvedSources.clear();
                        programObject->vsTfResolvedSources.resize(
                            tfNames.size());
                        std::size_t resolvedCount = 0;
                        for (std::size_t i = 0; i < tfNames.size(); ++i) {
                            const std::string& name = tfNames[i];
                            for (const auto& m : layout.members) {
                                if (m.name == name ||
                                    (name == "gl_Position" &&
                                     m.isBuiltIn &&
                                     m.builtIn ==
                                         spv::BuiltInPosition)) {
                                    programObject
                                        ->vsTfResolvedSources[i] = {
                                        m.offset,
                                        m.glPackedBytes > 0
                                            ? m.glPackedBytes
                                            : m.size};
                                    ++resolvedCount;
                                    break;
                                }
                            }
                        }
                        // If any TF varying name failed to resolve, the
                        // gate stays in VsAsCompute tier but Phase 3's
                        // draw-time path will fall back to the CPU
                        // helper for safety (the name-mismatch could
                        // be a stripBuffer probe target, an extension
                        // syntax we don't reflect, or a true link
                        // error already caught by linkProgram). The
                        // diagnostic record makes the unresolved
                        // varying easy to find post-mortem.
                        if (resolvedCount < tfNames.size()) {
                            std::string unresolved;
                            for (std::size_t i = 0; i < tfNames.size();
                                 ++i) {
                                if (programObject->vsTfResolvedSources[i]
                                        .bytes == 0) {
                                    if (!unresolved.empty()) unresolved += ", ";
                                    unresolved += tfNames[i];
                                }
                            }
                            Runtime::shared().recordShaderTranslation({
                                programTag +
                                    "-vs-tf-varying-resolution",
                                "vertex",
                                quickHash(vertexShader->source),
                                linkVertexHash, linkFragmentHash,
                                std::string("metal-tf-vs unresolved "
                                            "TF varying(s): ") +
                                    unresolved,
                                "", false
                            });
                        }
                    }
                    if (std::getenv("APPGL_TRACE_TF_VS")) {
                        std::fprintf(stderr,
                            "[APPGL] tf-vs-probe program=%u "
                            "tfVaryings=%zu vsTfTier=%d "
                            "needsDescriptor=%d psoOk=%d "
                            "structSize=%zu members=%zu "
                            "resolved=%zu\n",
                            program,
                            programObject
                                ->transformFeedbackVaryingNames.size(),
                            (int)programObject->metalVsTfTier,
                            programObject->metalVsTfNeedsDescriptor
                                ? 1 : 0,
                            vsTfPSO != nullptr ? 1 : 0,
                            programObject->vsTfOutputLayout.structSize,
                            programObject->vsTfOutputLayout
                                .members.size(),
                            programObject->vsTfResolvedSources.size());
                    }
                }
            }
            break;
        }
        case ProgramKind::VertexOnly: {
            bool synthesizedCompatFragment = false;
            if (appglCompatProfileEnabled() &&
                !programObject->separable &&
                vertexShader != nullptr &&
                !vertexShader->isSpirvBinary &&
                !programObject->transformFeedbackVaryingNames.empty()) {
                CompatShaderRewriteResult vsRewrite =
                    rewriteCompatShader(vertexShader->source,
                                        GL_VERTEX_SHADER);
                const bool hasVersionDirective =
                    vertexShader->source.find("#version") !=
                    std::string::npos;
                const bool isCompatVertexSource =
                    !hasVersionDirective ||
                    vsRewrite.wasCompatProfile ||
                    vsRewrite.legacy.upgradedVersion ||
                    vsRewrite.legacy.any() ||
                    vsRewrite.usage.any();
                if (isCompatVertexSource) {
                    static constexpr const char* kCompatVertexOnlyFragment =
                        "#version 110\n"
                        "void main() {\n"
                        "    gl_FragColor = gl_Color;\n"
                        "}\n";
                    CompatShaderRewriteResult fsRewrite =
                        rewriteCompatShader(kCompatVertexOnlyFragment,
                                            GL_FRAGMENT_SHADER);
                    std::string vsLinkSource = vsRewrite.didRewrite
                        ? std::move(vsRewrite.source)
                        : vertexShader->source;
                    std::string fsLinkSource = fsRewrite.didRewrite
                        ? std::move(fsRewrite.source)
                        : std::string(kCompatVertexOnlyFragment);
                    ensureCompatColorProducerOutputs(
                        vsLinkSource,
                        fsRewrite.legacy.usesFragmentColor,
                        fsRewrite.legacy.usesFragmentSecondaryColor,
                        fsRewrite.legacy.fragmentColorInterpolationQualifier,
                        fsRewrite.legacy.fragmentSecondaryColorInterpolationQualifier);
                    vsLinkSource = rewriteShaderDrawParametersForSpirv(
                        vsLinkSource, GL_VERTEX_SHADER);
                    fsLinkSource = rewriteShaderDrawParametersForSpirv(
                        fsLinkSource, GL_FRAGMENT_SHADER);
                    vsLinkSource =
                        rewriteUnsizedUniformArrayInitializersForSpirv(
                            vsLinkSource);
                    fsLinkSource =
                        rewriteUnsizedUniformArrayInitializersForSpirv(
                            fsLinkSource);

                    std::string linkErrorLog;
                    // The synthesized fragment stage keeps no declared version.
                    LinkedProgramSpirv linked = translator.compileGLSLProgram(
                        vsLinkSource, fsLinkSource, 330, &linkErrorLog,
                        glslDeclaredSourceVersion(vertexShader->source), 0);
                    if (!linked.linkSucceeded) {
                        Runtime::shared().recordShaderTranslation({
                            programTag + "-vertexonly-compat-link-spirv",
                            "link", linkVertexHash, linkVertexHash, "",
                            linkErrorLog.empty()
                                ? "compileGLSLProgram failed (no log)"
                                : linkErrorLog,
                            "", false
                        });
                    } else {
                        const bool forceRasterArgBuf =
                            spirvNeedsArgumentBuffers(
                                linked.vertexSpirv.data(),
                                linked.vertexSpirv.size()) ||
                            spirvNeedsArgumentBuffers(
                                linked.fragmentSpirv.data(),
                                linked.fragmentSpirv.size());
                        appgl::TranslatorOptions vsOptions;
                        vsOptions.forceArgumentBuffers = forceRasterArgBuf;
                        appgl::TranslatorOptions fsOptions;
                        fsOptions.forceArgumentBuffers = forceRasterArgBuf;
                        ShaderReflection vsRefl, fsRefl;
                        const bool vsOk = translateStage(
                            "vertex", linked.vertexSpirv.data(),
                            linked.vertexSpirv.size(), vertexShader->source,
                            programObject->vertexMSL, vsRefl, vsOptions);
                        const bool fsOk = translateStage(
                            "fragment", linked.fragmentSpirv.data(),
                            linked.fragmentSpirv.size(),
                            kCompatVertexOnlyFragment,
                            programObject->fragmentMSL, fsRefl, fsOptions);
                        if (vsOk && fsOk) {
                            if (!programObject->spirvInterfaceByLocation) {
                                rewriteMslOutputLocationsForFragmentInputs(
                                    programObject->vertexMSL,
                                    programObject->fragmentMSL);
                            }
                            programObject->vertexReflection =
                                std::move(vsRefl);
                            programObject->fragmentReflection =
                                std::move(fsRefl);
                            programObject->hasTranslatedPipeline = true;
                            programObject->compatVertexOnlyRasterReplaySpirv =
                                linked.vertexSpirv;
                            vertexOnlySyntheticFragmentSourceForReflection =
                                fsLinkSource;
                            synthesizesVertexProgramTwoSideUniform = true;
                            rasterTranslationOk = true;
                            synthesizedCompatFragment = true;
                        }
                    }
                }
            }
            if (!synthesizedCompatFragment) {
                ShaderReflection vsRefl;
                appgl::TranslatorOptions vsOptions;
                if (vertexShader != nullptr) {
                    vsOptions.forceArgumentBuffers = spirvNeedsArgumentBuffers(
                        vertexShader->spirv.data(), vertexShader->spirv.size());
                }
                const bool vsOk = translateCachedStage(
                    "vertex", vertexShader, programObject->vertexMSL, vsRefl,
                    vsOptions);
                if (vsOk) {
                    programObject->vertexReflection = std::move(vsRefl);
                    programObject->hasTranslatedPipeline = true;
                    rasterTranslationOk = true;
                }
            }
            // β [metal-tess-TF]: preserve VS SPIR-V on separable VS so
            // a pipeline-bound tess draw can re-translate VS as compute
            // (`vertex_for_tessellation + capture_output_to_buffer`) at
            // pipeline-bind time. The link-time path here doesn't know
            // a TCS will eventually consume this VS, so it can't emit
            // the compute form alone; the orchestrator does it later.
            if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                stashVertexSpirv(vertexShader);
            }
            break;
        }
        case ProgramKind::FragmentOnly: {
            bool synthesizedCompatPipeline = false;
            // The fragment shader objects of the program are linked together
            // as its one fragment stage, and main may sit in any of them
            // (GL 4.6 section 7.3; GLSL 1.10 section 6.1): the stage below is
            // linked with every one, and reads what any of them reads. A
            // program with a SPIR-V binary among them keeps the selected one.
            std::vector<const GLShaderObject*> fragmentUnits;
            for (const GLShaderObject* unit : fragmentShaderObjects) {
                if (unit == nullptr || unit->isSpirvBinary) {
                    fragmentUnits.clear();
                    break;
                }
                fragmentUnits.push_back(unit);
            }
            if (fragmentUnits.empty()) {
                fragmentUnits.push_back(fragmentShader);
            }
            if (appglCompatProfileEnabled() &&
                fragmentShader != nullptr &&
                !fragmentShader->isSpirvBinary) {
                // Each unit is rewritten as the same-stage link rewrote it.
                // The stage reads a built-in colour when any unit does, with
                // the qualifier a unit redeclared it with (units that disagree
                // there have failed the same-stage link already).
                std::vector<CompatShaderRewriteResult> fsRewrites;
                fsRewrites.reserve(fragmentUnits.size());
                bool fragmentUsesColor = false;
                bool fragmentUsesSecondaryColor = false;
                std::string fragmentColorQualifier;
                std::string fragmentSecondaryColorQualifier;
                for (const GLShaderObject* unit : fragmentUnits) {
                    fsRewrites.push_back(
                        rewriteCompatShader(unit->source, GL_FRAGMENT_SHADER));
                    const LegacyCompatUsage& legacy = fsRewrites.back().legacy;
                    fragmentUsesColor =
                        fragmentUsesColor || legacy.usesFragmentColor;
                    fragmentUsesSecondaryColor =
                        fragmentUsesSecondaryColor ||
                        legacy.usesFragmentSecondaryColor;
                    if (fragmentColorQualifier.empty()) {
                        fragmentColorQualifier =
                            legacy.fragmentColorInterpolationQualifier;
                    }
                    if (fragmentSecondaryColorQualifier.empty()) {
                        fragmentSecondaryColorQualifier =
                            legacy.fragmentSecondaryColorInterpolationQualifier;
                    }
                }
                // Fragment-only compatibility programs are valid GL: fixed-function
                // vertex processing feeds a user fragment shader. Synthesize the
                // legacy immediate-mode vertex stage even when the fragment shader
                // only consumes gl_FragCoord/uniforms and has no texcoord rewrite.
                // Only explicit constructors, macro aliases, or component uses
                // widen the input; an ambiguous use keeps K4c's vec2 fallback.
                auto inferredCompatTexcoordWidth =
                    [](const std::string& source) -> std::uint32_t {
                    auto isIdent = [](char ch) {
                        const unsigned char c = static_cast<unsigned char>(ch);
                        return std::isalnum(c) || ch == '_';
                    };
                    auto callUsesTexcoord =
                        [&](const std::string& callee) {
                        std::size_t pos = 0;
                        while ((pos = source.find(callee, pos)) !=
                               std::string::npos) {
                            const std::size_t afterName = pos + callee.size();
                            if ((pos > 0 && isIdent(source[pos - 1])) ||
                                (afterName < source.size() &&
                                 isIdent(source[afterName]))) {
                                pos = afterName;
                                continue;
                            }
                            std::size_t open = afterName;
                            while (open < source.size() &&
                                   std::isspace(static_cast<unsigned char>(
                                       source[open]))) {
                                ++open;
                            }
                            if (open >= source.size() || source[open] != '(') {
                                pos = afterName;
                                continue;
                            }
                            int depth = 0;
                            for (std::size_t i = open; i < source.size(); ++i) {
                                if (source[i] == '(') {
                                    ++depth;
                                } else if (source[i] == ')' && --depth == 0) {
                                    const std::size_t use =
                                        source.find("gl_TexCoord", open + 1);
                                    if (use != std::string::npos && use < i) {
                                        return true;
                                    }
                                    pos = i + 1;
                                    break;
                                }
                            }
                            if (pos <= open) {
                                break;
                            }
                        }
                        return false;
                    };
                    auto vectorWidth = [](const std::string& token) {
                        if (token == "vec4" || token == "dvec4" ||
                            token == "ivec4" || token == "uvec4") {
                            return 4u;
                        }
                        if (token == "vec3" || token == "dvec3" ||
                            token == "ivec3" || token == "uvec3") {
                            return 3u;
                        }
                        return 2u;
                    };

                    std::uint32_t width = 2;
                    for (const char* type :
                         {"vec3", "vec4", "dvec3", "dvec4",
                          "ivec3", "ivec4", "uvec3", "uvec4"}) {
                        if (callUsesTexcoord(type)) {
                            width = std::max(width,
                                             vectorWidth(type));
                        }
                    }

                    std::size_t lineStart = 0;
                    while (lineStart < source.size()) {
                        const std::size_t lineEnd = source.find('\n', lineStart);
                        const std::size_t end = lineEnd == std::string::npos
                            ? source.size()
                            : lineEnd;
                        std::size_t cursor = lineStart;
                        while (cursor < end &&
                               std::isspace(static_cast<unsigned char>(
                                   source[cursor]))) {
                            ++cursor;
                        }
                        static constexpr const char* kDefine = "#define";
                        if (source.compare(cursor, std::strlen(kDefine),
                                           kDefine) == 0) {
                            cursor += std::strlen(kDefine);
                            while (cursor < end &&
                                   std::isspace(static_cast<unsigned char>(
                                       source[cursor]))) {
                                ++cursor;
                            }
                            const std::size_t nameBegin = cursor;
                            while (cursor < end && isIdent(source[cursor])) {
                                ++cursor;
                            }
                            const std::string name =
                                source.substr(nameBegin, cursor - nameBegin);
                            if (cursor >= end || source[cursor] != '(') {
                                while (cursor < end &&
                                       std::isspace(static_cast<unsigned char>(
                                           source[cursor]))) {
                                    ++cursor;
                                }
                                const std::size_t typeBegin = cursor;
                                while (cursor < end && isIdent(source[cursor])) {
                                    ++cursor;
                                }
                                const std::string type =
                                    source.substr(typeBegin, cursor - typeBegin);
                                const std::uint32_t macroWidth =
                                    vectorWidth(type);
                                if (!name.empty() && macroWidth > width &&
                                    callUsesTexcoord(name)) {
                                    width = macroWidth;
                                }
                            }
                        }
                        if (lineEnd == std::string::npos) {
                            break;
                        }
                        lineStart = lineEnd + 1;
                    }

                    std::size_t use = 0;
                    while ((use = source.find("gl_TexCoord", use)) !=
                           std::string::npos) {
                        const std::size_t close = source.find(']', use);
                        if (close == std::string::npos) {
                            break;
                        }
                        std::size_t after = close + 1;
                        while (after < source.size() &&
                               std::isspace(static_cast<unsigned char>(
                                   source[after]))) {
                            ++after;
                        }
                        if (after < source.size() && source[after] == '.') {
                            ++after;
                            while (after < source.size() &&
                                   isIdent(source[after])) {
                                switch (source[after]) {
                                    case 'z': case 'b': case 'p':
                                        width = std::max(width, 3u);
                                        break;
                                    case 'w': case 'a': case 'q':
                                        width = 4;
                                        break;
                                    default:
                                        break;
                                }
                                ++after;
                            }
                        } else if (after < source.size() &&
                                   source[after] == '[') {
                            ++after;
                            while (after < source.size() &&
                                   std::isspace(static_cast<unsigned char>(
                                       source[after]))) {
                                ++after;
                            }
                            if (after < source.size() &&
                                source[after] >= '2' && source[after] <= '3') {
                                width = std::max(
                                    width,
                                    static_cast<std::uint32_t>(
                                        source[after] - '0' + 1));
                            }
                        }
                        use = close + 1;
                    }
                    return width;
                };
                bool needsCubeArrayTexcoord = false;
                bool hasShadowSampler = false;
                bool hasOneDShadowSampler = false;
                bool hasTwoDShadowSampler = false;
                bool hasOneDArrayShadowSampler = false;
                bool hasRectShadowSampler = false;
                bool shadowLookupReadsRQ = false;
                std::vector<GLenum> fragmentUniformTypes;
                for (const GLShaderObject* unit : fragmentUnits) {
                    for (const auto& uniform : unit->declaredUniforms) {
                        fragmentUniformTypes.push_back(uniform.type);
                    }
                }
                for (const GLenum uniformType : fragmentUniformTypes) {
                    switch (uniformType) {
                        case GL_SAMPLER_CUBE_MAP_ARRAY:
                        case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
                        case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
                        case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                            needsCubeArrayTexcoord = true;
                            hasShadowSampler =
                                hasShadowSampler ||
                                uniformType ==
                                    GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW;
                            break;
                        case GL_SAMPLER_1D_SHADOW:
                            hasShadowSampler = true;
                            hasOneDShadowSampler = true;
                            break;
                        case GL_SAMPLER_2D_SHADOW:
                            hasShadowSampler = true;
                            hasTwoDShadowSampler = true;
                            break;
                        case GL_SAMPLER_CUBE_SHADOW:
                        case GL_SAMPLER_2D_ARRAY_SHADOW:
                            // A lookup on these takes its depth reference from
                            // the fourth coordinate component (q), and the
                            // array form its layer from the third (r): GLSL
                            // 4.60 section 8.9.2.
                            hasShadowSampler = true;
                            shadowLookupReadsRQ = true;
                            break;
                        case GL_SAMPLER_1D_ARRAY_SHADOW:
                            // A lookup on it takes the layer from the second
                            // coordinate component (t) and its depth
                            // reference from the third (r): GLSL 4.60
                            // section 8.9.2.
                            hasShadowSampler = true;
                            hasOneDArrayShadowSampler = true;
                            break;
                        case GL_SAMPLER_2D_RECT_SHADOW:
                            hasShadowSampler = true;
                            hasRectShadowSampler = true;
                            break;
                        default:
                            break;
                    }
                }
                // A depth comparison on a 1D, 2D or rectangle shadow sampler
                // takes its reference from the third component of the
                // coordinate, and the projective forms divide the coordinate
                // and the reference by the fourth (GLSL 4.60 section 8.9.2),
                // in every level-of-detail form (implicit, bias, explicit
                // level and gradients) and in the texel-offset forms. Such a
                // program's stage therefore passes three components, and all
                // four when its source names a projective lookup.
                bool namesProjectiveLookup = false;
                std::uint32_t inferredTexcoordWidth = 2u;
                for (const GLShaderObject* unit : fragmentUnits) {
                    namesProjectiveLookup =
                        namesProjectiveLookup ||
                        unit->source.find("Proj") != std::string::npos;
                    inferredTexcoordWidth =
                        std::max(inferredTexcoordWidth,
                                 inferredCompatTexcoordWidth(unit->source));
                }
                const std::uint32_t shadowReferenceWidth =
                    namesProjectiveLookup ? 4u : 3u;
                std::uint32_t shadowCoordinateWidth = 0u;
                if (hasOneDShadowSampler || hasTwoDShadowSampler ||
                    hasRectShadowSampler) {
                    shadowCoordinateWidth = shadowReferenceWidth;
                }
                // A 1D array shadow lookup reads s, t and r in every form,
                // the texel-offset forms included.
                if (hasOneDArrayShadowSampler) {
                    shadowCoordinateWidth =
                        std::max<std::uint32_t>(shadowCoordinateWidth, 3u);
                }
                const std::uint32_t compatTexcoordWidth =
                    needsCubeArrayTexcoord
                    ? 4u
                    : (shadowCoordinateWidth != 0u
                       ? shadowCoordinateWidth
                       : (hasShadowSampler ? 2u : inferredTexcoordWidth));
                // The fixed-function vertex stage associates all four
                // texture coordinates, s, t, r and q, with a vertex (GL 4.6
                // compatibility section 12.1.1) and a fragment shader's
                // gl_TexCoord[] receives them (GLSL 4.60 section 7.1.7). A
                // program whose shadow lookups read r and q gets all four;
                // the width chosen above stands for the others.
                const std::uint32_t stageTexcoordWidth =
                    shadowLookupReadsRQ ? 4u : compatTexcoordWidth;
                const char* compatTexcoordType =
                    stageTexcoordWidth >= 4
                    ? "vec4"
                    : (stageTexcoordWidth == 3 ? "vec3" : "vec2");
                static constexpr const char* kCompatFragmentOnlyVertexPrefix =
                    "#version 330 core\n"
                    "layout(location = 0) in vec4 piglit_vertex;\n"
                    "layout(location = 1) in ";
                static constexpr const char* kCompatFragmentOnlyVertexSuffix =
                    " piglit_texcoord;\n"
                    "uniform mat4 appgl_ModelViewProjectionMatrix;\n"
                    "uniform mat4 appgl_ProjectionMatrixInverse;\n"
                    "uniform vec4 appgl_LegacyClipPlanesEnabled[8];\n"
                    "out vec4 appgl_TexCoord[8];\n"
                    "void main() {\n"
                    "    gl_Position = appgl_ModelViewProjectionMatrix * piglit_vertex;\n"
                    "    for (int i = 0; i < 8; ++i) {\n"
                    "        appgl_TexCoord[i] = vec4(0.0, 0.0, 0.0, 1.0);\n"
                    "    }\n";
                std::string compatFragmentOnlyVertexSource =
                    std::string(kCompatFragmentOnlyVertexPrefix) +
                    compatTexcoordType +
                    kCompatFragmentOnlyVertexSuffix;
                if (stageTexcoordWidth >= 4) {
                    compatFragmentOnlyVertexSource +=
                        "    appgl_TexCoord[0] = piglit_texcoord;\n";
                } else if (stageTexcoordWidth == 3) {
                    compatFragmentOnlyVertexSource +=
                        "    appgl_TexCoord[0] = vec4(piglit_texcoord, 1.0);\n";
                } else {
                    compatFragmentOnlyVertexSource +=
                        "    appgl_TexCoord[0] = "
                        "vec4(piglit_texcoord, 0.0, 1.0);\n";
                }
                // GL 4.6 compatibility sections 12.2, 13.1 and 15.2.2: with
                // no vertex shader, fixed-function vertex processing gives the
                // fragment shader's gl_Color the current colour, or the colour
                // array's element, when lighting is disabled, clamped to
                // [0, 1] while vertex colour clamping is enabled; without
                // lighting the back colour is the front colour. The colour
                // enters through the input the compatibility rewrite gives a
                // vertex shader's gl_Color (location 3): immediate-mode and
                // client-array draws feed it per vertex, a draw of generic
                // arrays with the current colour. The clamp follows the
                // uniform that names the stage whose colour outputs clamp
                // (1, the vertex stage, the only one here).
                const bool fixedFunctionColorToFragment = fragmentUsesColor;
                if (fixedFunctionColorToFragment) {
                    compatFragmentOnlyVertexSource +=
                        std::string(
                            "    vec4 appgl_FixedFunctionColor = appgl_Color;\n"
                            "    if (") +
                        SynthesizedUniformNames::kClampVertexColor +
                        " == 1) {\n"
                        "        appgl_FixedFunctionColor =\n"
                        "            clamp(appgl_FixedFunctionColor, 0.0, 1.0);\n"
                        "    }\n"
                        "    appgl_FrontColor = appgl_FixedFunctionColor;\n"
                        "    appgl_BackColor = appgl_FixedFunctionColor;\n";
                }
                // The secondary colour the same way (sections 12.2 and
                // 13.1): the current secondary colour, or the secondary
                // colour array's element, clamped while vertex colour
                // clamping is enabled, through the input the rewrite gives a
                // vertex shader's gl_SecondaryColor (location 4), to the
                // front and back secondary colours gl_SecondaryColor selects
                // from.
                const bool fixedFunctionSecondaryColorToFragment =
                    fragmentUsesSecondaryColor;
                if (fixedFunctionSecondaryColorToFragment) {
                    compatFragmentOnlyVertexSource +=
                        std::string(
                            "    vec4 appgl_FixedFunctionSecondaryColor =\n"
                            "        appgl_SecondaryColor;\n"
                            "    if (") +
                        SynthesizedUniformNames::kClampVertexColor +
                        " == 1) {\n"
                        "        appgl_FixedFunctionSecondaryColor =\n"
                        "            clamp(appgl_FixedFunctionSecondaryColor, 0.0, 1.0);\n"
                        "    }\n"
                        "    appgl_FrontSecondaryColor = appgl_FixedFunctionSecondaryColor;\n"
                        "    appgl_BackSecondaryColor = appgl_FixedFunctionSecondaryColor;\n";
                }
                // GL 4.6 compatibility chapter 11 and section 13.7: with no
                // vertex shader in the program, vertex processing is
                // fixed-function and the enabled client-defined clip planes
                // test the vertex's eye coordinates. They are the clip-space
                // position taken back through the inverse of the projection
                // matrix (the position is the projection of the eye
                // coordinates). The planes are the enabled subset the draw
                // pushes (vec4(0) for a disabled plane, whose zero distance
                // never clips), as for a shader writing gl_ClipVertex.
                compatFragmentOnlyVertexSource +=
                    "    vec4 appgl_FixedFunctionEyePosition =\n"
                    "        appgl_ProjectionMatrixInverse * gl_Position;\n";
                for (unsigned int plane = 0;
                     plane < kSynthesizedLegacyClipPlaneCount;
                     ++plane) {
                    compatFragmentOnlyVertexSource +=
                        "    gl_ClipDistance[" + std::to_string(plane) +
                        "] = dot(appgl_FixedFunctionEyePosition, " +
                        SynthesizedUniformNames::kLegacyClipPlanesEnabled +
                        "[" + std::to_string(plane) + "]);\n";
                }
                compatFragmentOnlyVertexSource += "}\n";
                if (fixedFunctionColorToFragment ||
                    fixedFunctionSecondaryColorToFragment) {
                    const std::size_t versionLineEnd =
                        compatFragmentOnlyVertexSource.find('\n');
                    if (versionLineEnd != std::string::npos) {
                        std::string colorInputs;
                        if (fixedFunctionColorToFragment) {
                            colorInputs +=
                                "layout(location = 3) in vec4 appgl_Color;\n";
                        }
                        if (fixedFunctionSecondaryColorToFragment) {
                            colorInputs +=
                                "layout(location = 4) in vec4 appgl_SecondaryColor;\n";
                        }
                        compatFragmentOnlyVertexSource.insert(
                            versionLineEnd + 1,
                            colorInputs + "uniform int " +
                                SynthesizedUniformNames::kClampVertexColor +
                                ";\n");
                    }
                }
                ensureCompatColorProducerOutputs(
                    compatFragmentOnlyVertexSource,
                    fragmentUsesColor,
                    fragmentUsesSecondaryColor,
                    fragmentColorQualifier,
                    fragmentSecondaryColorQualifier);
                std::string vsLinkSource =
                    rewriteShaderDrawParametersForSpirv(
                        compatFragmentOnlyVertexSource, GL_VERTEX_SHADER);
                vsLinkSource =
                    rewriteUnsizedUniformArrayInitializersForSpirv(vsLinkSource);
                std::vector<std::string> fsLinkSources;
                fsLinkSources.reserve(fragmentUnits.size());
                int fragmentDeclaredVersion = 0;
                for (std::size_t unit = 0; unit < fragmentUnits.size(); ++unit) {
                    const int declared =
                        glslDeclaredSourceVersion(fragmentUnits[unit]->source);
                    fragmentDeclaredVersion = fragmentDeclaredVersion == 0
                        ? declared : std::min(fragmentDeclaredVersion, declared);
                    std::string fsLinkSource = fsRewrites[unit].didRewrite
                        ? fsRewrites[unit].source
                        : fragmentUnits[unit]->source;
                    fsLinkSource =
                        rewriteShaderDrawParametersForSpirv(
                            fsLinkSource, GL_FRAGMENT_SHADER);
                    fsLinkSources.push_back(
                        rewriteUnsizedUniformArrayInitializersForSpirv(
                            fsLinkSource));
                }

                std::string linkErrorLog;
                // The synthesized vertex stage keeps no declared version.
                LinkedStagePairSpirv linked = translator.compileGLSLStagePair(
                    std::vector<std::string>{vsLinkSource}, GL_VERTEX_SHADER,
                    fsLinkSources, 330, &linkErrorLog, 0,
                    fragmentDeclaredVersion);
                if (!linked.linkSucceeded) {
                    Runtime::shared().recordShaderTranslation({
                        programTag + "-fragmentonly-compat-link-spirv",
                        "link", "", "", linkFragmentHash,
                        linkErrorLog.empty()
                            ? "compileGLSLStagePair failed (no log)"
                            : linkErrorLog,
                        "", false
                    });
                } else {
                    const bool forceRasterArgBuf =
                        spirvNeedsArgumentBuffers(linked.producerSpirv.data(),
                                                linked.producerSpirv.size()) ||
                        spirvNeedsArgumentBuffers(linked.fragmentSpirv.data(),
                                                linked.fragmentSpirv.size());
                    appgl::TranslatorOptions vsOptions;
                    vsOptions.forceArgumentBuffers = forceRasterArgBuf;
                    appgl::TranslatorOptions fsOptions;
                    fsOptions.forceArgumentBuffers = forceRasterArgBuf;
                    ShaderReflection vsRefl, fsRefl;
                    const bool vsOk = translateStage(
                        "vertex", linked.producerSpirv.data(),
                        linked.producerSpirv.size(), vsLinkSource,
                        programObject->vertexMSL, vsRefl, vsOptions);
                    const bool fsOk = translateStage(
                        "fragment", linked.fragmentSpirv.data(),
                        linked.fragmentSpirv.size(), fragmentShader->source,
                        programObject->fragmentMSL, fsRefl, fsOptions);
                    if (vsOk && fsOk) {
                        // GL_EXT_fragment_shading_rate: the vertex stage made
                        // for a fragment-only program writes no primitive
                        // rate; a fragment shader that reads gl_ShadingRateEXT
                        // takes the rate from it all the same.
                        (void)supplyVertexShadingRateForFragment(
                            programObject->vertexMSL, programObject->fragmentMSL);
                        if (!programObject->spirvInterfaceByLocation) {
                            rewriteMslOutputLocationsForFragmentInputs(
                                programObject->vertexMSL, programObject->fragmentMSL);
                        }
                        programObject->vertexReflection = std::move(vsRefl);
                        programObject->fragmentReflection = std::move(fsRefl);
                        programObject->vertexSpirv = std::move(linked.producerSpirv);
                        programObject->vertexSpirvEntryPoint.clear();
                        programObject->vertexSpirvSpecializationConstants.clear();
                        fragmentOnlySyntheticVertexSourceForReflection =
                            vsLinkSource;
                        programObject->hasTranslatedPipeline = true;
                        rasterTranslationOk = true;
                        synthesizedCompatPipeline = true;
                        // Its clip distances are synthesized from the enabled
                        // planes: a disabled plane writes zero already.
                        programObject->vertexClipDistanceSynthesized = true;
                    }
                }
            }
            if (synthesizedCompatPipeline) {
                break;
            }
            ShaderReflection fsRefl;
            appgl::TranslatorOptions fsOptions;
            if (fragmentShader != nullptr) {
                fsOptions.forceArgumentBuffers = spirvNeedsArgumentBuffers(
                    fragmentShader->spirv.data(), fragmentShader->spirv.size());
            }
            const bool fsOk = translateCachedStage(
                "fragment", fragmentShader, programObject->fragmentMSL, fsRefl,
                fsOptions);
            if (fsOk) {
                programObject->fragmentReflection = std::move(fsRefl);
                rasterTranslationOk = true;
            }
            break;
        }
        case ProgramKind::Compute: {
            // Translate compute to MSL + stash on the program object so
            // glDispatchCompute can encode against the cached pipeline.
            //
            // Compute uses a distinct BindingMap: SSBOs at slots [0..16),
            // UBOs at [16..31). This differs from the graphics pipeline
            // map (where slots [0..16) are reserved for VBOs) and lets
            // GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS honestly hit the spec
            // floor of 8 (actually 16). Scoped swap of `bindings` is safe
            // because translateStage captures by reference and compute
            // doesn't share the binding map with any other stage.
            const BindingMap savedBindings = bindings;
            bindings = makeComputeBindingMap();
            std::vector<std::uint32_t> linkedComputeSpirv;
            std::string linkedComputeSource;
            std::string linkedComputeLog;
            const std::uint32_t* computeSpirvData =
                (computeShader != nullptr && !computeShader->spirv.empty())
                    ? computeShader->spirv.data() : nullptr;
            std::size_t computeSpirvWords =
                (computeShader != nullptr) ? computeShader->spirv.size() : 0;
            const std::string* computeSourceForTranslation =
                computeShader != nullptr ? &computeShader->source : nullptr;
            // A compute program must declare its local work size in at
            // least one attached shader, and every declaration must agree.
            // The front end supplies a default size silently, so the
            // sources are checked for every compute program, not only the
            // ones that need a source link; a stage that arrived as a
            // SPIR-V module carries its size in the module and is not
            // checked here.
            bool computeSourcesAvailable = true;
            for (const GLShaderObject* shader : computeShaderObjects) {
                if (shader == nullptr || shader->isSpirvBinary) {
                    computeSourcesAvailable = false;
                }
            }
            bool computeLocalSizeVariable = false;
            if (computeSourcesAvailable &&
                !validateLinkedComputeLocalSizes(
                    computeShaderObjects, linkedComputeLog,
                    &computeLocalSizeVariable)) {
                bindings = savedBindings;
                programObject->linkLog = linkedComputeLog;
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag + "-compute-link", "compute",
                    quickHash(computeShader != nullptr
                        ? computeShader->source : std::string()),
                    linkVertexHash, linkFragmentHash,
                    programObject->linkLog, "", false
                });
                return false;
            }
            if (computeShaderObjects.size() > 1 ||
                computeSpirvData == nullptr || computeSpirvWords == 0) {
                std::vector<std::string> computeSources;
                computeSources.reserve(computeShaderObjects.size());
                int declaredComputeSourceVersion = 0;
                for (const GLShaderObject* shader : computeShaderObjects) {
                    if (shader != nullptr) {
                        const int declared = glslDeclaredSourceVersion(shader->source);
                        declaredComputeSourceVersion = declaredComputeSourceVersion == 0
                            ? declared : std::min(declaredComputeSourceVersion, declared);
                        // Each unit takes the source rewrites a single compute
                        // shader receives at compile time (the compatibility
                        // rewrite lifts a GLSL 3.30 kernel declared under
                        // GL_ARB_compute_shader to 4.20); the raw source never
                        // passed the front end's version gate.
                        CompatShaderRewriteResult rewrite =
                            rewriteCompatShader(shader->source, GL_COMPUTE_SHADER);
                        std::string source =
                            rewrite.didRewrite ? rewrite.source : shader->source;
                        source = rewriteShaderDrawParametersForSpirv(
                            source, GL_COMPUTE_SHADER);
                        source = rewriteUnsizedUniformArrayInitializersForSpirv(source);
                        if (!linkedComputeSource.empty()) {
                            linkedComputeSource += "\n";
                        }
                        linkedComputeSource += source;
                        computeSources.push_back(std::move(source));
                    }
                }
                linkedComputeSpirv = translator.compileGLSLStageProgram(
                    computeSources, GL_COMPUTE_SHADER, 330, &linkedComputeLog,
                    declaredComputeSourceVersion);
                if (linkedComputeSpirv.empty()) {
                    bindings = savedBindings;
                    programObject->linkLog = linkedComputeLog.empty()
                        ? "compute same-stage link failed"
                        : linkedComputeLog;
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag + "-compute-link", "compute",
                        quickHash(linkedComputeSource),
                        linkVertexHash, linkFragmentHash,
                        programObject->linkLog, "", false
                    });
                    return false;
                }
                computeSpirvData = linkedComputeSpirv.data();
                computeSpirvWords = linkedComputeSpirv.size();
                computeSourceForTranslation = &linkedComputeSource;
            }
            // The compute stage's default-block space (GL 4.6 section 7.6)
            // when the count after the uniform locations left it to its
            // linked module: counted on the module the program runs.
            if (stagesCountedOnLinkedModule.count(GL_COMPUTE_SHADER) != 0 &&
                computeShader != nullptr && !computeShader->isSpirvBinary) {
                std::string overLimit = defaultBlockOverLimitLog(
                    GL_COMPUTE_SHADER, computeSpirvData, computeSpirvWords,
                    "linked");
                if (!overLimit.empty()) {
                    bindings = savedBindings;
                    programObject->linkLog = std::move(overLimit);
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag, "link", "", "", "", programObject->linkLog, "", false
                    });
                    restorePriorExecutableForFailedRelink();
                    return false;
                }
            }
            // The compute stage's active samplers against
            // MAX_COMPUTE_TEXTURE_IMAGE_UNITS (GL 4.6 sections 7.11 and
            // 11.1.3.5), counted on the module the program runs; a stage
            // given as a SPIR-V binary is not counted.
            if (computeSpirvData != nullptr && computeSpirvWords > 0 &&
                computeShader != nullptr && !computeShader->isSpirvBinary &&
                impl_->capabilities != nullptr) {
                const std::uint64_t usedSamplers =
                    countActiveSamplerSlots(computeSpirvData, computeSpirvWords);
                GLint computeSamplerLimit = 0;
                if (usedSamplers > 0 &&
                    impl_->capabilities->queryInteger(
                        GL_MAX_COMPUTE_TEXTURE_IMAGE_UNITS, &computeSamplerLimit) &&
                    computeSamplerLimit > 0 &&
                    usedSamplers > static_cast<std::uint64_t>(computeSamplerLimit)) {
                    bindings = savedBindings;
                    programObject->linkLog =
                        "too many active samplers in the compute shader: " +
                        std::to_string(usedSamplers) + " (the stage allows " +
                        std::to_string(computeSamplerLimit) + ")";
                    programObject->linked = false;
                    Runtime::shared().recordShaderTranslation({
                        programTag + "-compute-link", "compute",
                        quickHash(computeShader->source),
                        linkVertexHash, linkFragmentHash,
                        programObject->linkLog, "", false
                    });
                    return false;
                }
            }
            // The workgroup of the linked program holds no more than
            // MAX_COMPUTE_WORK_GROUP_INVOCATIONS invocations, as each compute
            // shader's compile checks (GL 4.6 chapter 19); a size declared
            // only in a shader object without a main of its own, or in a
            // SPIR-V binary, is first known here.
            if (computeSpirvData != nullptr && computeSpirvWords > 0 &&
                impl_->capabilities != nullptr) {
                GLint maxWorkGroupInvocations = 0;
                if (impl_->capabilities->queryInteger(
                        GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS,
                        &maxWorkGroupInvocations) &&
                    maxWorkGroupInvocations > 0) {
                    const ComputeExecutionModes modes =
                        extractComputeModes(computeSpirvData, computeSpirvWords);
                    const std::uint64_t invocations =
                        static_cast<std::uint64_t>(modes.localSizeX) *
                        modes.localSizeY * modes.localSizeZ;
                    if (invocations >
                        static_cast<std::uint64_t>(maxWorkGroupInvocations)) {
                        bindings = savedBindings;
                        programObject->linkLog =
                            "the workgroup size " +
                            std::to_string(modes.localSizeX) + " x " +
                            std::to_string(modes.localSizeY) + " x " +
                            std::to_string(modes.localSizeZ) + " is " +
                            std::to_string(invocations) +
                            " invocations; GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS is " +
                            std::to_string(maxWorkGroupInvocations);
                        programObject->linked = false;
                        Runtime::shared().recordShaderTranslation({
                            programTag, "link", "", "", "",
                            programObject->linkLog, "", false
                        });
                        restorePriorExecutableForFailedRelink();
                        return false;
                    }
                }
            }
            ShaderReflection csRefl;
            const bool csOk = translateStage(
                "compute", computeSpirvData, computeSpirvWords,
                computeSourceForTranslation != nullptr
                    ? *computeSourceForTranslation : std::string(),
                programObject->computeMSL, csRefl);
            bindings = savedBindings;
            if (csOk) {
                programObject->computeReflection = std::move(csRefl);
                // Extract local_size_{x,y,z} so dispatch knows the
                // threads-per-threadgroup dimensions.
                if (computeSpirvData != nullptr && computeSpirvWords > 0) {
                    auto modes = extractComputeModes(computeSpirvData,
                                                     computeSpirvWords);
                    programObject->computeLocalSizeX = modes.localSizeX;
                    programObject->computeLocalSizeY = modes.localSizeY;
                    programObject->computeLocalSizeZ = modes.localSizeZ;
                    programObject->computeDerivativeGroup = modes.derivativeGroup;
                }
                programObject->computeLocalSizeVariable = computeLocalSizeVariable;
                // Build + retain the MTLComputePipelineState. Failures
                // are logged but don't fail linkProgram — the dispatch
                // path will then fall back to the stub (returning true
                // with no GPU work).
                if (impl_->frameGraph != nullptr) {
                    std::string psoError;
                    // Step 7-3 compute follow-up: always request the
                    // MTLFunction too when argbuf is enabled. Released
                    // at relink alongside the PSO. The small retain
                    // cost is only paid under the env gate.
                    void* computeFn = nullptr;
                    const bool useArgBuf =
                        (std::getenv("APPGL_ENABLE_ARGUMENT_BUFFERS") != nullptr);
                    void* pso = impl_->frameGraph->buildComputePipelineState(
                        programObject->computeMSL, &psoError,
                        useArgBuf ? &computeFn : nullptr);
                    if (pso != nullptr) {
                        programObject->metalComputePipelineState = pso;
                        programObject->metalComputeFunction = computeFn;
                        APPGL_LOG(SHADER, @"[GL] linkProgram: compute pipeline built for program=%u "
                              @"localSize=[%u,%u,%u]",
                              program,
                              programObject->computeLocalSizeX,
                              programObject->computeLocalSizeY,
                              programObject->computeLocalSizeZ);
                    } else {
                        Runtime::shared().recordShaderTranslation({
                            programTag + "-compute-pipeline", "compute",
                            quickHash(computeShader ? computeShader->source : std::string()),
                            linkVertexHash, linkFragmentHash,
                            std::string("MTLComputePipelineState build failed: ") + psoError,
                            "", false
                        });
                    }
                }
            }
            break;
        }
        case ProgramKind::VertexGeometryFragment: {
            // Translate VS + FS (they're still usable even without the GS)
            // and attempt GS translation so SPIRV-Cross's reflection at
            // least reports what the geometry stage wants. Then record a
            // diagnostic flagging the emulation gap — Metal has no native
            // geometry-shader concept and our compute-stage emulation
            // lands in a follow-up cycle. BAR can read this record and
            // fall back to its non-geometry path.
            //
            // Phase 8X Group 4d follow-up⁵ — VS+FS still go through the
            // cross-stage-linked path even when a GS is present, because
            // the VS→FS varying interface is what Metal's pipeline-state
            // validator inspects. The GS emulation gap is unaffected.
            const bool canLinkGlslSources =
                vertexShader != nullptr && fragmentShader != nullptr &&
                !vertexShader->isSpirvBinary && !fragmentShader->isSpirvBinary;
            LinkedProgramSpirv linked = canLinkGlslSources
                ? (!hasCompatColorFinalProducerPair
                       ? compileLinkedVsFs(vertexShader, fragmentShader)
                       : LinkedProgramSpirv{})
                : LinkedProgramSpirv{};
            // The pair link is only a location oracle here: the fragment
            // stage is fed by the stage before it, not by the vertex stage,
            // so the stage-to-stage verdicts do not apply. The uniform and
            // buffer block merge does, since a block must match in every
            // stage of the program.
            if (!linked.linkSucceeded && !linked.linkLog.empty() &&
                crossStageBlockMergeIsSpecMismatch(linked.linkLog)) {
                APPGL_LOG(SHADER, @"[GL] linkProgram-fail program=%u reason=cross-stage-spec-mismatch log=%s",
                      program, linked.linkLog.c_str());
                programObject->linkLog = linked.linkLog;
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", linked.linkLog, "", false
                });
                return false;
            }
            const std::uint32_t* vsSpirvData;
            std::size_t vsSpirvWords;
            const std::uint32_t* fsSpirvData;
            std::size_t fsSpirvWords;
            if (linked.linkSucceeded) {
                vsSpirvData = linked.vertexSpirv.data();
                vsSpirvWords = linked.vertexSpirv.size();
                fsSpirvData = linked.fragmentSpirv.data();
                fsSpirvWords = linked.fragmentSpirv.size();
            } else {
                vsSpirvData = vertexShader->spirv.data();
                vsSpirvWords = vertexShader->spirv.size();
                fsSpirvData = fragmentShader->spirv.data();
                fsSpirvWords = fragmentShader->spirv.size();
            }
            // Sprint 17 Day 9+ R13 sub-bank item_5 lines/triangles:
            // extend Path B (`needsCullDistancePrepass`) to GS-present
            // programs. When the VS writes gl_Clip/CullDistance and the
            // GS path doesn't emulate (the `programStoresClipOrCull`
            // stopgap at `GeometryShaderEmulator.cpp:4544` rejects to
            // avoid pixel-coverage gaps in GS-emul cull routing), the
            // legacy translated VS+FS pipeline runs with cull→clip
            // routing siblings driving HW clip — exactly the
            // mixed-sign over-clip case Path B was created to handle.
            // CPU pre-pass on the VS gives spec-correct §14.6.3
            // primitive-level culling for passthrough GS (VS values
            // flow through GS unchanged); non-passthrough GS that
            // modifies cull values is rare and falls outside this gate.
            const bool vsCullPrepassVgf =
                appgl::vsSpirvWritesCullDistance(
                    vsSpirvData, vsSpirvWords,
                    spirvEntryPointNameFor(vertexShader),
                    spirvSpecializationConstantsFor(vertexShader));
            const bool forceRasterArgBufVgf =
                spirvNeedsArgumentBuffers(vsSpirvData, vsSpirvWords) ||
                spirvNeedsArgumentBuffers(fsSpirvData, fsSpirvWords);
            appgl::TranslatorOptions vsOptionsVgf;
            vsOptionsVgf.disableCullDistanceClipRouting = vsCullPrepassVgf;
            vsOptionsVgf.forceArgumentBuffers = forceRasterArgBufVgf;
            appgl::TranslatorOptions fsOptionsVgf;
            fsOptionsVgf.forceArgumentBuffers = forceRasterArgBufVgf;
            applyShaderSpirvOptions(vsOptionsVgf, vertexShader);
            applyShaderSpirvOptions(fsOptionsVgf, fragmentShader);
            ShaderReflection vsRefl, fsRefl, gsRefl;
            const bool vsOk = translateStage(
                "vertex", vsSpirvData, vsSpirvWords, vertexShader->source,
                programObject->vertexMSL, vsRefl, vsOptionsVgf);
            const bool fsOk = translateStage(
                "fragment", fsSpirvData, fsSpirvWords, fragmentShader->source,
                programObject->fragmentMSL, fsRefl, fsOptionsVgf);
            // Sprint 17 Day 9+ R13 sub-bank item_5: commit
            // `needsCullDistancePrepass` for VertexGeometryFragment kind
            // when the VS writes gl_Clip/CullDistance. The drawArrays
            // dispatch site at line ~28344 already gates on `program->
            // needsCullDistancePrepass && program->hasTranslatedPipeline`
            // — both conditions hold here for VS+GS+FS programs whose
            // GS-emul rejects (GS-emul stopgap at GeometryShaderEmulator
            // .cpp:4544). For passthrough GS, VS-only Path B is
            // spec-correct because cull values flow through unchanged.
            programObject->needsCullDistancePrepass = vsCullPrepassVgf;
            std::string unusedGsMSL;
            (void)translateCachedStage("geometry", geometryShader, unusedGsMSL, gsRefl);
            auto reflectStageOnlyVgf = [&](GLShaderObject* shader,
                                           const appgl::TranslatorOptions& options)
                -> ShaderReflection {
                ShaderReflection refl;
                if (shader == nullptr || shader->spirv.empty()) {
                    return refl;
                }
                appgl::TranslatorOptions stageOptions = options;
                stageOptions.fp64EmulationAvailable = fp64EmulationAvailable;
                applyShaderSpirvOptions(stageOptions, shader);
                try {
                    appgl::BindingMap reflectBindings;
                    refl = translator.reflect(shader->spirv.data(),
                                              shader->spirv.size(),
                                              reflectBindings, nullptr,
                                              stageOptions);
                } catch (...) {
                    // Reflection is introspection-only here; leave empty on
                    // failure and preserve the pre-existing link outcome.
                }
                return refl;
            };
            auto reflectionHasResourcesVgf = [](const ShaderReflection& refl) {
                return !refl.vertexInputs.empty() ||
                       !refl.uniformBlocks.empty() ||
                       !refl.storageBuffers.empty() ||
                       !refl.sampledTextures.empty() ||
                       !refl.storageImages.empty();
            };
            if (!reflectionHasResourcesVgf(vsRefl)) {
                ShaderReflection reflectedVs =
                    reflectStageOnlyVgf(vertexShader, vsOptionsVgf);
                if (reflectionHasResourcesVgf(reflectedVs)) {
                    vsRefl = std::move(reflectedVs);
                }
            }
            if (!reflectionHasResourcesVgf(fsRefl)) {
                ShaderReflection reflectedFs =
                    reflectStageOnlyVgf(fragmentShader, fsOptionsVgf);
                if (reflectionHasResourcesVgf(reflectedFs)) {
                    fsRefl = std::move(reflectedFs);
                }
            }
            if (gsRefl.uniformBlocks.empty() &&
                gsRefl.storageBuffers.empty() &&
                gsRefl.sampledTextures.empty() &&
                gsRefl.storageImages.empty()) {
                gsRefl = reflectStageOnlyVgf(geometryShader,
                                             appgl::TranslatorOptions{});
            }
            // Keep the GS reflection so `GL_REFERENCED_BY_GEOMETRY_SHADER`
            // queries on block-scoped resources (uniform blocks, SSBOs,
            // buffer variables) can consult it for usage analysis.
            // SPIRV-Cross's reflection `active` field tells us whether
            // the block is live in the GS body.
            programObject->geometryReflection = gsRefl;
            // CPU GS emulation — step 2 hook. Copy the GS SPIR-V onto
            // the program so it survives shader detach/delete, then ask
            // the emulator whether it can handle this shader. Detection
            // only toggles the flag + topology/max_verts state; no
            // emulation runs here. drawArrays (step 3) branches on
            // programObject->geometryEmulated. See
            // docs/geometry-shader-emulation.md §4.2.
            if (geometryShader != nullptr && !geometryShader->spirv.empty()) {
                programObject->geometrySpirv = geometryShader->spirv;
                // Stash the VS SPIR-V too so the emulator's VS pre-pass
                // (runs on every draw) has a stable copy independent
                // of the shader's lifetime.
                if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                    stashVertexSpirv(vertexShader);
                }
                // Sprint 8 #8 β.3 (CKPT97): for 5-stage programs
                // (VS+TCS+TES+GS+FS) the kind is VertexGeometryFragment
                // — the same branch that handles 3-stage VS+GS+FS. Stash
                // the tess SPIR-V too so detectTessellationEmulatable
                // can run; without this, the tess detector never sees a
                // tess-shader SPIR-V for tess+GS programs and the
                // tess-emul path stays dormant at draw time.
                //
                // CKPT98 fix: also extract TCS execution modes
                // (OutputVertices) so per-invocation TCS run iterates
                // the right count. Without this, tess-emul ran only
                // invocation 0 and slot-1 user-block writes (e.g.
                // out_data[1].tc_position in data_pass_through) stayed
                // zero, surfacing as fail-shape "index [40] expected
                // [1,1,1,1] found [0,0,0,0]" downstream.
                if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                    programObject->tessControlSpirv = tessControlShader->spirv;
                    programObject->tessControlParsedModule.reset();
                    appgl::TranslatorOptions tessReflectOpts;
                    tessReflectOpts.forceTessellation = true;
                    if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                        tessReflectOpts.siblingTesInputSpirv =
                            tessEvalShader->spirv.data();
                        tessReflectOpts.siblingTesInputWordCount =
                            tessEvalShader->spirv.size();
                    }
                    programObject->tessControlReflection =
                        reflectStageOnlyVgf(tessControlShader, tessReflectOpts);
                    auto tcModes = appgl::extractTessellationModes(
                        tessControlShader->spirv.data(),
                        tessControlShader->spirv.size());
                    if (tcModes.outputVertices > 0) {
                        programObject->tessControlOutputVertices =
                            static_cast<GLint>(tcModes.outputVertices);
                    }
                }
                if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                    programObject->tessEvalSpirv = tessEvalShader->spirv;
                    programObject->tessEvalParsedModule.reset();
                    appgl::TranslatorOptions tesReflectOpts;
                    tesReflectOpts.forceTessellation = true;
                    tesReflectOpts.forceTessEvalAsCompute = true;
                    if (tessControlShader != nullptr &&
                        !tessControlShader->spirv.empty()) {
                        tesReflectOpts.siblingTcsOutputSpirv =
                            tessControlShader->spirv.data();
                        tesReflectOpts.siblingTcsOutputWordCount =
                            tessControlShader->spirv.size();
                        auto tcModes = appgl::extractTessellationModes(
                            tessControlShader->spirv.data(),
                            tessControlShader->spirv.size());
                        tesReflectOpts.tesePatchVertices = tcModes.outputVertices;
                    }
                    programObject->tessEvalAsComputeReflection =
                        reflectStageOnlyVgf(tessEvalShader, tesReflectOpts);
                    auto teModes = appgl::extractTessellationModes(
                        tessEvalShader->spirv.data(),
                        tessEvalShader->spirv.size());
                    if (teModes.genMode != 0) {
                        programObject->tessGenMode = teModes.genMode;
                    }
                    if (teModes.genSpacing != 0) {
                        programObject->tessGenSpacing = teModes.genSpacing;
                    }
                    if (teModes.genVertexOrder != 0) {
                        programObject->tessGenVertexOrder = teModes.genVertexOrder;
                    }
                    programObject->tessGenPointMode =
                        teModes.pointMode ? GL_TRUE : GL_FALSE;
                }
                (void)appgl::detectGeometryEmulatable(*programObject);
                if (programObject->hasTessellation) {
                    (void)appgl::detectTessellationEmulatable(*programObject);
                }
            }
            const bool meshGsEnabled =
                appgl::appglEnvEnabledDefaultOff("APPGL_ENABLE_MESH_GS");
            // Sprint 3 [metal-mesh-GS]: try the Metal mesh shader path
            // for GS programs whose shape fits the SPIRV-Cross
            // GS-as-mesh patch's MVP coverage. Default-off
            // APPGL_ENABLE_MESH_GS keeps this embryonic path inert until
            // it is promoted; with the flag off, the CPU GS path owns
            // correctness. Gate is a 4-way
            // conjunction:
            //   (0) APPGL_ENABLE_MESH_GS is explicitly enabled
            //   (a) device supports mesh shaders
            //       (`MTLGPUFamilyMetal3` + `MTLGPUFamilyApple7`)
            //   (b) GS shape is mesh-MVP-supported (triangle/line/point
            //       output, no adjacency input, max_vertices ≤ 3,
            //       no streams)
            //   (c) GS SPIR-V successfully translates with
            //       `forceGeometryShaderAsMesh = true`
            // When all four hold, set metalGSTier = MeshShader and
            // stash the emitted MSL for later PSO build. Otherwise
            // fall back to the existing CPU GS interpreter
            // classification (`geometryEmulated`).
            auto synthesizeMeshSampledReflection =
                [&](appgl::ShaderReflection& reflection,
                    const std::string& meshMSL) {
                    if (!reflection.sampledTextures.empty() ||
                        geometryShader == nullptr ||
                        geometryShader->spirv.empty()) {
                        return;
                    }
                    auto isSamplerUniformType = [](GLenum type) {
                        switch (type) {
                            case GL_SAMPLER_1D:
                            case GL_INT_SAMPLER_1D:
                            case GL_UNSIGNED_INT_SAMPLER_1D:
                            case GL_SAMPLER_1D_SHADOW:
                            case GL_SAMPLER_2D:
                            case GL_INT_SAMPLER_2D:
                            case GL_UNSIGNED_INT_SAMPLER_2D:
                            case GL_SAMPLER_2D_SHADOW:
                            case GL_SAMPLER_3D:
                            case GL_INT_SAMPLER_3D:
                            case GL_UNSIGNED_INT_SAMPLER_3D:
                            case GL_SAMPLER_CUBE:
                            case GL_INT_SAMPLER_CUBE:
                            case GL_UNSIGNED_INT_SAMPLER_CUBE:
                            case GL_SAMPLER_CUBE_SHADOW:
                            case GL_SAMPLER_1D_ARRAY:
                            case GL_INT_SAMPLER_1D_ARRAY:
                            case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY:
                            case GL_SAMPLER_1D_ARRAY_SHADOW:
                            case GL_SAMPLER_2D_ARRAY:
                            case GL_INT_SAMPLER_2D_ARRAY:
                            case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
                            case GL_SAMPLER_2D_ARRAY_SHADOW:
                            case GL_SAMPLER_CUBE_MAP_ARRAY:
                            case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
                            case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
                            case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                            case GL_SAMPLER_2D_RECT:
                            case GL_INT_SAMPLER_2D_RECT:
                            case GL_UNSIGNED_INT_SAMPLER_2D_RECT:
                            case GL_SAMPLER_2D_RECT_SHADOW:
                            case GL_SAMPLER_BUFFER:
                            case GL_INT_SAMPLER_BUFFER:
                            case GL_UNSIGNED_INT_SAMPLER_BUFFER:
                            case GL_SAMPLER_2D_MULTISAMPLE:
                            case GL_INT_SAMPLER_2D_MULTISAMPLE:
                            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
                            case GL_SAMPLER_2D_MULTISAMPLE_ARRAY:
                            case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                                return true;
                            default:
                                return false;
                        }
                    };
                    auto stripAppGLPrefix = [](std::string name) {
                        constexpr const char* kAppglPrefix = "_appgl_";
                        constexpr std::size_t kAppglPrefixLen = 7;
                        if (name.compare(0, kAppglPrefixLen, kAppglPrefix) == 0) {
                            name = name.substr(kAppglPrefixLen);
                        }
                        return name;
                    };
                    auto findTextureSlot = [&](const std::string& name,
                                               std::uint32_t fallback) {
                        auto isIdentChar = [](char c) {
                            return c == '_' ||
                                (c >= '0' && c <= '9') ||
                                (c >= 'A' && c <= 'Z') ||
                                (c >= 'a' && c <= 'z');
                        };
                        std::size_t pos = 0;
                        const std::string attrNeedle = "[[texture(";
                        while ((pos = meshMSL.find(name, pos)) != std::string::npos) {
                            const std::size_t end = pos + name.size();
                            const bool leftOk = pos == 0 ||
                                !isIdentChar(meshMSL[pos - 1]);
                            const bool rightOk = end >= meshMSL.size() ||
                                !isIdentChar(meshMSL[end]);
                            if (leftOk && rightOk) {
                                const std::size_t attr =
                                    meshMSL.find(attrNeedle, end);
                                const std::size_t stop =
                                    meshMSL.find_first_of(",)", end);
                                if (attr != std::string::npos &&
                                    (stop == std::string::npos || attr < stop)) {
                                    const std::size_t valueStart =
                                        attr + attrNeedle.size();
                                    const std::size_t valueEnd =
                                        meshMSL.find(")]]", valueStart);
                                    if (valueEnd != std::string::npos) {
                                        try {
                                            return static_cast<std::uint32_t>(
                                                std::stoul(meshMSL.substr(
                                                    valueStart,
                                                    valueEnd - valueStart)));
                                        } catch (...) {
                                            return fallback;
                                        }
                                    }
                                }
                            }
                            pos = end;
                        }
                        return fallback;
                    };
                    auto collectTextureSlots = [&]() {
                        std::vector<std::uint32_t> slots;
                        const std::string attrNeedle = "[[texture(";
                        std::size_t pos = 0;
                        while ((pos = meshMSL.find(attrNeedle, pos)) != std::string::npos) {
                            const std::size_t valueStart =
                                pos + attrNeedle.size();
                            const std::size_t valueEnd =
                                meshMSL.find(")]]", valueStart);
                            if (valueEnd == std::string::npos) {
                                break;
                            }
                            try {
                                slots.push_back(static_cast<std::uint32_t>(
                                    std::stoul(meshMSL.substr(
                                        valueStart, valueEnd - valueStart))));
                            } catch (...) {
                            }
                            pos = valueEnd + 3;
                        }
                        return slots;
                    };
                    auto appendBindingIfMissing =
                        [&](const GLProgramUniformInfo& uniformInfo,
                            std::uint32_t metalSlot) {
                            for (const auto& existing : reflection.sampledTextures) {
                                if (existing.name == uniformInfo.name) {
                                    return;
                                }
                            }
                            appgl::ShaderReflection::ResourceBinding binding;
                            binding.name = uniformInfo.name;
                            binding.glBinding = uniformInfo.explicitBinding >= 0
                                ? static_cast<GLuint>(uniformInfo.explicitBinding)
                                : 0u;
                            binding.metalBinding = metalSlot;
                            reflection.sampledTextures.push_back(std::move(binding));
                        };

                    const auto vars = appgl::collectSamplerVarsFromSpirv(
                        geometryShader->spirv.data(),
                        geometryShader->spirv.size());
                    for (const auto& var : vars) {
                        const std::string lookupName =
                            stripAppGLPrefix(var.name);
                        const GLProgramUniformInfo* uniformInfo = nullptr;
                        for (const auto& uniform : programObject->uniforms) {
                            if (uniform.name == lookupName &&
                                isSamplerUniformType(uniform.type)) {
                                uniformInfo = &uniform;
                                break;
                            }
                        }
                        if (uniformInfo == nullptr) {
                            continue;
                        }
                        appgl::ShaderReflection::ResourceBinding binding;
                        binding.name = lookupName;
                        binding.glBinding = uniformInfo->explicitBinding >= 0
                            ? static_cast<GLuint>(uniformInfo->explicitBinding)
                            : 0u;
                        binding.metalBinding =
                            findTextureSlot(var.name, binding.glBinding);
                        reflection.sampledTextures.push_back(std::move(binding));
                    }
                    if (reflection.sampledTextures.empty()) {
                        const auto textureSlots = collectTextureSlots();
                        if (!textureSlots.empty()) {
                            std::size_t slotIndex = 0;
                            for (const auto& uniform : programObject->uniforms) {
                                if (!isSamplerUniformType(uniform.type)) {
                                    continue;
                                }
                                if (slotIndex >= textureSlots.size()) {
                                    break;
                                }
                                const std::uint32_t fallbackSlot =
                                    textureSlots[slotIndex++];
                                appendBindingIfMissing(
                                    uniform,
                                    findTextureSlot(uniform.name, fallbackSlot));
                            }
                        }
                    }
                };
            if (meshGsEnabled &&
                geometryShader != nullptr && !geometryShader->spirv.empty() &&
                !programObject->geometryEmulated &&
                impl_->capabilities != nullptr &&
                impl_->capabilities->meshShaderSupported()) {
                // Shape gate: input topology, output topology,
                // max_vertices. detectGeometryEmulatable already
                // populated these fields on the program object.
                const bool inputOK =
                    programObject->gsInputTopology == GL_POINTS ||
                    programObject->gsInputTopology == GL_LINES ||
                    programObject->gsInputTopology == GL_TRIANGLES;
                // Adjacency variants are deferred per the SPIRV-Cross
                // patch's deferred-work list. CPU interpreter handles
                // them; selective routing keeps adjacency on CPU.
                const bool outputOK =
                    programObject->gsOutputTopology == GL_TRIANGLE_STRIP ||
                    programObject->gsOutputTopology == GL_LINE_STRIP ||
                    programObject->gsOutputTopology == GL_POINTS;
                // CKPT20 [Sprint 3 close]: gate widened from ≤3 to ≤4
                // to activate Path I (interface-block GS input
                // member population, fork 2a85276) on
                // `nonarray_input.nonarray_input` (max_vertices=4).
                // CKPT20 cluster verification: gate ≤4 preserves the
                // 121/136 default-on invariant with 0 regressions
                // (nonarray_input was already passing via legacy CPU
                // emul; now routes through mesh path with Path I
                // unblocking the interface-block input flow). The
                // layered_rendering family (max_vertices ≥ 16) +
                // `blending_support` (max=64) still fail at the
                // per-layer rasterization layer — separate gap class
                // carried forward to Sprint 4. Gate ≥5 is deferred
                // pending that cluster's diagnosis.
                const bool maxVerticesOK = programObject->gsMaxVertices <= 4u;
                const bool shapeOK = inputOK && outputOK && maxVerticesOK;
                if (shapeOK) {
                    appgl::TranslatorOptions gsMeshOpts;
                    gsMeshOpts.forceGeometryShaderAsMesh = true;
                    applyShaderSpirvOptions(gsMeshOpts, geometryShader);
                    appgl::ShaderReflection meshGsRefl;
                    std::string meshGsMSL;
                    const bool meshOk = translateStage(
                        "geometry-as-mesh",
                        geometryShader->spirv.data(),
                        geometryShader->spirv.size(),
                        geometryShader->source,
                        meshGsMSL, meshGsRefl, gsMeshOpts);
                    if (meshOk && !meshGsMSL.empty()) {
                        synthesizeMeshSampledReflection(meshGsRefl, meshGsMSL);
                        programObject->geometryShaderAsMeshMSL = std::move(meshGsMSL);
                        if (!meshGsRefl.sampledTextures.empty() ||
                            !meshGsRefl.storageImages.empty() ||
                            !meshGsRefl.uniformBlocks.empty() ||
                            !meshGsRefl.storageBuffers.empty()) {
                            programObject->geometryReflection = std::move(meshGsRefl);
                        }
                        programObject->metalGSTier =
                            GLProgramObject::MetalGSTier::MeshShader;
                    }
                }
            }
            // Sprint 3 Phase 2 [metal-mesh-GS]: link-time PSO build.
            // When tier=MeshShader, prepare the two pieces the draw-time
            // encoder needs:
            //   (1) VS-as-compute PSO — VS source re-translated with
            //       `vertex_for_tessellation + capture_output_to_buffer`
            //       so the per-vertex outputs land in a buffer the mesh
            //       function reads at [[buffer(22)]] (Path A's
            //       `spvVsOutputs`, ec354aa). Mirrors Phase-3 metal-tess
            //       VS-compute path; reuses `forceVertexForTessellation`.
            //   (2) Mesh function — the `geometryShaderAsMeshMSL`
            //       compiled to a retained `id<MTLFunction>`. The render
            //       PSO itself is FBO-format-keyed and built lazily at
            //       draw time.
            // Either (1) or (2) failing demotes tier back to None so the
            // CPU-interpreter fallback below picks the program up. Programs
            // whose VS uses [[stage_in]] would fail (1) here and fall back
            // — same handleability gate as the tess path. The 6 MVP
            // conversion targets are simple gl_VertexID-only VSes, well
            // inside this gate.
            if (programObject->metalGSTier ==
                    GLProgramObject::MetalGSTier::MeshShader &&
                impl_->frameGraph != nullptr) {
                bool meshLinkOk = true;
                // (1) VS-as-compute translation + PSO build.
                if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                    auto annotateMeshVsComputeInputs =
                        [](std::string& msl,
                           const appgl::ShaderReflection& reflection) {
                            const std::size_t structPos =
                                msl.find("struct main0_in");
                            if (structPos == std::string::npos) {
                                return;
                            }
                            const std::size_t bodyStart =
                                msl.find('{', structPos);
                            std::size_t bodyEnd = msl.find("};", bodyStart);
                            if (bodyStart == std::string::npos ||
                                bodyEnd == std::string::npos) {
                                return;
                            }
                            auto isIdentChar = [](char c) {
                                return c == '_' ||
                                    (c >= '0' && c <= '9') ||
                                    (c >= 'A' && c <= 'Z') ||
                                    (c >= 'a' && c <= 'z');
                            };
                            for (const auto& input : reflection.vertexInputs) {
                                if (input.name.empty()) {
                                    continue;
                                }
                                std::size_t pos = bodyStart;
                                while ((pos = msl.find(input.name, pos)) !=
                                       std::string::npos && pos < bodyEnd) {
                                    const std::size_t end =
                                        pos + input.name.size();
                                    const bool leftOk = pos == 0 ||
                                        !isIdentChar(msl[pos - 1]);
                                    const bool rightOk = end >= msl.size() ||
                                        !isIdentChar(msl[end]);
                                    if (!leftOk || !rightOk) {
                                        pos = end;
                                        continue;
                                    }
                                    const std::size_t semi =
                                        msl.find(';', end);
                                    if (semi == std::string::npos ||
                                        semi >= bodyEnd) {
                                        break;
                                    }
                                    const std::size_t existing =
                                        msl.find("[[attribute(", end);
                                    if (existing == std::string::npos ||
                                        existing > semi) {
                                        const std::string attr =
                                            " [[attribute(" +
                                            std::to_string(input.location) +
                                            ")]]";
                                        msl.insert(semi, attr);
                                        bodyEnd += attr.size();
                                    }
                                    break;
                                }
                            }
                        };
                    appgl::TranslatorOptions vsComputeOpts;
                    vsComputeOpts.forceVertexForTessellation = true;
                    // Path G [Checkpoint 15, fork f19ce45]: ACTUAL fix
                    // for the VS-as-compute kernel-doesn't-execute
                    // symptom. Apple's [[grid_size]] returns (0,0,0)
                    // on Apple Silicon — bounds check fires
                    // universally, all threads early-return.
                    // [[threads_per_grid]] returns the dispatched
                    // size correctly. Path E/E++/E+++ flags
                    // (barrier/volatile/atomic) preserved in the
                    // TranslatorOptions struct as historical
                    // record + optional defense-in-depth, but kept
                    // OFF here — Path G alone is sufficient.
                    vsComputeOpts.forceThreadsPerGridForStageInputSize = true;
                    applyShaderSpirvOptions(vsComputeOpts, vertexShader);
                    appgl::ShaderReflection vsComputeRefl;
                    std::string vsComputeMSL;
                    const bool vsTrOk = translateStage(
                        "vertex-as-compute-for-mesh",
                        vertexShader->spirv.data(),
                        vertexShader->spirv.size(),
                        vertexShader->source,
                        vsComputeMSL, vsComputeRefl, vsComputeOpts);
                    if (vsTrOk && !vsComputeMSL.empty()) {
                        annotateMeshVsComputeInputs(vsComputeMSL, vsRefl);
                        programObject->metalGSVsComputeMSL = vsComputeMSL;
                        std::string vsPsoErr;
                        void* vsPSO = impl_->frameGraph
                            ->buildComputePipelineState(vsComputeMSL,
                                                         &vsPsoErr,
                                                         nullptr);
                        if (vsPSO != nullptr) {
                            programObject->metalGSVsComputePipelineState = vsPSO;
                        } else if (vsPsoErr.find("stage_in") != std::string::npos) {
                            programObject->metalGSVsComputeNeedsDescriptor = true;
                        } else {
                            if (std::getenv("APPGL_TRACE_MESH_GS") != nullptr) {
                                std::fprintf(stderr,
                                    "[MESH_GS] link VS-compute PSO failed: %s\n",
                                    vsPsoErr.c_str());
                            }
                            meshLinkOk = false;
                        }
                    } else {
                        if (std::getenv("APPGL_TRACE_MESH_GS") != nullptr) {
                            std::fprintf(stderr,
                                "[MESH_GS] vertex-as-compute translation failed\n");
                        }
                        meshLinkOk = false;
                    }
                } else {
                    if (std::getenv("APPGL_TRACE_MESH_GS") != nullptr) {
                        std::fprintf(stderr,
                            "[MESH_GS] missing vertex shader SPIR-V for mesh link\n");
                    }
                    meshLinkOk = false;
                }
                // (2) Compile mesh function + FS function.
                if (meshLinkOk) {
                    std::string meshFnErr;
                    void* meshFn = impl_->frameGraph
                        ->compileMSLFunction(
                            programObject->geometryShaderAsMeshMSL,
                            &meshFnErr);
                    if (meshFn != nullptr) {
                        programObject->metalGSMeshFunction = meshFn;
                    } else {
                        if (std::getenv("APPGL_TRACE_MESH_GS") != nullptr) {
                            std::fprintf(stderr,
                                "[MESH_GS] mesh function compile failed: %s\n",
                                meshFnErr.c_str());
                        }
                        meshLinkOk = false;
                    }
                }
                if (meshLinkOk && !programObject->fragmentMSL.empty()) {
                    std::string fsFnErr;
                    void* fsFn = impl_->frameGraph
                        ->compileMSLFunction(
                            programObject->fragmentMSL, &fsFnErr);
                    if (fsFn != nullptr) {
                        programObject->metalGSFragmentFunction = fsFn;
                    } else {
                        if (std::getenv("APPGL_TRACE_MESH_GS") != nullptr) {
                            std::fprintf(stderr,
                                "[MESH_GS] mesh fragment function compile failed: %s\n",
                                fsFnErr.c_str());
                        }
                        meshLinkOk = false;
                    }
                }
                // Demote on any failure so the CPU-interpreter fallback
                // picks the program up below.
                if (!meshLinkOk) {
                    programObject->metalGSTier =
                        GLProgramObject::MetalGSTier::None;
                }
            }
            if (programObject->metalGSTier == GLProgramObject::MetalGSTier::None &&
                programObject->geometryEmulated) {
                programObject->metalGSTier =
                    GLProgramObject::MetalGSTier::CPUInterpreter;
            }
            // Record the emulation outcome after the per-stage records
            // so BAR / trace logs see: [vertex:ok][fragment:ok][geometry:ok][gap-or-cpu-emulation].
            if (programObject->geometryEmulated) {
                Runtime::shared().recordShaderTranslation({
                    programTag + "-geometry-cpu-emulation", "geometry",
                    quickHash(geometryShader->source),
                    linkVertexHash, linkFragmentHash,
                    "geometry shader will run on the CPU emulator "
                    "(constant_expressions GS subset); drawArrays routes "
                    "expanded vertices through a synthesised pass-through VS",
                    "", true
                });
            } else {
                const std::string gsEmulDiagnostic =
                    programObject->geometryEmulationDiagnostic.empty()
                        ? "unsupported opcode, topology, or execution mode"
                        : programObject->geometryEmulationDiagnostic;
                programObject->linkLog +=
                    "\n[geometry-emul] rejected: " + gsEmulDiagnostic;
                Runtime::shared().recordShaderTranslation({
                    programTag + "-geometry-emulation", "geometry",
                    quickHash(geometryShader->source),
                    linkVertexHash, linkFragmentHash,
                    "geometry shader outside the CPU-emulator's supported "
                    "SPIR-V subset; raster draws will be fail-loud instead "
                    "of falling back to VS+FS-only. Reason: " +
                        gsEmulDiagnostic,
                    "", false
                });
            }
            if (vsOk && fsOk) {
                programObject->hasTranslatedPipeline = true;
                rasterTranslationOk = true;
            }
            if (reflectionHasResourcesVgf(vsRefl)) {
                programObject->vertexReflection = std::move(vsRefl);
            }
            if (reflectionHasResourcesVgf(fsRefl)) {
                programObject->fragmentReflection = std::move(fsRefl);
            }
            break;
        }
        case ProgramKind::VertexGeometry: {
            // Sprint 15 Day 18 (CKPT191) — VS+GS no-FS combination. Mirrors
            // the VertexGeometryFragment branch's GS detection / emulation
            // setup but skips fragment translation entirely. The draw-time
            // pipeline path already handles `hasFragmentStage = false +
            // rasterizerDiscard = true` for VertexOnly tests; we reuse the
            // same nil-fragmentFunction + rasterizationEnabled=NO Metal
            // pipeline configuration. CTS targets:
            // shader_image_load_store.basic-allTargets-{loadStoreGS, atomicGS,
            // loadStoreVS, atomicVS} (the GS variants build VS+GS only with
            // image writes in the GS body; the VS variants don't reach this
            // case). Prior characterization at CKPT164 §3 estimated this as
            // multi-day infrastructure; the surgical scope ended up tractable
            // because VertexOnly already wired the no-FS pipeline path.
            ShaderReflection vsRefl, gsRefl;
            appgl::TranslatorOptions vsOptionsVg;
            if (vertexShader != nullptr) {
                vsOptionsVg.forceArgumentBuffers = spirvNeedsArgumentBuffers(
                    vertexShader->spirv.data(), vertexShader->spirv.size());
            }
            const bool vsOk = translateCachedStage(
                "vertex", vertexShader, programObject->vertexMSL, vsRefl,
                vsOptionsVg);
            std::string unusedGsMSL;
            (void)translateCachedStage("geometry", geometryShader, unusedGsMSL, gsRefl);
            programObject->geometryReflection = gsRefl;
            // CPU GS emulation hookup — copy GS SPIR-V onto the program
            // (survives shader detach/delete) and let the emulator decide
            // whether it can handle this shader. Mirrors VertexGeometryFragment.
            if (geometryShader != nullptr && !geometryShader->spirv.empty()) {
                programObject->geometrySpirv = geometryShader->spirv;
                if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                    stashVertexSpirv(vertexShader);
                }
                (void)appgl::detectGeometryEmulatable(*programObject);
            }
            // No mesh-shader path here: SILS GS targets need CPU emulation
            // for image opcodes; the mesh path doesn't gate on FS but the
            // SILS shape (image writes from GS body) lives entirely in the
            // CPU interpreter.
            if (programObject->metalGSTier == GLProgramObject::MetalGSTier::None &&
                programObject->geometryEmulated) {
                programObject->metalGSTier =
                    GLProgramObject::MetalGSTier::CPUInterpreter;
            }
            if (programObject->geometryEmulated) {
                Runtime::shared().recordShaderTranslation({
                    programTag + "-geometry-cpu-emulation-no-fs", "geometry",
                    quickHash(geometryShader->source),
                    linkVertexHash, "",
                    "VS+GS-no-FS program (CKPT191): geometry shader runs on "
                    "the CPU emulator; pipeline fragmentFunction = nil + "
                    "rasterizationEnabled = NO at draw time",
                    "", true
                });
            }
            if (vsOk) {
                programObject->vertexReflection = std::move(vsRefl);
                // Empty fragmentMSL signals the no-FS pipeline path. The
                // draw-time encoder treats this as legitimate when
                // rasterizerDiscard is set (matches VertexOnly behaviour).
                programObject->fragmentMSL.clear();
                programObject->hasTranslatedPipeline = true;
                rasterTranslationOk = true;
            }
            break;
        }
        case ProgramKind::VertexTessellationGeometry: {
            ShaderReflection vsRefl, gsRefl;
            appgl::TranslatorOptions vsOptionsVtg;
            if (vertexShader != nullptr) {
                vsOptionsVtg.forceArgumentBuffers = spirvNeedsArgumentBuffers(
                    vertexShader->spirv.data(), vertexShader->spirv.size());
            }
            const bool vsOk = translateCachedStage(
                "vertex", vertexShader, programObject->vertexMSL, vsRefl,
                vsOptionsVtg);

            std::string unusedGsMSL;
            (void)translateCachedStage("geometry", geometryShader,
                                       unusedGsMSL, gsRefl);
            programObject->geometryReflection = gsRefl;

            auto reflectOnly = [&](GLShaderObject* shader,
                                   const appgl::TranslatorOptions& options)
                -> ShaderReflection {
                ShaderReflection refl;
                if (shader == nullptr || shader->spirv.empty()) {
                    return refl;
                }
                appgl::TranslatorOptions stageOptions = options;
                stageOptions.fp64EmulationAvailable = fp64EmulationAvailable;
                applyShaderSpirvOptions(stageOptions, shader);
                try {
                    refl = translator.reflect(shader->spirv.data(),
                                              shader->spirv.size(),
                                              bindings, nullptr,
                                              stageOptions);
                } catch (...) {
                    // CPU emulation can still run with empty reflection;
                    // buildStorageImageMap has a uniform-scanner fallback.
                }
                return refl;
            };

            if (geometryShader != nullptr && !geometryShader->spirv.empty() &&
                programObject->geometryReflection.storageImages.empty() &&
                programObject->geometryReflection.sampledTextures.empty() &&
                programObject->geometryReflection.uniformBlocks.empty()) {
                programObject->geometryReflection =
                    reflectOnly(geometryShader, appgl::TranslatorOptions{});
            }

            appgl::TranslatorOptions tessOpts;
            tessOpts.forceTessellation = true;
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                tessOpts.siblingTesInputSpirv = tessEvalShader->spirv.data();
                tessOpts.siblingTesInputWordCount = tessEvalShader->spirv.size();
            }
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                tessOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                tessOpts.siblingTcsOutputWordCount = tessControlShader->spirv.size();
            }
            programObject->tessControlReflection =
                reflectOnly(tessControlShader, tessOpts);

            appgl::TranslatorOptions tesComputeOpts;
            tesComputeOpts.forceTessellation = true;
            tesComputeOpts.forceTessEvalAsCompute = true;
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                tesComputeOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                tesComputeOpts.siblingTcsOutputWordCount = tessControlShader->spirv.size();
                auto tcModes = extractTessellationModes(
                    tessControlShader->spirv.data(),
                    tessControlShader->spirv.size());
                programObject->tessControlOutputVertices =
                    static_cast<GLint>(tcModes.outputVertices);
                tesComputeOpts.tesePatchVertices = tcModes.outputVertices;
            }
            programObject->tessEvalAsComputeReflection =
                reflectOnly(tessEvalShader, tesComputeOpts);

            programObject->hasTessellation = true;
            if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                stashVertexSpirv(vertexShader);
            }
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                programObject->tessControlSpirv = tessControlShader->spirv;
                programObject->tessControlParsedModule.reset();
            }
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                programObject->tessEvalSpirv = tessEvalShader->spirv;
                programObject->tessEvalParsedModule.reset();
                auto teModes = extractTessellationModes(
                    tessEvalShader->spirv.data(),
                    tessEvalShader->spirv.size());
                programObject->tessGenMode = teModes.genMode;
                programObject->tessGenSpacing = teModes.genSpacing;
                programObject->tessGenVertexOrder = teModes.genVertexOrder;
                programObject->tessGenPointMode = teModes.pointMode ? GL_TRUE : GL_FALSE;
            }
            if (geometryShader != nullptr && !geometryShader->spirv.empty()) {
                programObject->geometrySpirv = geometryShader->spirv;
                (void)appgl::detectGeometryEmulatable(*programObject);
            }
            (void)appgl::detectTessellationEmulatable(*programObject);
            if (programObject->metalGSTier == GLProgramObject::MetalGSTier::None &&
                programObject->geometryEmulated) {
                programObject->metalGSTier =
                    GLProgramObject::MetalGSTier::CPUInterpreter;
            }
            if (vsOk) {
                programObject->vertexReflection = std::move(vsRefl);
                programObject->fragmentMSL.clear();
                programObject->hasTranslatedPipeline = true;
                rasterTranslationOk = true;
            }
            break;
        }
        case ProgramKind::VertexTessellation: {
            ShaderReflection vsRefl;
            appgl::TranslatorOptions vsOptionsVt;
            if (vertexShader != nullptr) {
                vsOptionsVt.forceArgumentBuffers = spirvNeedsArgumentBuffers(
                    vertexShader->spirv.data(), vertexShader->spirv.size());
            }
            const bool vsOk = translateCachedStage(
                "vertex", vertexShader, programObject->vertexMSL, vsRefl,
                vsOptionsVt);

            auto reflectOnlyTess = [&](GLShaderObject* shader,
                                       const appgl::TranslatorOptions& options)
                -> ShaderReflection {
                ShaderReflection refl;
                if (shader == nullptr || shader->spirv.empty()) {
                    return refl;
                }
                appgl::TranslatorOptions stageOptions = options;
                stageOptions.fp64EmulationAvailable = fp64EmulationAvailable;
                applyShaderSpirvOptions(stageOptions, shader);
                try {
                    refl = translator.reflect(shader->spirv.data(),
                                              shader->spirv.size(),
                                              bindings, nullptr,
                                              stageOptions);
                } catch (...) {
                    // CPU tessellation can still run with empty reflection;
                    // image resolution has a uniform-scanner fallback.
                }
                return refl;
            };
            auto reflectionHasResources = [](const ShaderReflection& refl) {
                return !refl.uniformBlocks.empty() ||
                       !refl.storageBuffers.empty() ||
                       !refl.sampledTextures.empty() ||
                       !refl.storageImages.empty();
            };

            appgl::TranslatorOptions tessOpts;
            tessOpts.forceTessellation = true;
            tessOpts.useFullPrecisionTessLevelBuffer = true;
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                tessOpts.siblingTesInputSpirv = tessEvalShader->spirv.data();
                tessOpts.siblingTesInputWordCount = tessEvalShader->spirv.size();
            }
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                tessOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                tessOpts.siblingTcsOutputWordCount = tessControlShader->spirv.size();
                auto tcModes = extractTessellationModes(
                    tessControlShader->spirv.data(),
                    tessControlShader->spirv.size());
                programObject->tessControlOutputVertices =
                    static_cast<GLint>(tcModes.outputVertices);
                tessOpts.tesePatchVertices = tcModes.outputVertices;
            }
            if (tessControlShader != nullptr) {
                ShaderReflection tcRefl;
                (void)translateCachedStage("tess-control", tessControlShader,
                                           programObject->tessControlMSL, tcRefl,
                                           tessOpts);
                if (!reflectionHasResources(tcRefl)) {
                    tcRefl = reflectOnlyTess(tessControlShader, tessOpts);
                }
                programObject->tessControlReflection = tcRefl;
            }

            appgl::TranslatorOptions tesComputeOpts;
            tesComputeOpts.forceTessellation = true;
            tesComputeOpts.forceTessEvalAsCompute = true;
            tesComputeOpts.tesePatchVertices = tessOpts.tesePatchVertices;
            tesComputeOpts.useFullPrecisionTessLevelBuffer = true;
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                tesComputeOpts.siblingTcsOutputSpirv =
                    tessControlShader->spirv.data();
                tesComputeOpts.siblingTcsOutputWordCount =
                    tessControlShader->spirv.size();
            }
            ShaderReflection teRefl;
            (void)translateCachedStage("tess-eval-as-compute", tessEvalShader,
                                       programObject->tessEvalAsComputeMSL,
                                       teRefl, tesComputeOpts);
            if (!reflectionHasResources(teRefl)) {
                teRefl = reflectOnlyTess(tessEvalShader, tesComputeOpts);
            }
            programObject->tessEvalAsComputeReflection = teRefl;

            programObject->hasTessellation = true;
            if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                stashVertexSpirv(vertexShader);
            }
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                programObject->tessControlSpirv = tessControlShader->spirv;
                programObject->tessControlParsedModule.reset();
            }
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                programObject->tessEvalSpirv = tessEvalShader->spirv;
                programObject->tessEvalParsedModule.reset();
                auto teModes = extractTessellationModes(
                    tessEvalShader->spirv.data(),
                    tessEvalShader->spirv.size());
                programObject->tessGenMode = teModes.genMode;
                programObject->tessGenSpacing = teModes.genSpacing;
                programObject->tessGenVertexOrder = teModes.genVertexOrder;
                programObject->tessGenPointMode =
                    teModes.pointMode ? GL_TRUE : GL_FALSE;
            }
            (void)appgl::detectTessellationEmulatable(*programObject);
            if (vsOk) {
                programObject->vertexReflection = std::move(vsRefl);
                programObject->fragmentMSL.clear();
                programObject->hasTranslatedPipeline = true;
                rasterTranslationOk = true;
            }
            break;
        }
        case ProgramKind::VertexTessellationFragment: {
            // Same story as geometry: translate VS + FS and record a
            // diagnostic for the tess stages. Metal's tessellation model
            // is incompatible with GL's, so proper routing lands later.
            //
            // Phase 8X Group 4d follow-up⁵ — VS+FS use the cross-stage
            // linked path here too, for the same reason as VGF above.
            const bool canLinkGlslSources =
                vertexShader != nullptr && fragmentShader != nullptr &&
                !vertexShader->isSpirvBinary && !fragmentShader->isSpirvBinary;
            LinkedProgramSpirv linked = canLinkGlslSources
                ? (!hasCompatColorFinalProducerPair
                       ? compileLinkedVsFs(vertexShader, fragmentShader)
                       : LinkedProgramSpirv{})
                : LinkedProgramSpirv{};
            // The pair link is only a location oracle here: the fragment
            // stage is fed by the stage before it, not by the vertex stage,
            // so the stage-to-stage verdicts do not apply. The uniform and
            // buffer block merge does, since a block must match in every
            // stage of the program.
            if (!linked.linkSucceeded && !linked.linkLog.empty() &&
                crossStageBlockMergeIsSpecMismatch(linked.linkLog)) {
                APPGL_LOG(SHADER, @"[GL] linkProgram-fail program=%u reason=cross-stage-spec-mismatch log=%s",
                      program, linked.linkLog.c_str());
                programObject->linkLog = linked.linkLog;
                programObject->linked = false;
                Runtime::shared().recordShaderTranslation({
                    programTag, "link", "", "", "", linked.linkLog, "", false
                });
                return false;
            }
            const std::uint32_t* vsSpirvData;
            std::size_t vsSpirvWords;
            const std::uint32_t* fsSpirvData;
            std::size_t fsSpirvWords;
            if (linked.linkSucceeded) {
                vsSpirvData = linked.vertexSpirv.data();
                vsSpirvWords = linked.vertexSpirv.size();
                fsSpirvData = linked.fragmentSpirv.data();
                fsSpirvWords = linked.fragmentSpirv.size();
            } else {
                vsSpirvData = vertexShader->spirv.data();
                vsSpirvWords = vertexShader->spirv.size();
                fsSpirvData = fragmentShader->spirv.data();
                fsSpirvWords = fragmentShader->spirv.size();
            }
            ShaderReflection vsRefl, fsRefl, tcRefl, teRefl;
            const bool forceRasterArgBufVtf =
                spirvNeedsArgumentBuffers(vsSpirvData, vsSpirvWords) ||
                spirvNeedsArgumentBuffers(fsSpirvData, fsSpirvWords);
            appgl::TranslatorOptions vsOptionsVtf;
            vsOptionsVtf.forceArgumentBuffers = forceRasterArgBufVtf;
            appgl::TranslatorOptions fsOptionsVtf;
            fsOptionsVtf.forceArgumentBuffers = forceRasterArgBufVtf;
            applyShaderSpirvOptions(vsOptionsVtf, vertexShader);
            applyShaderSpirvOptions(fsOptionsVtf, fragmentShader);
            const bool vsOk = translateStage(
                "vertex", vsSpirvData, vsSpirvWords, vertexShader->source,
                programObject->vertexMSL, vsRefl, vsOptionsVtf);
            const bool fsOk = translateStage(
                "fragment", fsSpirvData, fsSpirvWords, fragmentShader->source,
                programObject->fragmentMSL, fsRefl, fsOptionsVtf);
            // Sprint 5 Phase 1: Phase 3 gate widening via passthrough TCS
            // synthesis at link time. When source program has TES + FS
            // (no TCS) — GL spec §11.2.4: TES-only programs use VS outputs
            // directly as TES inputs — synthesize a minimal passthrough
            // GLSL TCS, compile via existing toolchain, and use as if a
            // real TCS were attached. This unblocks the Phase 3 gate at
            // tryMetalTessellationDraw which requires `tessControlMSL`
            // non-empty. Affected tests: `tc2te.gl_PatchVerticesIn` iter 4
            // (TES_4 variant), `single.max_patch_vertices` Case 2,
            // `tc2te.gl_tessLevel` TES iters (3 of 6).
            //
            // Minimal TCS surface area for Sprint 5 Phase 1:
            //   - layout(vertices = 32) — covers up to MAX_PATCH_VERTICES
            //   - gl_Position passthrough
            //   - default tess levels = 1.0 (matches glPatchParameterfv
            //     default) — runtime override via uniforms TBD if test
            //     exercises non-default tess levels
            //
            // GL 4.6 core section 11.2.3.1: without a control shader the
            // evaluation shader's per-vertex inputs are the vertex shader's
            // outputs. When the two interfaces pair one to one in the forms
            // synthesizeForwardingTessControlSource writes, the synthesized
            // control shader copies each of them through, so the records the
            // control kernel reads and writes carry them; otherwise, and when
            // that source does not compile, it forwards gl_Position alone.
            std::vector<std::uint32_t> synthTcsSpirv;
            std::string synthTcsSource;
            if (tessEvalShader != nullptr && tessControlShader == nullptr &&
                !tessEvalShader->spirv.empty()) {
                std::string forwardingReason;
                const std::string forwardingSource =
                    appgl::synthesizeForwardingTessControlSource(
                        vsSpirvData, vsSpirvWords,
                        tessEvalShader->spirv.data(), tessEvalShader->spirv.size(),
                        &forwardingReason);
                synthTcsSource =
                    "#version 410 core\n"
                    "#extension GL_EXT_tessellation_shader : enable\n"
                    "layout (vertices = 32) out;\n"
                    "void main() {\n"
                    "    gl_out[gl_InvocationID].gl_Position = "
                    "gl_in[gl_InvocationID].gl_Position;\n"
                    "    if (gl_InvocationID == 0) {\n"
                    "        gl_TessLevelOuter[0] = 1.0;\n"
                    "        gl_TessLevelOuter[1] = 1.0;\n"
                    "        gl_TessLevelOuter[2] = 1.0;\n"
                    "        gl_TessLevelOuter[3] = 1.0;\n"
                    "        gl_TessLevelInner[0] = 1.0;\n"
                    "        gl_TessLevelInner[1] = 1.0;\n"
                    "    }\n"
                    "}\n";
                std::string compileLog;
                if (!forwardingSource.empty()) {
                    std::vector<std::uint32_t> forwardingSpirv = translator.compileGLSL(
                        forwardingSource, GL_TESS_CONTROL_SHADER, 410, &compileLog);
                    if (!forwardingSpirv.empty()) {
                        synthTcsSource = forwardingSource;
                        synthTcsSpirv = std::move(forwardingSpirv);
                    } else {
                        forwardingReason = "the forwarding source did not compile";
                    }
                }
                if (synthTcsSpirv.empty()) {
                    synthTcsSpirv = translator.compileGLSL(
                        synthTcsSource, GL_TESS_CONTROL_SHADER, 410, &compileLog);
                }
                if (std::getenv("APPGL_TRACE_TESS") != nullptr) {
                    std::fprintf(stderr,
                        "[APPGL] synthesized control shader program=%u: %s%s\n",
                        program,
                        synthTcsSource == forwardingSource && !forwardingSource.empty()
                            ? "forwards the vertex outputs"
                            : "forwards gl_Position only: ",
                        synthTcsSource == forwardingSource && !forwardingSource.empty()
                            ? ""
                            : forwardingReason.c_str());
                }
                if (!synthTcsSpirv.empty()) {
                    synthTcsShader.stage = GL_TESS_CONTROL_SHADER;
                    synthTcsShader.source = synthTcsSource;
                    synthTcsShader.spirv = synthTcsSpirv;
                    synthTcsShader.compiled = true;
                    tessControlShader = &synthTcsShader;
                    // Sprint 5 Phase 1: signal to encoder that this
                    // program's TCS was synthesized → host should
                    // populate factorBufFull from glPatchParameterfv
                    // state per draw to override synth's 1.0 defaults.
                    programObject->tessControlSynthesized = true;
                    APPGL_LOG(SHADER,
                        @"[GL] Sprint5 Phase 3 gate widening: synthesized "
                        @"passthrough TCS for TES-only program (program=%u, "
                        @"spirv_words=%zu)",
                        program, synthTcsSpirv.size());
                } else {
                    APPGL_LOG(SHADER,
                        @"[GL] Sprint5 Phase 3 gate widening: passthrough TCS "
                        @"compile failed: %s", compileLog.c_str());
                }
            }
            // Metal tess Phase 1: force SPIRV-Cross tess options on for
            // TCS/TES translation regardless of APPGL_ENABLE_METAL_TESS
            // env. The emitted MSL shape matches what the Metal tess
            // pipeline (TCS-as-compute + TES-as-vertex-function with
            // tessellationEnabled=YES) can consume. MSL is stashed on the
            // program so MetalFrameGraph can build the pipeline states.
            appgl::TranslatorOptions tessOpts;
            tessOpts.forceTessellation = true;
            // Sprint 5 Phase 1 — Path L Class 2A: full-precision tess
            // level shadow buffer. SPIRV-Cross fork emits TCS dual-write
            // (half + full) and TES read from full-precision buffer.
            // Avoids half-precision rounding error on tests like
            // `tc2te.gl_tessLevel` which expects ~exact float read-back.
            tessOpts.useFullPrecisionTessLevelBuffer = true;
            // Phase 7 [metal-tess-TF] (Track 2 scaffold): pass the linked
            // TES's SPIR-V to the TCS translation so spirvToMSL can call
            // add_msl_shader_output for each TES user-varying input. Closes
            // the per-CP buffer stride mismatch on shapes where TCS doesn't
            // write all the user varyings TES reads (cluster A / C). The
            // TES translation's spirvToMSL ignores this field — it's gated
            // on isTessControl inside the translator.
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                tessOpts.siblingTesInputSpirv = tessEvalShader->spirv.data();
                tessOpts.siblingTesInputWordCount = tessEvalShader->spirv.size();
            }
            // tc_barriers cluster — inverse-direction sibling so the TES
            // translation calls add_msl_shader_input for TCS outputs the
            // TES doesn't itself declare. Closes the per-CP buffer
            // stride mismatch when TCS uses its own outputs internally
            // (after barrier()) so SPIRV-Cross emits 48 B/CP for TCS
            // but 16 B/CP for TES → TES reads at the wrong offset.
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                tessOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                tessOpts.siblingTcsOutputWordCount = tessControlShader->spirv.size();
            }
            // T4I [metal-tess-TF]: extract TCS `layout(vertices=N)`
            // before TES translation so SPIRV-Cross can plumb the
            // patch CP count into TES MSL's `[[ patch(quad, N) ]]`
            // attribute and `gl_in = &spvIn[gl_PrimitiveID * N]`
            // stride. Without this, MSL emits `* 0` and every patch
            // reads spvIn[0..N-1] regardless of primitive id —
            // covering only the first patch's pixels.
            if (tessControlShader && !tessControlShader->spirv.empty()) {
                auto tcModes = extractTessellationModes(
                    tessControlShader->spirv.data(), tessControlShader->spirv.size());
                tessOpts.tesePatchVertices = tcModes.outputVertices;
            }
            (void)translateCachedStage("tess-control", tessControlShader,
                                       programObject->tessControlMSL, tcRefl,
                                       tessOpts);
            (void)translateCachedStage("tess-eval", tessEvalShader,
                                       programObject->tessEvalMSL, teRefl,
                                       tessOpts);
            // T4I [metal-tess-TF]: SPIRV-Cross emits the TES vertex
            // function with `[[patch(domain, execution.output_vertices)]]`,
            // but `execution.output_vertices` is 0 for TES (the
            // OutputVertices execution mode is set on TCS, not TES).
            // Metal needs the patch_control_point_count in the
            // attribute; with 0 it silently mis-fetches CP data and
            // every patch covers only the first control point's
            // pixels. Post-process the emitted MSL to substitute the
            // TCS output_vertices count.
            if (tessOpts.tesePatchVertices != 0 && !programObject->tessEvalMSL.empty()) {
                std::string& msl = programObject->tessEvalMSL;
                std::string oldNeedle1 = "[[ patch(quad, 0) ]]";
                std::string oldNeedle2 = "[[ patch(triangle, 0) ]]";
                std::string newRepl1 = "[[ patch(quad, " + std::to_string(tessOpts.tesePatchVertices) + ") ]]";
                std::string newRepl2 = "[[ patch(triangle, " + std::to_string(tessOpts.tesePatchVertices) + ") ]]";
                std::size_t p = msl.find(oldNeedle1);
                if (p != std::string::npos) {
                    msl.replace(p, oldNeedle1.size(), newRepl1);
                    if (std::getenv("APPGL_TRACE_TESS")) {
                        std::fprintf(stderr,
                            "[APPGL] T4I: TES patch_cp 0->%u (quad)\n",
                            tessOpts.tesePatchVertices);
                    }
                } else {
                    p = msl.find(oldNeedle2);
                    if (p != std::string::npos) {
                        msl.replace(p, oldNeedle2.size(), newRepl2);
                        if (std::getenv("APPGL_TRACE_TESS")) {
                            std::fprintf(stderr,
                                "[APPGL] T4I: TES patch_cp 0->%u (triangle)\n",
                                tessOpts.tesePatchVertices);
                        }
                    }
                }
            }
            programObject->tessControlReflection = tcRefl;
            // The evaluation function above is translated on its own and the
            // fragment function from the link with the vertex stage; record
            // whether they number an unqualified varying differently.
            programObject->tessEvalFragmentNumbersDisagree =
                !programObject->spirvInterfaceByLocation &&
                tessEvalOutputsDisagreeWithFragmentInputs(
                    programObject->tessEvalMSL, programObject->fragmentMSL,
                    teRefl.stageOutputs);
            // Metal tess Phase 3: compile VS as a compute kernel with
            // `vertex_for_tessellation + capture_output_to_buffer` so
            // the TCS compute dispatch can consume its outputs via
            // stage-input. Emits alongside the traditional `vertex`
            // form stored above — the Phase 3 pipeline probe + encode
            // paths read `tessVertexAsComputeMSL`, leaving
            // `vertexMSL` (the Phase-2 render path) untouched.
            appgl::TranslatorOptions vsComputeOpts;
            vsComputeOpts.forceVertexForTessellation = true;
            applyShaderSpirvOptions(vsComputeOpts, vertexShader);
            ShaderReflection vsComputeRefl;
            (void)translateStage(
                "vertex-for-tess", vsSpirvData, vsSpirvWords,
                vertexShader->source,
                programObject->tessVertexAsComputeMSL, vsComputeRefl,
                vsComputeOpts);
            programObject->tessVertexAsComputeReflection = vsComputeRefl;
            // SPIRV-Cross inserts a `[[grid_size]]`-based early-return
            // in VS-for-tessellation to guard against out-of-range
            // threads. On macOS Apple Silicon with `dispatchThreads`
            // the attribute reads as (0,0,0) for reasons I haven't yet
            // tracked — the whole kernel early-returns and nothing is
            // written. We dispatch exactly vertexCount threads so the
            // bounds check is redundant; strip it post-emit.
            if (!programObject->tessVertexAsComputeMSL.empty()) {
                std::string& mslRef = programObject->tessVertexAsComputeMSL;
                const std::string needle =
                    "if (any(gl_GlobalInvocationID >= spvStageInputSize))\n"
                    "        return;";
                const std::size_t pos = mslRef.find(needle);
                if (pos != std::string::npos) {
                    mslRef.replace(pos, needle.size(),
                                   "/* AppGL: grid_size early-return stripped */");
                    if (std::getenv("APPGL_TRACE_TESS")) {
                        std::fprintf(stderr,
                            "[APPGL] T4I: stripped grid_size early-return from VS-compute MSL\n");
                    }
                } else if (std::getenv("APPGL_TRACE_TESS")) {
                    std::fprintf(stderr,
                        "[APPGL] T4I: VS-compute MSL early-return needle NOT found\n");
                }
                // CKPT139 (Sprint 13 Phase 2 Day 3): γ2.1.F vs γ2.1.G
                // sentinel-encoding diagnostic. When APPGL_DIAG_TESS_SENTINEL
                // is set, override `out.gl_Position` write to encode
                // gl_GlobalInvocationID.{xyz} as float values, AND write a
                // fixed sentinel to other fields so we can identify which
                // thread populated each slot. Diagnostic-only; environment-gated.
                if (std::getenv("APPGL_DIAG_TESS_SENTINEL") != nullptr) {
                    const std::string oldPos =
                        "out.gl_Position = float4(float(int(gl_VertexIndex)));";
                    const std::string newPos =
                        "out.gl_Position = float4(float(gl_GlobalInvocationID.x), "
                        "float(gl_GlobalInvocationID.y), "
                        "float(gl_GlobalInvocationID.z), 42.0);";
                    const std::size_t posp = mslRef.find(oldPos);
                    if (posp != std::string::npos) {
                        mslRef.replace(posp, oldPos.size(), newPos);
                        std::fprintf(stderr,
                            "[APPGL] DIAG-SENTINEL: replaced gl_Position with thread-id encoding\n");
                    } else {
                        std::fprintf(stderr,
                            "[APPGL] DIAG-SENTINEL: gl_Position pattern NOT found\n");
                    }
                }
            }
            // Extract TCS output_vertices now (before TES-compute
            // translation) so we can plumb the per-patch CP count into
            // SPIRV-Cross — the TES's own SPIR-V has no
            // `output_vertices` execution mode, so without this the
            // emitted `gl_in` stride defaults to `gl_PrimitiveID * 0`
            // and every patch collapses to the TCS-output origin.
            programObject->hasTessellation = true;
            std::uint32_t tcsOutputVertices = 0;
            // Sprint 5 Phase 3 gate widening: for synthesized passthrough
            // TCS (TES-only programs), populate
            // `programObject->tessControlOutputVertices` from the synth
            // (so the Phase 3 gate passes) BUT force local
            // `tcsOutputVertices = 0` so `tesComputeOpts.tesePatchVertices
            // = 0` and Path K's runtime read of `spvIndirectParams[0]`
            // kicks in for TES-compute MSL emission. TES-only mode's
            // gl_PatchVerticesIn semantic is "PATCH_VERTICES from
            // glPatchParameteri" (runtime), not "TCS output_vertices"
            // (link-time bake from synth's `layout(vertices = 32)`).
            const bool isSynthPassthroughTcs =
                (tessControlShader == &synthTcsShader);
            if (tessControlShader && !tessControlShader->spirv.empty()) {
                auto tcModes = extractTessellationModes(
                    tessControlShader->spirv.data(), tessControlShader->spirv.size());
                programObject->tessControlOutputVertices = static_cast<GLint>(tcModes.outputVertices);
                if (!isSynthPassthroughTcs) {
                    tcsOutputVertices = tcModes.outputVertices;
                }
                // For synth case, tcsOutputVertices stays 0 → triggers
                // Path K runtime read in TES MSL.
            }

            // Phase 3B [metal-tess-TF] groundwork: also translate TES
            // with `forceTessEvalAsCompute` so the call path is wired
            // for the follow-up SPIRV-Cross patch that actually emits
            // a kernel. Today the output matches the render-path TES
            // (same flag semantics as forceTessellation alone) — the
            // resulting MSL is stashed but the probe doesn't yet build
            // a TES-compute PSO from it.
            appgl::TranslatorOptions tesComputeOpts;
            tesComputeOpts.forceTessellation = true;
            tesComputeOpts.forceTessEvalAsCompute = true;
            tesComputeOpts.tesePatchVertices = tcsOutputVertices;
            // Sprint 5 Phase 1 — Path L Class 2A: also enable on TES-
            // compute path so TES kernel reads gl_TessLevelOuter/Inner
            // from spvTessLevelFull (full-precision) instead of half-
            // precision spvTessLevel.
            tesComputeOpts.useFullPrecisionTessLevelBuffer = true;
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                tesComputeOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                tesComputeOpts.siblingTcsOutputWordCount = tessControlShader->spirv.size();
            }
            ShaderReflection tesComputeRefl;
            (void)translateCachedStage(
                "tess-eval-as-compute", tessEvalShader,
                programObject->tessEvalAsComputeMSL, tesComputeRefl,
                tesComputeOpts);
            programObject->tessEvalAsComputeReflection = tesComputeRefl;
            // The control text and both evaluation texts are final here:
            // record whether the evaluation stage, in either form, reads the
            // control kernel's records in another layout
            // (tryMetalTessellationDraw declines such a draw).
            programObject->tessControlEvalRecordsDisagree =
                tessControlRecordsDisagreeWithEvalInputs(
                    programObject->tessControlMSL, programObject->tessEvalMSL) ||
                tessControlRecordsDisagreeWithEvalInputs(
                    programObject->tessControlMSL,
                    programObject->tessEvalAsComputeMSL);
            // And whether it reads them at another size (a draw of more
            // than one record of that kind is then declined).
            programObject->tessControlEvalVertexStridesDisagree = false;
            programObject->tessControlEvalPatchStridesDisagree = false;
            tessControlEvalRecordStridesDisagree(
                programObject->tessControlMSL, programObject->tessEvalMSL,
                programObject->tessControlEvalVertexStridesDisagree,
                programObject->tessControlEvalPatchStridesDisagree);
            tessControlEvalRecordStridesDisagree(
                programObject->tessControlMSL, programObject->tessEvalAsComputeMSL,
                programObject->tessControlEvalVertexStridesDisagree,
                programObject->tessControlEvalPatchStridesDisagree);
            // And whether the control kernel reads the vertex kernel's
            // records in another layout (the vertex-for-tessellation text is
            // final since the rewrites above).
            {
                const MetalFrameGraph::TessVertexRecordFit fit =
                    MetalFrameGraph::tessVertexRecordFit(
                        programObject->tessVertexAsComputeMSL,
                        programObject->tessControlMSL);
                programObject->tessVertexControlRecordsDisagree =
                    fit == MetalFrameGraph::TessVertexRecordFit::Misplaced;
                programObject->tessVertexControlStridesDisagree =
                    fit == MetalFrameGraph::TessVertexRecordFit::FirstRecordOnly;
            }
            // Phase 3B.5 [metal-tess-TF]: reflect the TES output
            // struct layout under the same translator options so the
            // TF-capture encoder can locate each GL-declared TF
            // varying by name at draw time.
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                programObject->tessEvalOutputLayout =
                    translator.reflectStageOutputLayout(
                        tessEvalShader->spirv.data(),
                        tessEvalShader->spirv.size(),
                        tesComputeOpts);
            }
            if (tessEvalShader && !tessEvalShader->spirv.empty()) {
                auto teModes = extractTessellationModes(
                    tessEvalShader->spirv.data(), tessEvalShader->spirv.size());
                programObject->tessGenMode = teModes.genMode;
                programObject->tessGenSpacing = teModes.genSpacing;
                programObject->tessGenVertexOrder = teModes.genVertexOrder;
                programObject->tessGenPointMode = teModes.pointMode ? GL_TRUE : GL_FALSE;
            }

            Runtime::shared().recordShaderTranslation({
                programTag + "-tessellation-emulation", "tessellation",
                tessControlShader != nullptr
                    ? quickHash(tessControlShader->source)
                    : std::string(),
                linkVertexHash, linkFragmentHash,
                "tessellation emulation not yet available on Metal; "
                "program translated VS+FS only, falls back to raster-without-tess",
                "", false
            });
            if (vsOk && fsOk) {
                programObject->vertexReflection = std::move(vsRefl);
                programObject->fragmentReflection = std::move(fsRefl);
                programObject->hasTranslatedPipeline = true;
                rasterTranslationOk = true;
            }
            // Tessellation emulator detection (scaffolding — iter 162).
            // Mirrors the GS-emul pattern: copy SPIR-V onto the program
            // so draw-time emulation survives detach+delete, then call
            // the detector. The detector's `.tessellationEmulated` flag
            // stays false through iter 162 — subsequent iters flip it
            // on once the draw-time logic lands.
            if (vertexShader != nullptr && !vertexShader->spirv.empty()) {
                stashVertexSpirv(vertexShader);
            }
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                programObject->tessControlSpirv = tessControlShader->spirv;
                // Phase 3f-11: invalidate the parsed-module cache so
                // subsequent runTcsForVertex calls re-parse against
                // the new SPIR-V blob.
                programObject->tessControlParsedModule.reset();
            }
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                programObject->tessEvalSpirv = tessEvalShader->spirv;
                programObject->tessEvalParsedModule.reset();
            }
            (void)appgl::detectTessellationEmulatable(*programObject);

            // Metal tess Phase 1 probe — validate that the tess-MSL
            // stashed above compiles into Metal pipeline states. No
            // draw-time consumer yet; the CPU interpreter path still
            // handles every drawArrays(GL_PATCHES, ...) call. The
            // retained TCS compute PSO becomes Phase 2's input.
            // Detector point pre-A — catches programs that have tess
            // shaders but get skipped by the probe gate below. The
            // existing point A (after the probe runs) is silent for
            // gl_in-class shapes because the conventional vertex-form
            // TES MSL never gets generated, so this gate trips first.
            if (detectorEnabled() &&
                (tessControlShader != nullptr || tessEvalShader != nullptr)) {
                // Mirror the actual probe gate: accept either form of
                // TES MSL (conventional vertex or as-compute kernel).
                const bool gateOk = (impl_->frameGraph != nullptr &&
                    !programObject->tessControlMSL.empty() &&
                    (!programObject->tessEvalMSL.empty() ||
                     !programObject->tessEvalAsComputeMSL.empty()) &&
                    !programObject->fragmentMSL.empty());
                std::fprintf(stderr,
                    "APPGL_DETECTOR lift_translate program=%u "
                    "tcsMSL_empty=%d tesMSL_empty=%d fsMSL_empty=%d "
                    "tesAsComputeMSL_empty=%d vsAsComputeMSL_empty=%d "
                    "frameGraph_present=%d -> probe_gate_ok=%d\n",
                    program,
                    programObject->tessControlMSL.empty() ? 1 : 0,
                    programObject->tessEvalMSL.empty() ? 1 : 0,
                    programObject->fragmentMSL.empty() ? 1 : 0,
                    programObject->tessEvalAsComputeMSL.empty() ? 1 : 0,
                    programObject->tessVertexAsComputeMSL.empty() ? 1 : 0,
                    impl_->frameGraph != nullptr ? 1 : 0,
                    gateOk ? 1 : 0);
            }
            // Probe gate: post-isolines-compute-bypass-patch (SPIRV-Cross
            // commit 095c99c, 2026-04-26), TES isolines emits non-empty
            // `tessEvalAsComputeMSL` while `tessEvalMSL` (conventional
            // render-vertex form) stays empty because Metal's render
            // pipeline doesn't support isoline tessellation. Allow the
            // probe to run when EITHER form is available — the probe's
            // internals already gate the conventional render-PSO build
            // on `tesMSL` non-empty separately.
            const bool tessEvalAvailable =
                !programObject->tessEvalMSL.empty() ||
                !programObject->tessEvalAsComputeMSL.empty();
            if (impl_->frameGraph != nullptr &&
                !programObject->tessControlMSL.empty() &&
                tessEvalAvailable &&
                !programObject->fragmentMSL.empty()) {
                MetalFrameGraph::TessPipelineProbeResult probe =
                    impl_->frameGraph->probeTessellationPipeline(
                        programObject->tessControlMSL,
                        programObject->tessEvalMSL,
                        programObject->fragmentMSL,
                        programObject->tessGenMode,
                        programObject->tessGenSpacing,
                        programObject->tessGenVertexOrder,
                        programObject->tessVertexAsComputeMSL,
                        programObject->tessEvalAsComputeMSL);
                // Phase 3: stash the VS-as-compute PSO when the probe
                // built it. Non-fatal if it didn't (the simpler Phase-2
                // path still works for programs without VS→TCS flow).
                if (probe.vertexComputeOk) {
                    programObject->metalTessVertexPipelineState =
                        probe.vertexComputePipelineState;
                }
                // T4I [metal-tess-TF]: when the VS-as-compute MSL
                // declares `[[stage_in]]`, the PSO must be built at
                // draw time from the bound VAO's
                // MTLStageInputOutputDescriptor. Probe set the flag
                // when it caught the stage_in compile error.
                if (probe.vertexComputeNeedsDescriptor) {
                    programObject->metalTessVertexNeedsDescriptor = true;
                }
                // Phase 3B.4 [metal-tess-TF]: stash the TES-as-compute
                // PSO when the probe built it. Enables the 4-dispatch
                // TF-capture chain at draw time.
                if (probe.tessEvalComputeOk) {
                    programObject->metalTessEvalComputePipelineState =
                        probe.tessEvalComputePipelineState;
                }
                // Metal tess tier gate: classify the program against
                // the encoder capability matrix.
                //   Phase 2 — TCS MSL uses only factor (26) + indirect
                //     (29) buffers; TES has no per-CP/per-patch
                //     buffer inputs. Trivial VS (empty or no user
                //     outputs). Encoded by `encodeMetalTessellationDraw`.
                //   Phase 3 — TCS or TES declares VS-input
                //     (`spvIn [[buffer(22)]]` on TCS), per-CP output
                //     (`spvOut [[buffer(28)]]` on TCS), per-patch
                //     output (`spvPatchOut [[buffer(27)]]` on TCS),
                //     per-CP input (`spvIn [[buffer(22)]]` on TES), or
                //     per-patch input (`spvPatchIn [[buffer(20)]]` on
                //     TES). Requires VS-as-compute PSO from the probe.
                //     Encoded by `encodeMetalTessellationDrawPhase3`.
                //   None — probe failed OR Phase 3 needed but VS
                //     compute PSO couldn't build (VS uses
                //     [[stage_in]] without a descriptor). Falls
                //     through to the CPU tessellation interpreter.
                const bool needsPhase3 =
                    probe.computeOk && (
                        programObject->tessControlMSL.find("spvIn [[buffer(") != std::string::npos ||
                        programObject->tessControlMSL.find("spvOut [[buffer(") != std::string::npos ||
                        programObject->tessControlMSL.find("spvPatchOut [[buffer(") != std::string::npos ||
                        programObject->tessEvalMSL.find("spvIn [[buffer(") != std::string::npos ||
                        programObject->tessEvalMSL.find("spvPatchIn [[buffer(") != std::string::npos);
                // ----------------------------------------------------
                // APPGL_ENABLE_METAL_TESS_TF — default-on master
                // enable for the Metal tess+TF compute chain
                // (APPGL_ENABLE_METAL_TESS_TF=0 restores the legacy
                // CPU route for attribution). When enabled:
                //   • This link-time block sets metalTessTier for tess
                //     programs with TF varyings (Phase2 or Phase3) and
                //     stashes metalTessEvalComputePipelineState.
                //     Opting out forces tier=None for TF-varying tess
                //     programs and routes drawArrays(GL_PATCHES) to
                //     the CPU tess interpreter.
                //   • tryMetalTessellationDraw and the rasterizer-
                //     discard probe path also re-check this gate.
                // It pairs with APPGL_LIFT_TESS_UNIFORM_GUARD: that var
                // relaxes the "tess uses uniforms -> CPU fallback"
                // guard. Both gates are default-on now; either =0
                // keeps the old CPU path available for attribution.
                // Programs that declared TF varyings at link time must
                // source TES output into the bound TF buffer at draw
                // time. tessTFReady=true means: (a) probe built the TES
                // compute PSO, (b) reflection produced a TES output
                // layout, (c) APPGL_ENABLE_METAL_TESS_TF is enabled.
                const bool tessUsesTF =
                    !programObject->transformFeedbackVaryingNames.empty();
                const bool tessTFReady =
                    probe.tessEvalComputeOk &&
                    programObject->tessEvalOutputLayout.structSize > 0 &&
                    metalTessTFEnabled();
                const bool tessBlockedByTF = tessUsesTF && !tessTFReady;
                if (probe.computeOk && !needsPhase3 && !tessBlockedByTF) {
                    programObject->metalTessTier =
                        GLProgramObject::MetalTessTier::Phase2;
                    programObject->metalTessControlPipelineState =
                        probe.computePipelineState;
                } else if (probe.computeOk && needsPhase3 && !tessBlockedByTF &&
                           (probe.vertexComputeOk || probe.vertexComputeNeedsDescriptor)) {
                    // T4I [metal-tess-TF]: Phase 3 is reachable when
                    // VS-compute either built directly (no stage_in)
                    // OR needs a descriptor at draw time. The encoder
                    // checks `metalTessVertexNeedsDescriptor` and
                    // builds-or-reuses a per-VAO PSO before dispatch.
                    programObject->metalTessTier =
                        GLProgramObject::MetalTessTier::Phase3;
                    programObject->metalTessControlPipelineState =
                        probe.computePipelineState;
                    // vertexComputePipelineState is already stashed
                    // above when probe.vertexComputeOk was true.
                } else if (probe.computeOk) {
                    // Phase 3 required (complex MSL) but VS-compute
                    // PSO didn't build — most commonly VS with
                    // [[stage_in]] attributes and no descriptor. CPU
                    // fallback until Phase 3.3 wires the descriptor.
                    releaseRetainedMetalObject(probe.computePipelineState);
                }
                if (std::getenv("APPGL_TRACE_TESS")) {
                    std::fprintf(stderr,
                        "[APPGL] tess-probe program=%u computeOk=%d renderOk=%d"
                        " vsComputeOk=%d tesComputeOk=%d tessTFReady=%d tier=%d"
                        " tesStructSize=%zu tfVaryings=%zu"
                        " genMode=0x%04X genSpacing=0x%04X"
                        " diag=%s\n",
                        program,
                        probe.computeOk ? 1 : 0,
                        probe.renderOk ? 1 : 0,
                        probe.vertexComputeOk ? 1 : 0,
                        probe.tessEvalComputeOk ? 1 : 0,
                        tessTFReady ? 1 : 0,
                        (int)programObject->metalTessTier,
                        programObject->tessEvalOutputLayout.structSize,
                        programObject->transformFeedbackVaryingNames.size(),
                        programObject->tessGenMode,
                        programObject->tessGenSpacing,
                        probe.diagnostic.c_str());
                }
                // Detector point A — link-time probe outcome paired with the
                // gate (B) and dispatch (C) lines so a single APPGL_DETECTOR_TF
                // invocation tells the full story.  diag escaping: keep the
                // string short (no newlines come from the probe diagnostic).
                if (detectorEnabled()) {
                    std::fprintf(stderr,
                        "APPGL_DETECTOR lift_probe program=%u computeOk=%d "
                        "vsComputeOk=%d tesComputeOk=%d tessTFReady=%d "
                        "tier=%d tesStructSize=%zu tfVaryings=%zu "
                        "genMode=0x%04X genSpacing=0x%04X diag=\"%s\"\n",
                        program,
                        probe.computeOk ? 1 : 0,
                        probe.vertexComputeOk ? 1 : 0,
                        probe.tessEvalComputeOk ? 1 : 0,
                        tessTFReady ? 1 : 0,
                        (int)programObject->metalTessTier,
                        programObject->tessEvalOutputLayout.structSize,
                        programObject->transformFeedbackVaryingNames.size(),
                        programObject->tessGenMode,
                        programObject->tessGenSpacing,
                        probe.diagnostic.c_str());
                }
                Runtime::shared().recordShaderTranslation({
                    programTag + "-tessellation-metal-probe", "tessellation",
                    tessControlShader != nullptr
                        ? quickHash(tessControlShader->source)
                        : std::string(),
                    linkVertexHash, linkFragmentHash,
                    probe.renderOk
                        ? std::string("Metal tess pipeline probe: compute + render both built")
                        : (probe.computeOk
                            ? std::string("Metal tess render pipeline failed: ") + probe.diagnostic
                            : std::string("Metal tess compute pipeline failed: ") + probe.diagnostic),
                    "",
                    probe.computeOk && probe.renderOk
                });
            }
            break;
        }
        case ProgramKind::GeometryOnly: {
            // Separable GS-only program (for use with program pipelines).
            // Translate to MSL so reflection populates; actual draw falls
            // back through the raster-without-GS path, same as VGF.
            std::string unusedGsMSL;
            ShaderReflection gsRefl;
            (void)translateCachedStage("geometry", geometryShader,
                                       unusedGsMSL, gsRefl);
            // CKPT163 (Sprint 14 Day 10): persist the GS reflection on
            // the program. Pre-fix it was captured into a local that
            // immediately fell out of scope, so the runtime
            // (buildStorageImageMap, buildSampledTextureMap, draw-path
            // resource resolution) saw an empty reflection on every
            // separable GS-only program. Sister to the VS+GS+FS path at
            // line 20668 which always persisted gsRefl.
            programObject->geometryReflection = gsRefl;
            // Sister-fix: translateCachedStage above bails before
            // reflect() if spirvToMSL fails or returns empty, which
            // happens for GS shaders that SPIRV-Cross can't fully
            // translate (e.g. complex EmitVertex / EmitStreamVertex
            // shapes used by CTS shader_image_size.basic-nonMS-gs-*).
            // Direct reflect-only fallback walks the SPIR-V again
            // and populates `storageImages`/`sampledTextures`/
            // `uniformBlocks`/`storageBuffers` even when MSL emit
            // failed — the GS interpreter doesn't need MSL anyway,
            // only the reflection metadata.
            if (geometryShader != nullptr && !geometryShader->spirv.empty()) {
                if (programObject->geometryReflection.storageImages.empty() &&
                    programObject->geometryReflection.sampledTextures.empty() &&
                    programObject->geometryReflection.uniformBlocks.empty()) {
                    try {
                        appgl::ShaderTranslator reflTranslator;
                        appgl::BindingMap reflBindings;  // defaults are fine
                                                          // for reflect-only.
                        programObject->geometryReflection =
                            reflTranslator.reflect(
                                geometryShader->spirv.data(),
                                geometryShader->spirv.size(),
                                reflBindings, nullptr);
                    } catch (...) {
                        // If reflect throws, leave the empty
                        // reflection in place — same end-state as
                        // pre-fix.
                    }
                }
                programObject->geometrySpirv = geometryShader->spirv;
                (void)appgl::detectGeometryEmulatable(*programObject);
            }
            rasterTranslationOk = true;
            break;
        }
        case ProgramKind::TessControlOnly: {
            // Separable TCS-only program (for use with program pipelines).
            // Translate to MSL for reflection + extract tessellation modes.
            // Metal tess Phase 1: force tess options so the stashed MSL
            // matches the Metal-native tess pipeline shape.
            appgl::TranslatorOptions tessOpts;
            tessOpts.forceTessellation = true;
            ShaderReflection tcRefl;
            (void)translateCachedStage("tess-control", tessControlShader,
                                       programObject->tessControlMSL, tcRefl,
                                       tessOpts);
            programObject->tessControlReflection = tcRefl;
            // Extract tessellation execution modes from SPIR-V.
            programObject->hasTessellation = true;
            if (!tessControlShader->spirv.empty()) {
                auto tcModes = extractTessellationModes(
                    tessControlShader->spirv.data(),
                    tessControlShader->spirv.size());
                programObject->tessControlOutputVertices =
                    static_cast<GLint>(tcModes.outputVertices);
            }
            // β [metal-tess-TF]: preserve TCS SPIR-V so the pipeline-time
            // orchestrator can re-translate with cross-stage info
            // (siblingTesInputSpirv) once a TES separable program is
            // also bound to the pipeline.
            if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                programObject->tessControlSpirv = tessControlShader->spirv;
                programObject->tessControlParsedModule.reset();
            }
            rasterTranslationOk = true;
            break;
        }
        case ProgramKind::TessEvalOnly: {
            // Separable TES-only program (for use with program pipelines).
            // Metal tess Phase 1: force tess options on.
            appgl::TranslatorOptions tessOpts;
            tessOpts.forceTessellation = true;
            ShaderReflection teRefl;
            (void)translateCachedStage("tess-eval", tessEvalShader,
                                       programObject->tessEvalMSL, teRefl,
                                       tessOpts);
            programObject->tessEvalAsComputeReflection = teRefl;
            // Extract tessellation execution modes from SPIR-V.
            programObject->hasTessellation = true;
            if (!tessEvalShader->spirv.empty()) {
                auto teModes = extractTessellationModes(
                    tessEvalShader->spirv.data(),
                    tessEvalShader->spirv.size());
                programObject->tessGenMode = teModes.genMode;
                programObject->tessGenSpacing = teModes.genSpacing;
                programObject->tessGenVertexOrder = teModes.genVertexOrder;
                programObject->tessGenPointMode =
                    teModes.pointMode ? GL_TRUE : GL_FALSE;
            }
            // β [metal-tess-TF]: preserve TES SPIR-V so the pipeline-time
            // orchestrator can re-translate the compute form with
            // forceTessEvalAsCompute + tesePatchVertices plumbed.
            if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                programObject->tessEvalSpirv = tessEvalShader->spirv;
                programObject->tessEvalParsedModule.reset();
            }
            (void)appgl::detectTessellationEmulatable(*programObject);
            rasterTranslationOk = true;
            break;
        }
        case ProgramKind::Separable: {
            // Separable multi-stage combo — translate every attached
            // vertex-processing stage for introspection; actual draw
            // sourcing comes from the pipeline object later. For
            // `incomplete_program_objects` we just need link-status
            // == GL_TRUE; drawing this specific combination never
            // happens because the CTS test immediately discards the
            // program.
            auto translateSingle = [&](GLShaderObject* sh, GLenum stageEnum,
                                       std::string& outMSL,
                                       ShaderReflection& outRefl) {
                if (sh == nullptr || sh->spirv.empty()) return;
                BindingMap stageBindings;
                appgl::TranslatorOptions stageOptions;
                stageOptions.fp64EmulationAvailable = fp64EmulationAvailable;
                stageOptions.forceArgumentBuffers = spirvNeedsArgumentBuffers(
                    sh->spirv.data(), sh->spirv.size());
                applyShaderSpirvOptions(stageOptions, sh);
                if (stageEnum == GL_FRAGMENT_SHADER) {
                    stageOptions.fragmentCoordOriginUpperLeft =
                        sourceDeclaresFragCoordOriginUpperLeft(sh->source);
                }
                outMSL = translator.spirvToMSL(sh->spirv.data(),
                    sh->spirv.size(), stageBindings, nullptr, stageOptions);
                outRefl = translator.reflect(sh->spirv.data(),
                    sh->spirv.size(), stageBindings, nullptr, stageOptions);
                if (stageEnum == GL_VERTEX_SHADER) {
                    // F74: same attribute budget as the linked-stage path.
                    (void)appgl::finalizeVertexAttributeBudget(outMSL, outRefl, nullptr);
                }
            };
            translateSingle(vertexShader, GL_VERTEX_SHADER,
                            programObject->vertexMSL, programObject->vertexReflection);
            translateSingle(fragmentShader, GL_FRAGMENT_SHADER,
                            programObject->fragmentMSL, programObject->fragmentReflection);
            // A separable program of TCS+TES only (no VS/FS) lands here, and
            // until GL_ARB_tessellation_shader was advertised nothing ever
            // created one. Only VS and FS were translated above, so the tess
            // reflections stayed empty and every introspection query against
            // such a program reported nothing.
            //
            // Reflect ONLY -- never spirvToMSL here. translateSingle has no
            // try/catch, and a TCS/TES translated without tessellation options
            // can throw straight out of glLinkProgram. Reflection is all the
            // program-interface queries need; draw sourcing comes from the
            // pipeline object later.
            auto reflectStageOnly = [&](GLShaderObject* sh,
                                        const appgl::TranslatorOptions& options)
                -> ShaderReflection {
                ShaderReflection refl;
                if (sh == nullptr || sh->spirv.empty()) return refl;
                BindingMap stageBindings;
                appgl::TranslatorOptions stageOptions = options;
                stageOptions.fp64EmulationAvailable = fp64EmulationAvailable;
                applyShaderSpirvOptions(stageOptions, sh);
                try {
                    refl = translator.reflect(sh->spirv.data(), sh->spirv.size(),
                                              stageBindings, nullptr, stageOptions);
                } catch (...) {
                    // Introspection degrades to empty; never fail the link.
                }
                return refl;
            };
            if (geometryShader != nullptr && !geometryShader->spirv.empty()) {
                programObject->geometryReflection =
                    reflectStageOnly(geometryShader, appgl::TranslatorOptions{});
            }
            if (tessControlShader != nullptr || tessEvalShader != nullptr) {
                appgl::TranslatorOptions tessOpts;
                tessOpts.forceTessellation = true;
                if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                    tessOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                    tessOpts.siblingTcsOutputWordCount = tessControlShader->spirv.size();
                }
                programObject->tessControlReflection =
                    reflectStageOnly(tessControlShader, tessOpts);

                appgl::TranslatorOptions tesComputeOpts;
                tesComputeOpts.forceTessellation = true;
                tesComputeOpts.forceTessEvalAsCompute = true;
                if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                    tesComputeOpts.siblingTcsOutputSpirv = tessControlShader->spirv.data();
                    tesComputeOpts.siblingTcsOutputWordCount =
                        tessControlShader->spirv.size();
                    auto tcModes = extractTessellationModes(
                        tessControlShader->spirv.data(),
                        tessControlShader->spirv.size());
                    programObject->tessControlOutputVertices =
                        static_cast<GLint>(tcModes.outputVertices);
                    tesComputeOpts.tesePatchVertices = tcModes.outputVertices;
                }
                programObject->tessEvalAsComputeReflection =
                    reflectStageOnly(tessEvalShader, tesComputeOpts);
                programObject->hasTessellation = true;
                // A program pipeline that takes its tessellation stages from
                // this program draws them from their SPIR-V, as it does the
                // stages of a separable program of one tessellation stage
                // (the TessControlOnly and TessEvalOnly kinds above): keep
                // it, with the evaluation stage's primitive mode, spacing,
                // vertex order and point mode, which the program queries of
                // section 7.14 report, and let the emulator detect the stages
                // it can run.
                if (tessControlShader != nullptr && !tessControlShader->spirv.empty()) {
                    programObject->tessControlSpirv = tessControlShader->spirv;
                    programObject->tessControlParsedModule.reset();
                }
                if (tessEvalShader != nullptr && !tessEvalShader->spirv.empty()) {
                    auto teModes = extractTessellationModes(
                        tessEvalShader->spirv.data(),
                        tessEvalShader->spirv.size());
                    programObject->tessGenMode = teModes.genMode;
                    programObject->tessGenSpacing = teModes.genSpacing;
                    programObject->tessGenVertexOrder = teModes.genVertexOrder;
                    programObject->tessGenPointMode =
                        teModes.pointMode ? GL_TRUE : GL_FALSE;
                    programObject->tessEvalSpirv = tessEvalShader->spirv;
                    programObject->tessEvalParsedModule.reset();
                    (void)appgl::detectTessellationEmulatable(*programObject);
                }
            }
            rasterTranslationOk = true;
            break;
        }
        case ProgramKind::Unknown:
            break;  // Already handled above; kept so -Wswitch stays happy.
    }

    // GL_ARB_bindless_texture: the descriptor tables a lookup through a
    // sampler or image value takes are bound by the translated draw route of
    // a program of vertex and fragment stages. A program of any other shape
    // (a geometry, tessellation, mesh or compute stage, a separable program)
    // or one that captures transform feedback runs routes that would leave
    // them unbound: it fails to link, with the reason in its log, when one of
    // its stages makes such a lookup.
    std::string bindlessRouteRefusal;
    if (extensions::bindlessTextureRequested() &&
        (!(kind == ProgramKind::VertexFragment || kind == ProgramKind::VertexOnly ||
           kind == ProgramKind::FragmentOnly) ||
         !programObject->transformFeedbackVaryingNames.empty())) {
        for (GLuint shaderId : programObject->attachedShaders) {
            const GLShaderObject* stageShader = impl_->objects->shaders().get(shaderId);
            if (stageShader == nullptr || stageShader->spirv.empty()) {
                continue;
            }
            const char* bytes = reinterpret_cast<const char*>(stageShader->spirv.data());
            const std::string_view words(bytes, stageShader->spirv.size() * sizeof(std::uint32_t));
            // A compute program's dispatch binds the tables of image values
            // its kernel takes (a table of sampler values is refused when the
            // kernel is translated).
            if (kind == ProgramKind::Compute &&
                words.find("appgl_bt_s") == std::string_view::npos) {
                continue;
            }
            if (words.find("appgl_bt_") != std::string_view::npos) {
                bindlessRouteRefusal =
                    std::string(shaderStageName(stageShader->stage)) +
                    ": a lookup through a sampler or image value is drawn only "
                    "by a program of vertex and fragment stages without "
                    "transform feedback";
                break;
            }
        }
    }

    // GL_NV_shader_atomic_int64: the lock table of a 64-bit atomic's buffer
    // memory is bound by the compute dispatch only. A program of any other
    // kind whose stage makes an atomic memory function on a 64-bit integer
    // fails to link, with the reason in its log.
    std::string atomic64RouteRefusal;
    if (extensions::nvShaderAtomicInt64Requested() && kind != ProgramKind::Compute) {
        for (GLuint shaderId : programObject->attachedShaders) {
            const GLShaderObject* stageShader = impl_->objects->shaders().get(shaderId);
            if (stageShader == nullptr || stageShader->spirv.empty()) {
                continue;
            }
            if (spirvModuleHasInt64Atomics(stageShader->spirv.data(),
                                           stageShader->spirv.size())) {
                atomic64RouteRefusal =
                    std::string(shaderStageName(stageShader->stage)) +
                    ": an atomic memory function on a 64-bit integer is run "
                    "only by a compute program";
                break;
            }
        }
    }

    // Surface any stage that failed to translate. Until now this was dropped
    // entirely: the link reported success, GL_LINK_STATUS stayed TRUE, and the
    // only evidence a draw had been discarded was a framebuffer that still held
    // its clear colour. Two independent defects hid behind that in one day
    // (matrix-array vertex inputs, and a df64 vector broadcast that failed to
    // compile), so the reason is now written to the program info log and to
    // stderr.
    //
    // This deliberately does NOT change GL_LINK_STATUS. Some programs whose
    // vertex stage cannot be translated still render correctly through a
    // fallback -- the CPU geometry-shader emulator is the known case -- so
    // failing the link here would break rows that legitimately pass. Set
    // APPGL_FAIL_LINK_ON_TRANSLATION_FAILURE=1 to fail the link instead, which
    // is how the true silent population is enumerated; it is off by default
    // because it costs those fallback rows.
    if (!stageTranslationFailures.empty()) {
        // A reason can embed an OpName lifted verbatim out of application-supplied
        // SPIR-V. glShaderBinary stores those words unvalidated, so the name may
        // carry terminal escapes, newlines or megabytes of padding, and this text
        // reaches both stderr and glGetProgramInfoLog. Reduce every reason to
        // printable ASCII on one line, with a hard cap.
        const auto sanitizeReason = [](const std::string& in) {
            constexpr std::size_t kCap = 256;
            std::string out;
            out.reserve(std::min(in.size(), kCap) + 4);
            for (char c : in) {
                if (out.size() >= kCap) { out += "..."; break; }
                const unsigned char u = static_cast<unsigned char>(c);
                out += (u >= 0x20 && u <= 0x7E) ? c : '.';
            }
            return out;
        };
        std::string diag = "[appgl] shader translation failed for " +
            std::to_string(stageTranslationFailures.size()) +
            " stage(s); draws using this program may be silently dropped:";
        for (const auto& reason : stageTranslationFailures) {
            diag += "\n  " + sanitizeReason(reason);
        }
        if (!programObject->linkLog.empty()) {
            programObject->linkLog += "\n";
        }
        programObject->linkLog += diag;

        static std::atomic<unsigned> loudCount{0};
        if (loudCount.fetch_add(1u) < 64u) {
            std::fprintf(stderr,
                "[APPGL] shader translation FAILED at link (program=%u "
                "rasterTranslationOk=%d) — %s\n",
                program, rasterTranslationOk ? 1 : 0, diag.c_str());
            std::fflush(stderr);
        }

        static const bool failLinkOnTranslationFailure = [] {
            const char* v = std::getenv("APPGL_FAIL_LINK_ON_TRANSLATION_FAILURE");
            return v != nullptr && *v != '\0' && *v != '0';
        }();
        if (failLinkOnTranslationFailure) {
            // GL_LINK_STATUS is served from lastLinkSucceeded, not from `linked`
            // (GLContextShaderProgramQuery.inc.mm:255). Clearing only `linked`
            // left the program reporting a successful link while behaving as an
            // unlinked one -- a worse state than either outcome. Clear both so
            // the opt-in does what its name says.
            programObject->linked = false;
            programObject->lastLinkSucceeded = false;
        }
    }
    if (!bindlessRouteRefusal.empty()) {
        // Refused like every other late refusal of the link: the log holds
        // the reason, the status query answers from the failed link, and a
        // program linked before keeps its executable. Returning here matters:
        // the end of a link that runs on records a success.
        programObject->linkLog = bindlessRouteRefusal;
        programObject->linked = false;
        Runtime::shared().recordShaderTranslation({
            programTag, "link", "", "", "",
            programObject->linkLog, "", false
        });
        restorePriorExecutableForFailedRelink();
        return false;
    }
    if (!atomic64RouteRefusal.empty()) {
        // The same exit as the refusal above.
        programObject->linkLog = atomic64RouteRefusal;
        programObject->linked = false;
        Runtime::shared().recordShaderTranslation({
            programTag, "link", "", "", "",
            programObject->linkLog, "", false
        });
        restorePriorExecutableForFailedRelink();
        return false;
    }

    // GL 4.6 compat §13.4: which built-in colour inputs of the fragment stage
    // carry no interpolation qualifier of their own, so glShadeModel decides
    // their interpolation (the flat-colour fragment MSL variant is built from
    // these in refreshProgramMslArgumentBufferMetadata).
    programObject->fragmentColorInputsShadeModelControlled = false;
    programObject->fragmentSecondaryColorInputsShadeModelControlled = false;
    if (fragmentShader != nullptr && !fragmentShader->isSpirvBinary) {
        const CompatShaderRewriteResult fsShadeRewrite =
            rewriteCompatShader(fragmentShader->source, GL_FRAGMENT_SHADER);
        programObject->fragmentColorInputsShadeModelControlled =
            fsShadeRewrite.legacy.usesFragmentColor &&
            fsShadeRewrite.legacy.fragmentColorInterpolationQualifier.empty();
        programObject->fragmentSecondaryColorInputsShadeModelControlled =
            fsShadeRewrite.legacy.usesFragmentSecondaryColor &&
            fsShadeRewrite.legacy.fragmentSecondaryColorInterpolationQualifier
                .empty();
    }
    refreshProgramMslArgumentBufferMetadata(*programObject);

    APPGL_LOG(SHADER, @"[GL] linkProgram: program=%u kind=%d translationOk=%d "
          @"vertexInputs=%zu vsUniformBlocks=%zu fsUniformBlocks=%zu",
          program, static_cast<int>(kind), rasterTranslationOk ? 1 : 0,
          programObject->vertexReflection.vertexInputs.size(),
          programObject->vertexReflection.uniformBlocks.size(),
          programObject->fragmentReflection.uniformBlocks.size());
    fflush(stderr);  // Phase 8X Group 4d follow-up²³ — synchronous flush

    // ── Supplement scanner-discovered uniforms with SPIR-V reflection ──
    //
    // The lightweight GLSL scanner (GLSLReflection) can't parse struct-typed
    // uniforms, interface-block members, or other complex declarations.
    // SPIRV-Cross reflection IS authoritative for the _DefaultUniforms block
    // members — it sees every uniform that survived dead-code elimination.
    // Walk the _DefaultUniforms members from each stage's reflection and add
    // any that the scanner missed to the program's uniform list with fresh
    // locations and zero-seeded values.  This lets glGetUniformLocation /
    // glUniform* work for struct members (e.g. "s.a"), array-of-struct
    // elements ("s[0].a"), and any other uniform type the scanner can't parse.
    if (programObject->linked) {
        auto addReflectionVertexInputs = [&]() {
            if (programObject->vertexReflection.vertexInputs.empty()) {
                return;
            }
            auto resolvedAttributeCovers = [&](GLint location,
                                               const std::string& name) -> bool {
                for (const auto& attr : programObject->attributes) {
                    if (!name.empty() && attr.name == name) {
                        return true;
                    }
                    if (attr.location < 0 || location < 0) {
                        continue;
                    }
                    const GLint locationArraySize =
                        arrayElementCount(attr.arrayDimensions, attr.arraySize);
                    const GLuint slotCount =
                        vertexInputLocationSlotCount(attr.type, locationArraySize);
                    const GLint begin = attr.location;
                    const GLint end = begin + static_cast<GLint>(std::max<GLuint>(1u, slotCount));
                    if (location >= begin && location < end) {
                        return true;
                    }
                }
                return false;
            };
            for (const auto& input : programObject->vertexReflection.vertexInputs) {
                const GLint inputLocation =
                    static_cast<GLint>(input.sourceLocation);
                if (resolvedAttributeCovers(inputLocation, input.name)) {
                    continue;
                }
                const auto attrExists = std::find_if(
                    programObject->attributes.begin(),
                    programObject->attributes.end(),
                    [&](const GLProgramAttributeInfo& attr) {
                        if (!input.name.empty() && attr.name == input.name) {
                            return true;
                        }
                        return attr.location == inputLocation;
                    });
                if (attrExists == programObject->attributes.end()) {
                    GLProgramAttributeInfo attr;
                    attr.name = input.name;
                    attr.type = input.type;
                    attr.location = inputLocation;
                    attr.arraySize = 1;
                    attr.isArray = false;
                    programObject->attributes.push_back(std::move(attr));
                }

                const auto resourceExists = std::find_if(
                    programObject->resourceInputs.begin(),
                    programObject->resourceInputs.end(),
                    [&](const GLProgramResourceEntry& entry) {
                        if (!input.name.empty() && entry.name == input.name) {
                            return true;
                        }
                        return entry.location == inputLocation &&
                               entry.referencedBy == kBitVertex;
                    });
                if (resourceExists != programObject->resourceInputs.end()) {
                    continue;
                }
                GLProgramResourceEntry entry;
                entry.name = input.name;
                entry.type = input.type;
                entry.location = inputLocation;
                entry.arraySize = 1;
                entry.referencedBy = kBitVertex;
                programObject->resourceInputs.push_back(std::move(entry));
            }
        };
        addReflectionVertexInputs();

        // Build a set of names the scanner already discovered.
        std::unordered_set<std::string> knownUniformNames;
        for (const auto& u : programObject->uniforms) {
            knownUniformNames.insert(u.name);
        }

        // Find the next available auto-location (past all existing ones).
        GLint supplementNextLoc = 0;
        for (const auto& u : programObject->uniforms) {
            const GLint endLoc = u.location + std::max<GLint>(u.arraySize, 1);
            if (endLoc > supplementNextLoc) {
                supplementNextLoc = endLoc;
            }
        }

        // "Does this stage's source declare a uniform named
        // `topName` at the top level?" helper. Only stage-declared
        // uniforms may carry this stage's REFERENCED_BY bit in the
        // resource table. A naive word-boundary search of the whole
        // source produces false positives — a struct field with
        // the same name as a VS uniform would match (CTS
        // uniform-types has `struct U { bool a[3]; ... }` in the
        // FS and `uniform vec4 a;` in the VS). We want only the
        // `uniform X <topName>[...];` pattern. Walk each `uniform`
        // token (word-bounded) and inspect the identifier tokens
        // up to the next `;` or `{` — if `topName` appears as one
        // of them, treat it as declared.
        auto stageDeclaresTopUniform = [](const std::string& src, const std::string& topName) {
            if (topName.empty()) return false;
            const std::string uniformKw = "uniform";
            std::size_t pos = 0;
            auto identifierAppears = [&](std::size_t scan, std::size_t end) {
                while (scan < end) {
                    while (scan < end &&
                           !std::isalpha(static_cast<unsigned char>(src[scan])) &&
                           src[scan] != '_') {
                        ++scan;
                    }
                    if (scan >= end) break;
                    std::size_t identStart = scan;
                    while (scan < end &&
                           (std::isalnum(static_cast<unsigned char>(src[scan])) ||
                            src[scan] == '_')) {
                        ++scan;
                    }
                    if (src.compare(identStart, scan - identStart, topName) == 0) {
                        return true;
                    }
                }
                return false;
            };
            while ((pos = src.find(uniformKw, pos)) != std::string::npos) {
                const bool leftBoundary = (pos == 0) ||
                    !(std::isalnum(static_cast<unsigned char>(src[pos - 1])) || src[pos - 1] == '_');
                const bool rightBoundary = (pos + uniformKw.size() < src.size()) &&
                    !(std::isalnum(static_cast<unsigned char>(src[pos + uniformKw.size()])) || src[pos + uniformKw.size()] == '_');
                if (!(leftBoundary && rightBoundary)) {
                    pos += uniformKw.size();
                    continue;
                }
                // Struct default uniforms use `uniform struct T { ... }
                // name[N];`; the instance name lives after the matching
                // closing brace, so scan there before the simpler scalar
                // declaration path.
                std::size_t scan = pos + uniformKw.size();
                const std::size_t firstSemi = src.find(';', scan);
                const std::size_t openBrace = src.find('{', scan);
                if (openBrace != std::string::npos &&
                    (firstSemi == std::string::npos || openBrace < firstSemi)) {
                    int depth = 1;
                    std::size_t closeBrace = openBrace + 1;
                    while (closeBrace < src.size() && depth > 0) {
                        if (src[closeBrace] == '{') {
                            ++depth;
                        } else if (src[closeBrace] == '}') {
                            --depth;
                        }
                        ++closeBrace;
                    }
                    const std::size_t semi = (depth == 0)
                        ? src.find(';', closeBrace)
                        : std::string::npos;
                    if (depth == 0 && semi != std::string::npos) {
                        if (identifierAppears(closeBrace, semi)) {
                            return true;
                        }
                        pos = semi;
                        continue;
                    }
                }
                // Scan identifiers from pos+7 up to first ; or {.
                while (scan < src.size() && src[scan] != ';' && src[scan] != '{') {
                    // Skip non-identifier chars.
                    while (scan < src.size() &&
                           !std::isalpha(static_cast<unsigned char>(src[scan])) &&
                           src[scan] != '_' &&
                           src[scan] != ';' && src[scan] != '{') {
                        ++scan;
                    }
                    if (scan >= src.size() || src[scan] == ';' || src[scan] == '{') break;
                    std::size_t identStart = scan;
                    while (scan < src.size() &&
                           (std::isalnum(static_cast<unsigned char>(src[scan])) || src[scan] == '_')) {
                        ++scan;
                    }
                    std::string ident = src.substr(identStart, scan - identStart);
                    if (ident == topName) return true;
                }
                pos = scan;
            }
            return false;
        };
        auto explicitUniformLocationFor = [](const std::string& src,
                                             const std::string& topName) -> GLint {
            if (topName.empty()) return -1;
            auto isIdent = [](char c) {
                const unsigned char uc = static_cast<unsigned char>(c);
                return std::isalnum(uc) || c == '_';
            };
            auto hasWord = [&](std::string_view text,
                               const std::string& word) -> bool {
                std::size_t pos = 0;
                while ((pos = text.find(word, pos)) != std::string_view::npos) {
                    const bool leftOk = (pos == 0) || !isIdent(text[pos - 1]);
                    const std::size_t end = pos + word.size();
                    const bool rightOk = (end >= text.size()) || !isIdent(text[end]);
                    if (leftOk && rightOk) return true;
                    pos = end;
                }
                return false;
            };
            auto findLocation = [&](std::string_view text) -> GLint {
                std::size_t pos = 0;
                while ((pos = text.find("location", pos)) != std::string_view::npos) {
                    const bool leftOk = (pos == 0) || !isIdent(text[pos - 1]);
                    const std::size_t wordEnd = pos + 8;
                    const bool rightOk = (wordEnd >= text.size()) || !isIdent(text[wordEnd]);
                    if (!(leftOk && rightOk)) {
                        pos = wordEnd;
                        continue;
                    }
                    std::size_t eq = wordEnd;
                    while (eq < text.size() &&
                           std::isspace(static_cast<unsigned char>(text[eq]))) {
                        ++eq;
                    }
                    if (eq >= text.size() || text[eq] != '=') {
                        pos = wordEnd;
                        continue;
                    }
                    ++eq;
                    while (eq < text.size() &&
                           std::isspace(static_cast<unsigned char>(text[eq]))) {
                        ++eq;
                    }
                    char* endp = nullptr;
                    const long value = std::strtol(text.data() + eq, &endp, 0);
                    if (endp != text.data() + eq) {
                        return static_cast<GLint>(value);
                    }
                    pos = wordEnd;
                }
                return -1;
            };
            std::string statement;
            statement.reserve(256);
            int braceDepth = 0;
            for (char c : src) {
                statement.push_back(c);
                if (c == '{') {
                    ++braceDepth;
                } else if (c == '}') {
                    if (braceDepth > 0) --braceDepth;
                } else if (c == ';' && braceDepth == 0) {
                    const std::string_view stmt(statement.data(), statement.size());
                    if (hasWord(stmt, "uniform") && hasWord(stmt, topName)) {
                        const GLint loc = findLocation(stmt);
                        if (loc >= 0) return loc;
                    }
                    statement.clear();
                }
            }
            return -1;
        };
        auto aggregateArrayElementReferenced =
            [](const std::string& src,
               const std::string& flatName,
               const std::string& topName) {
                if (topName.empty() ||
                    flatName.compare(0, topName.size(), topName) != 0 ||
                    flatName.size() <= topName.size() ||
                    flatName[topName.size()] != '[') {
                    return true;
                }
                const std::size_t close = flatName.find(']', topName.size() + 1);
                if (close == std::string::npos ||
                    close + 1 >= flatName.size() ||
                    flatName[close + 1] != '.') {
                    return true;
                }
                std::string compactSrc;
                compactSrc.reserve(src.size());
                for (char c : src) {
                    if (!std::isspace(static_cast<unsigned char>(c))) {
                        compactSrc.push_back(c);
                    }
                }
                const std::string elementPrefix = flatName.substr(0, close + 1);
                if (compactSrc.find(elementPrefix) != std::string::npos) {
                    return true;
                }
                const std::string anyElementPrefix = topName + "[";
                std::size_t pos = 0;
                while ((pos = compactSrc.find(anyElementPrefix, pos)) != std::string::npos) {
                    const std::size_t idxStart = pos + anyElementPrefix.size();
                    if (idxStart >= compactSrc.size() ||
                        !std::isdigit(static_cast<unsigned char>(compactSrc[idxStart]))) {
                        return true;
                    }
                    pos = idxStart;
                }
                return compactSrc.find(anyElementPrefix) == std::string::npos;
            };
        // Extract the top-level uniform name from a flattened member
        // name. `j.b` → `j`, `k.a[0].c` → `k`, `l[2].b[1].d[0]` → `l`.
        auto topLevelName = [](const std::string& flat) -> std::string {
            std::size_t cut = flat.size();
            for (std::size_t i = 0; i < flat.size(); ++i) {
                if (flat[i] == '.' || flat[i] == '[') { cut = i; break; }
            }
            return flat.substr(0, cut);
        };
        // Lambda: scan one stage's reflection for _DefaultUniforms members.
        // `stageBit` is the referencedBy bit for this stage so struct
        // members declared by the stage accumulate the right bit in the
        // resourceUniforms table. `stageSrc` is the stage's GLSL source
        // (used to gate the stage bit on whether this stage actually
        // declared the top-level uniform — glslang's cross-stage
        // linking copies every uniform into every stage's SPIR-V
        // _DefaultUniforms reflection, so "member is in this stage's
        // SPIR-V" is NOT a valid signal for "stage references it").
        // CTS `program_interface_query.uniform-types` declares
        // `uniform U j;` in the FS and expects
        // REFERENCED_BY_FRAGMENT_SHADER = 1 on every flattened leaf
        // (`j.b`, etc.) and REFERENCED_BY_VERTEX_SHADER = 0.
        // ARB_gl_spirv: locate the repack side table for a stage bit and
        // keep a location-keyed identity so stripped-name modules (every
        // member named "") union across stages by LOCATION, never by name.
        auto spirvSideTableFor =
            [&](GLbitfield stageBit) -> const std::vector<SpirvRepackedUniform>* {
            if (!linkedFromSpirvBinary) return nullptr;
            const char* key = nullptr;
            switch (stageBit) {
                case 0x01: key = "vertex"; break;
                case 0x02: key = "fragment"; break;
                case 0x04: key = "geometry"; break;
                // F58-d: the tessellation stages are translated through
                // translateCachedStage("tess-control" / "tess-eval") — the
                // side table is keyed by those spellings, not the
                // underscore ones this map used (a nameless TCS uniform was
                // therefore never listed: no side table, no source to
                // declare it, skipped).
                case 0x08: key = "tess-control"; break;
                case 0x10: key = "tess-eval"; break;
                case 0x20: key = "compute"; break;
                default: return nullptr;
            }
            auto it = spirvRepackedByStage.find(key);
            if (it == spirvRepackedByStage.end() && stageBit == 0x10) {
                it = spirvRepackedByStage.find("tess-eval-as-compute");   // the TES-as-compute path
            }
            return it != spirvRepackedByStage.end() ? &it->second : nullptr;
        };
        std::unordered_map<GLint, std::string> spirvUniformNameAtLocation;
        // Defaults of struct-typed uniform leaves come from the source
        // scanner; the leaves themselves are reflected below and matched by
        // the name reflection gives them.
        std::unordered_map<std::string, const GLShaderDeclaration*> structLeafDefaults;
        {
            auto collectLeafDefaults = [&](const GLShaderObject& leafShader) {
                for (const auto& leaf : leafShader.declaredStructLeafDefaults) {
                    structLeafDefaults.emplace(leaf.name, &leaf);
                }
            };
            for (GLuint shaderId : programObject->attachedShaders) {
                const GLShaderObject* leafShader = impl_->objects->shaders().get(shaderId);
                if (leafShader != nullptr) collectLeafDefaults(*leafShader);
            }
            collectLeafDefaults(geometryShader4LinkObject);
            collectLeafDefaults(geometryShader4VertexLinkObject);
        }
        // GL_ARB_bindless_texture: a sampler or image leaf of a structure
        // uniform in a unit that enables the extension is reflected as the
        // uvec2 holding its value; the source gives its type.
        std::unordered_map<std::string, const GLShaderDeclaration*> structOpaqueLeaves;
        for (GLuint shaderId : programObject->attachedShaders) {
            const GLShaderObject* leafShader = impl_->objects->shaders().get(shaderId);
            if (leafShader == nullptr) continue;
            for (const auto& leaf : leafShader->declaredStructOpaqueLeaves) {
                structOpaqueLeaves.emplace(leaf.name, &leaf);
            }
        }
        // GL_ARB_bindless_texture: in a unit that enables the extension an
        // array of arrays of sampler or image uniforms is a member of the
        // default uniform block holding each element's 64-bit value, and the
        // module's reflection lists it one innermost array at a time
        // (`tex[1][0]` of `uniform sampler2D tex[2][2][2]`). Such a slice is a
        // run of elements of the uniform the source declares, not a uniform
        // of its own: the Uniform* and UniformHandle* commands load those
        // elements at that uniform's locations, and the draw writes the slice
        // from them (OpenGL 4.6 section 7.3.1.1 names the elements of an
        // array of arrays; the extension's section 2.14.6 gives a sampler or
        // image uniform its 64-bit value). The declared uniform a reflected
        // member is a slice of, or null.
        auto bindlessOpaqueUniformType = [](GLenum type) {
            if (isImageUniformType(type)) {
                return true;
            }
            switch (type) {
                case GL_SAMPLER_1D: case GL_SAMPLER_2D: case GL_SAMPLER_3D:
                case GL_SAMPLER_CUBE: case GL_SAMPLER_1D_SHADOW:
                case GL_SAMPLER_2D_SHADOW: case GL_SAMPLER_1D_ARRAY:
                case GL_SAMPLER_2D_ARRAY: case GL_SAMPLER_1D_ARRAY_SHADOW:
                case GL_SAMPLER_2D_ARRAY_SHADOW: case GL_SAMPLER_2D_MULTISAMPLE:
                case GL_SAMPLER_2D_MULTISAMPLE_ARRAY: case GL_SAMPLER_CUBE_SHADOW:
                case GL_SAMPLER_BUFFER: case GL_SAMPLER_2D_RECT:
                case GL_SAMPLER_2D_RECT_SHADOW: case GL_SAMPLER_CUBE_MAP_ARRAY:
                case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW:
                case GL_INT_SAMPLER_1D: case GL_INT_SAMPLER_2D:
                case GL_INT_SAMPLER_3D: case GL_INT_SAMPLER_CUBE:
                case GL_INT_SAMPLER_1D_ARRAY: case GL_INT_SAMPLER_2D_ARRAY:
                case GL_INT_SAMPLER_2D_MULTISAMPLE:
                case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                case GL_INT_SAMPLER_BUFFER: case GL_INT_SAMPLER_2D_RECT:
                case GL_INT_SAMPLER_CUBE_MAP_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_1D: case GL_UNSIGNED_INT_SAMPLER_2D:
                case GL_UNSIGNED_INT_SAMPLER_3D: case GL_UNSIGNED_INT_SAMPLER_CUBE:
                case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
                case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
                case GL_UNSIGNED_INT_SAMPLER_BUFFER:
                case GL_UNSIGNED_INT_SAMPLER_2D_RECT:
                case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
                    return true;
                default:
                    return false;
            }
        };
        auto bindlessHandleSliceOwner =
            [&](const ShaderReflection::UniformMember& member)
                -> const GLProgramUniformInfo* {
            if (member.type != GL_UNSIGNED_INT_VEC2 || !member.isArray ||
                member.arraySize == 0 ||
                !extensions::bindlessTextureRequested()) {
                return nullptr;
            }
            const std::size_t bracket = member.name.find('[');
            if (bracket == std::string::npos || bracket == 0) {
                return nullptr;
            }
            const std::string base = member.name.substr(0, bracket);
            std::vector<GLint> subscripts;
            std::size_t at = bracket;
            while (at < member.name.size()) {
                if (member.name[at] != '[') {
                    return nullptr;
                }
                const std::size_t close = member.name.find(']', at + 1);
                if (close == std::string::npos || close == at + 1) {
                    return nullptr;
                }
                GLint value = 0;
                for (std::size_t i = at + 1; i < close; ++i) {
                    const char c = member.name[i];
                    if (c < '0' || c > '9') {
                        return nullptr;
                    }
                    value = value * 10 + static_cast<GLint>(c - '0');
                }
                subscripts.push_back(value);
                at = close + 1;
            }
            for (const auto& u : programObject->uniforms) {
                if (u.name != base || !bindlessOpaqueUniformType(u.type) ||
                    u.arrayDimensions.size() != subscripts.size() + 1 ||
                    u.arrayDimensions.back() != static_cast<GLint>(member.arraySize)) {
                    continue;
                }
                bool inRange = true;
                for (std::size_t k = 0; k < subscripts.size(); ++k) {
                    if (subscripts[k] >= u.arrayDimensions[k]) {
                        inRange = false;
                        break;
                    }
                }
                if (inRange) {
                    return &u;
                }
            }
            return nullptr;
        };
        auto supplementFromReflection = [&](const ShaderReflection& refl,
                                            GLbitfield stageBit,
                                            const std::string& stageSrc) {
            const std::vector<SpirvRepackedUniform>* spirvSide =
                spirvSideTableFor(stageBit);
            if (std::getenv("APPGL_TRACE_PROGRAM_INTERFACE") != nullptr) {
                std::fprintf(stderr, "[APPGL_PIQ] supplement stage=0x%X uniformBlocks=%zu sideTable=%zu\n",
                             static_cast<unsigned>(stageBit), refl.uniformBlocks.size(),
                             spirvSide != nullptr ? spirvSide->size() : std::size_t(0));
            }
            if (refl.uniformBlocks.empty()) return;
            std::size_t spirvMemberIndex = 0;
            if (spirvSide != nullptr) {
                // Auto-assignment must clear every explicit location the
                // module carries.
                for (const auto& e : *spirvSide) {
                    if (e.location >= 0 && e.location >= supplementNextLoc) {
                        supplementNextLoc = e.location + 1;
                    }
                }
            }
            const ShaderReflection::ResourceBinding* defaultBlock = nullptr;
            for (const auto& candidate : refl.uniformBlocks) {
                if (candidate.name == "_DefaultUniforms") {
                    defaultBlock = &candidate;
                    break;
                }
            }
            if (defaultBlock == nullptr) return;
            const auto& block = *defaultBlock;
            std::unordered_map<std::string, GLint> explicitMemberNextLoc;
            for (const auto& member : block.members) {
                // Sprint 17 Day 7+ Bank-Group-C: skip synthetic
                // dispatch uniforms emitted by
                // `rewriteSubroutinesForSpirv` for v1 dynamic
                // dispatch. These are processed separately by
                // `processSubroutineDispatchUniforms` (above) for ALL
                // stages and exposed only via the side-channel
                // `subroutineDispatchUniformLocations`. Spec-correct:
                // subroutine uniforms are queryable via separate
                // GL_*_SUBROUTINE_UNIFORM interfaces only and must NOT
                // appear in glGetActiveUniform enumeration.
                if (member.name.compare(0, 11, "_appgl_sub_") == 0) {
                    continue;
                }
                // Skip the rewriter's bare-name reserved-keyword
                // validation stubs (`int <NAME>;` for each subroutine
                // uniform / type). These exist only to push the
                // user identifier through glslang's reserved-keyword
                // check (CTS CommonBugs.CommonBug_ReservedNames); they
                // would otherwise leak as bogus default-block int
                // uniforms with auto-assigned locations in
                // glGetUniformLocation / glGetActiveUniform output.
                {
                    bool isSubroutineStub = false;
                    for (int sIdx = 0;
                         sIdx < GLProgramObject::kSubroutineStageCount && !isSubroutineStub;
                         ++sIdx) {
                        for (const auto& su : programObject->resourceSubroutineUniforms[sIdx]) {
                            if (su.name == member.name) { isSubroutineStub = true; break; }
                        }
                        if (isSubroutineStub) break;
                        for (const auto& sr : programObject->resourceSubroutines[sIdx]) {
                            if (sr.name == member.name) { isSubroutineStub = true; break; }
                        }
                    }
                    if (isSubroutineStub) continue;
                }
                // Gate this stage's referencedBy bit on whether the
                // stage's source actually declares the top-level
                // name as a uniform (see lambda comment above).
                // Without this filter every uniform gets both stages'
                // bits because glslang's cross-stage linker fills
                // every stage's _DefaultUniforms with the union.
                const std::string topName = topLevelName(member.name);
                const SpirvRepackedUniform* spirvEntry = nullptr;
                if (spirvSide != nullptr) {
                    if (spirvMemberIndex < spirvSide->size()) {
                        spirvEntry = &(*spirvSide)[spirvMemberIndex];
                    }
                    ++spirvMemberIndex;
                }
                // The uniforms standing in for a binary module's
                // draw-parameter built-ins are the implementation's: they
                // are registered once every stage has been walked, after
                // the locations the program's own uniforms hold, and they
                // stay out of the uniform interface.
                if (spirvSide != nullptr &&
                    isSpirvDrawParameterUniformName(member.name)) {
                    continue;
                }
                // SPIR-V modules have no GLSL source to scan; each stage's
                // repacked _DefaultUniforms holds exactly the uniforms that
                // stage declared, so membership IS the reference signal.
                bool stageReferences;
                if (spirvSide != nullptr) {
                    stageReferences = true;
                } else {
                    const bool stageDeclares =
                        stageDeclaresTopUniform(stageSrc, topName);
                    stageReferences = stageDeclares;
                    if (stageReferences && stageBit == kBitGeometry &&
                        !gsRefSet.empty()) {
                        stageReferences =
                            gsRefSet.count(member.name) != 0 ||
                            gsRefSet.count(topName) != 0;
                    }
                    if (stageReferences &&
                        !aggregateArrayElementReferenced(stageSrc, member.name,
                                                         topName)) {
                        stageReferences = false;
                    }
                }
                const GLbitfield effStageBit = stageReferences ? stageBit : 0;
                // GL 4.6 §7.3.1 canonical resource name for an array
                // uniform carries the "[0]" suffix even when the
                // member's SPIR-V name does not. Compute both forms
                // so we can match against `knownUniformNames`
                // (which already stores the canonical shape) and
                // resourceUniforms (which also stores canonical).
                const std::string canonicalName = member.isArray
                    ? (member.name + "[0]") : member.name;
                // A uniform the implementation declared in a stage it
                // synthesized (the fixed-function vertex stage of a
                // fragment-only program) surfaces here first.
                const bool hideFromPublicUniformResources =
                    namedByImplementation(topName);
                if (spirvEntry != nullptr && spirvEntry->location >= 0 &&
                    spirvUniformNameAtLocation.count(spirvEntry->location)) {
                    // Same location from another stage: one uniform.
                    for (auto& re : programObject->resourceUniforms) {
                        if (re.location == spirvEntry->location) {
                            re.referencedBy |= stageBit;
                            break;
                        }
                    }
                    continue;
                }
                if (spirvSide == nullptr) {
                    if (const GLProgramUniformInfo* owner =
                            bindlessHandleSliceOwner(member)) {
                        const std::string ownerName =
                            owner->isArray ? (owner->name + "[0]") : owner->name;
                        for (auto& re : programObject->resourceUniforms) {
                            if (re.name == ownerName) {
                                re.referencedBy |= effStageBit;
                                break;
                            }
                        }
                        continue;
                    }
                }
                if (spirvSide == nullptr &&
                    (knownUniformNames.count(canonicalName) ||
                     knownUniformNames.count(member.name))) {
                    // Existing uniform (from scanner or previous
                    // stage) — just OR in this stage's referencedBy
                    // bit on its resourceUniforms entry.
                    for (auto& re : programObject->resourceUniforms) {
                        if (re.name == canonicalName || re.name == member.name) {
                            re.referencedBy |= effStageBit;
                            break;
                        }
                    }
                    continue;
                }
                // Skip members this stage doesn't declare — they'll
                // be added by the OTHER stage's supplement pass with
                // the correct referencedBy bit.
                if (!stageReferences) continue;
                // New uniform discovered by SPIR-V but not by the scanner.
                GLProgramUniformInfo info;
                info.name = member.name;
                info.type = member.type;
                if (info.type == GL_UNSIGNED_INT_VEC2 && !structOpaqueLeaves.empty()) {
                    const auto opaqueIt = structOpaqueLeaves.find(member.name);
                    if (opaqueIt != structOpaqueLeaves.end()) {
                        info.type = opaqueIt->second->type;
                        info.bindlessHandleAllowed = opaqueIt->second->bindlessLayout == 1;
                    }
                }
                // ARB_gl_spirv: the intake repack stores a declared bool / bvecN
                // as uint / uvecN (SPIR-V allows no OpTypeBool in Uniform
                // storage). Restore the declared type from the side table so
                // glGetActiveUniform reports GL_BOOL* and glUniform*{i,ui,f}
                // take the bool write path, as they do for a GLSL bool uniform.
                if (spirvEntry != nullptr && spirvEntry->boolVecSize >= 1 &&
                    spirvEntry->boolVecSize <= 4) {
                    static const GLenum kBoolTypes[4] = {
                        GL_BOOL, GL_BOOL_VEC2, GL_BOOL_VEC3, GL_BOOL_VEC4};
                    info.type = kBoolTypes[spirvEntry->boolVecSize - 1];
                }
                info.arraySize = (member.arraySize > 0)
                    ? static_cast<GLint>(member.arraySize) : 1;
                info.isArray = member.isArray;
                info.implementationInternal =
                    hideFromPublicUniformResources ||
                    (synthesizesVertexProgramTwoSideUniform &&
                     member.name ==
                         SynthesizedUniformNames::kVertexProgramTwoSide) ||
                    member.name == SynthesizedUniformNames::kClampVertexColor;
                info.explicitLocation = -1;
                info.explicitBinding = -1;
                // GL 4.6 §7.6.2.2 — when the scanner already registered
                // the top-level parent uniform with an explicit location
                // (e.g. `layout(location = 2) uniform float u0[2][3]`),
                // the SPIRV-Cross-flattened members (`u0[0]`, `u0[1]`)
                // must be located at parent.explicitLocation + i*members
                // per element, NOT at supplementNextLoc (which would auto-
                // assign past every explicit location). CTS
                // `explicit_uniform_location.uniform-loc-arrays-of-arrays`
                // asserts `u0[0][0]` = 2 for `u0[2][3]` at location 2.
                const std::string memberTopName = topLevelName(member.name);
                const GLProgramUniformInfo* parent = nullptr;
                for (const auto& u : programObject->uniforms) {
                    if (u.name == memberTopName && u.explicitLocation >= 0) {
                        parent = &u;
                        break;
                    }
                }
                GLint parentExplicitLocation = -1;
                if (parent != nullptr) {
                    parentExplicitLocation = parent->explicitLocation;
                } else {
                    parentExplicitLocation =
                        explicitUniformLocationFor(stageSrc, memberTopName);
                }
                bool locationSet = false;
                if (spirvEntry != nullptr && spirvEntry->location >= 0) {
                    info.location = spirvEntry->location;
                    info.explicitLocation = spirvEntry->location;
                    locationSet = true;
                    spirvUniformNameAtLocation.emplace(spirvEntry->location,
                                                       member.name);
                }
                if (!locationSet && parentExplicitLocation >= 0) {
                    // Parse the member name's subscript chain relative to the
                    // parent. `u0[i]` for a single-subscript member of an
                    // outer-dim-split array-of-arrays gives flattened offset
                    // i * inner_arraySize. Struct member shapes use the
                    // per-parent explicit cursor below, which follows
                    // reflection order from the declared base location.
                    const std::string tail = member.name.substr(memberTopName.size());
                    // Require pure `[i]` form; anything else (containing `.`
                    // or multiple brackets) is structurally complex and we
                    // fall back to auto-assignment.
                    if (tail.size() >= 3 && tail.front() == '[' && tail.back() == ']'
                        && tail.find('.') == std::string::npos
                        && std::count(tail.begin(), tail.end(), '[') == 1) {
                        const std::string idxText = tail.substr(1, tail.size() - 2);
                        char* endp = nullptr;
                        const long idx = std::strtol(idxText.c_str(), &endp, 10);
                        if (endp && *endp == '\0' && idx >= 0) {
                            const GLint perEntryLocs = std::max<GLint>(info.arraySize, 1);
                            info.location = parentExplicitLocation +
                                static_cast<GLint>(idx) * perEntryLocs;
                            locationSet = true;
                        }
                    }
                    if (!locationSet) {
                        auto cursor = explicitMemberNextLoc.find(memberTopName);
                        if (cursor == explicitMemberNextLoc.end()) {
                            cursor = explicitMemberNextLoc
                                .emplace(memberTopName, parentExplicitLocation)
                                .first;
                        }
                        info.location = cursor->second;
                        cursor->second += std::max<GLint>(info.arraySize, 1);
                        locationSet = true;
                    }
                }
                if (!locationSet) {
                    info.location = supplementNextLoc;
                    supplementNextLoc += std::max<GLint>(info.arraySize, 1);
                }
                knownUniformNames.insert(canonicalName);

                // Zero-seed the uniform value.
                const GLint components = glslComponentCount(info.type)
                    * std::max<GLint>(info.arraySize, 1);
                const std::size_t cnt = static_cast<std::size_t>(components);
                GLProgramUniformValue value;
                value.type = info.type;
                value.arraySize = info.arraySize;
                switch (info.type) {
                    case GL_INT: case GL_INT_VEC2: case GL_INT_VEC3: case GL_INT_VEC4:
                    case GL_BOOL: case GL_BOOL_VEC2: case GL_BOOL_VEC3: case GL_BOOL_VEC4:
                        value.ints.assign(cnt, 0);
                        break;
                    case GL_UNSIGNED_INT: case GL_UNSIGNED_INT_VEC2:
                    case GL_UNSIGNED_INT_VEC3: case GL_UNSIGNED_INT_VEC4:
                        value.uints.assign(cnt, 0u);
                        break;
                    case GL_INT64_ARB: case GL_INT64_VEC2_ARB:
                    case GL_INT64_VEC3_ARB: case GL_INT64_VEC4_ARB:
                        value.int64s.assign(cnt, 0);
                        break;
                    case GL_UNSIGNED_INT64_ARB: case GL_UNSIGNED_INT64_VEC2_ARB:
                    case GL_UNSIGNED_INT64_VEC3_ARB: case GL_UNSIGNED_INT64_VEC4_ARB:
                        value.uint64s.assign(cnt, 0u);
                        break;
                    case GL_DOUBLE: case GL_DOUBLE_VEC2:
                    case GL_DOUBLE_VEC3: case GL_DOUBLE_VEC4:
                    case GL_DOUBLE_MAT2: case GL_DOUBLE_MAT3:
                    case GL_DOUBLE_MAT4: case GL_DOUBLE_MAT2x3:
                    case GL_DOUBLE_MAT2x4: case GL_DOUBLE_MAT3x2:
                    case GL_DOUBLE_MAT3x4: case GL_DOUBLE_MAT4x2:
                    case GL_DOUBLE_MAT4x3:
                        value.doubles.assign(cnt, 0.0);
                        value.floats.assign(cnt, 0.0f);
                        value.df64TransportWords.assign(cnt * 2u, 0u);
                        break;
                    default:
                        value.floats.assign(cnt, 0.0f);
                        break;
                }
                if (spirvEntry != nullptr && !spirvEntry->initWords.empty() &&
                    spirvEntry->initIsDouble &&
                    (!value.int64s.empty() || !value.uint64s.empty())) {
                    // A 64-bit integer initializer: two words per component,
                    // low word first.
                    const std::size_t n = std::min(cnt, spirvEntry->initWords.size() / 2u);
                    for (std::size_t i = 0; i < n; ++i) {
                        const std::uint64_t bits =
                            static_cast<std::uint64_t>(spirvEntry->initWords[i * 2u]) |
                            (static_cast<std::uint64_t>(spirvEntry->initWords[i * 2u + 1u]) << 32u);
                        if (!value.int64s.empty()) value.int64s[i] = static_cast<GLint64>(bits);
                        else value.uint64s[i] = static_cast<GLuint64>(bits);
                    }
                } else if (spirvEntry != nullptr && !spirvEntry->initWords.empty() &&
                    spirvEntry->initIsDouble && !value.doubles.empty()) {
                    // F58-d: a double initializer — two words per component
                    // (low word first) — seeds the double shadow, the float
                    // copy and the df64 transport pair.
                    const std::size_t n = std::min(cnt, spirvEntry->initWords.size() / 2u);
                    for (std::size_t i = 0; i < n; ++i) {
                        const std::uint64_t bits =
                            static_cast<std::uint64_t>(spirvEntry->initWords[i * 2u]) |
                            (static_cast<std::uint64_t>(spirvEntry->initWords[i * 2u + 1u]) << 32u);
                        double d;
                        std::memcpy(&d, &bits, sizeof(d));
                        value.doubles[i] = d;
                        if (i < value.floats.size()) value.floats[i] = static_cast<GLfloat>(d);
                        const auto words = extensions::fp64::encodeDoubleToDf64Transport(d);
                        if (i * 2u + 1u < value.df64TransportWords.size()) {
                            value.df64TransportWords[i * 2u] = words.low;
                            value.df64TransportWords[i * 2u + 1u] = words.high;
                        }
                    }
                } else if (spirvEntry != nullptr &&
                    !spirvEntry->initWords.empty() &&
                    !spirvEntry->initIsDouble) {
                    // Seed the SPIR-V initializer: raw words reinterpreted
                    // per the reflected storage class.
                    const std::size_t n =
                        std::min(cnt, spirvEntry->initWords.size());
                    if (!value.ints.empty()) {
                        for (std::size_t i = 0; i < n; ++i)
                            value.ints[i] = static_cast<GLint>(
                                spirvEntry->initWords[i]);
                    } else if (!value.uints.empty()) {
                        for (std::size_t i = 0; i < n; ++i)
                            value.uints[i] = spirvEntry->initWords[i];
                    } else if (!value.floats.empty() && value.doubles.empty()) {
                        for (std::size_t i = 0; i < n; ++i) {
                            float f;
                            std::memcpy(&f, &spirvEntry->initWords[i],
                                        sizeof(f));
                            value.floats[i] = f;
                        }
                    }
                } else {
                    // A leaf of a struct-typed uniform takes the default the
                    // source scanner recorded for it, in every view a setter
                    // would write.
                    auto leafIt = structLeafDefaults.find(member.name);
                    if (leafIt != structLeafDefaults.end()) {
                        const GLShaderDeclaration& leaf = *leafIt->second;
                        if (!value.doubles.empty() && leaf.defaultDoubles.size() == cnt) {
                            value.doubles = leaf.defaultDoubles;
                            for (std::size_t i = 0; i < cnt; ++i) {
                                value.floats[i] = static_cast<GLfloat>(value.doubles[i]);
                                const auto words = extensions::fp64::encodeDoubleToDf64Transport(value.doubles[i]);
                                value.df64TransportWords[i * 2u] = words.low;
                                value.df64TransportWords[i * 2u + 1u] = words.high;
                            }
                        } else if (!value.ints.empty() && leaf.defaultInts.size() == cnt) {
                            value.ints = leaf.defaultInts;
                        } else if (!value.uints.empty() && leaf.defaultUints.size() == cnt) {
                            value.uints = leaf.defaultUints;
                        } else if (!value.int64s.empty() && leaf.defaultInt64s.size() == cnt) {
                            value.int64s = leaf.defaultInt64s;
                        } else if (!value.uint64s.empty() && leaf.defaultUint64s.size() == cnt) {
                            value.uint64s = leaf.defaultUint64s;
                        } else if (!value.floats.empty() && value.doubles.empty() &&
                                   leaf.defaultFloats.size() == cnt) {
                            value.floats = leaf.defaultFloats;
                        }
                    }
                }
                programObject->uniformValues[info.location] = std::move(value);

                // Mirror into resourceUniforms as a default-block
                // uniform. GL 4.6 §7.3.1: default-block uniforms
                // have BLOCK_INDEX = OFFSET = ARRAY_STRIDE =
                // MATRIX_STRIDE = -1, IS_ROW_MAJOR = FALSE,
                // ATOMIC_COUNTER_BUFFER_INDEX = -1. REFERENCED_BY_*
                // carries just this stage's bit.
                GLProgramResourceEntry entry;
                entry.name = canonicalName;
                if (canonicalName.compare(0, 12, "_appgl_spv_u") == 0) {
                    // Stripped-module synthetic member name: publicly the
                    // uniform has NO name (ACTIVE_UNIFORM_MAX_LENGTH == 1).
                    entry.name.clear();
                }
                entry.type = info.type;
                entry.location = info.location;
                entry.binding = -1;
                entry.arraySize = info.arraySize;
                entry.isArray = info.isArray;
                entry.referencedBy = effStageBit;
                // Default-block uniforms: leave offset / blockIndex
                // / arrayStride / matrixStride at their default -1
                // sentinels so getResourceProperty reports -1.
                if (!hideFromPublicUniformResources &&
                    !info.implementationInternal) {
                    programObject->resourceUniforms.push_back(std::move(entry));
                }

                programObject->uniforms.push_back(std::move(info));
            }
        };

        static const std::string kEmptySrc;
        const std::string& vsSrc2 = vertexShader
            ? vertexShader->source
            : (!fragmentOnlySyntheticVertexSourceForReflection.empty()
                ? fragmentOnlySyntheticVertexSourceForReflection
                : kEmptySrc);
        const std::string& fsSrc2 = fragmentShader
            ? fragmentShader->source
            : (!vertexOnlySyntheticFragmentSourceForReflection.empty()
                ? vertexOnlySyntheticFragmentSourceForReflection
                : kEmptySrc);
        const std::string& gsSrc2 = geometryShader ? geometryShader->source : kEmptySrc;
        const std::string& csSrc2 = computeShader ? computeShader->source : kEmptySrc;
        supplementFromReflection(programObject->vertexReflection, 0x01, vsSrc2);
        supplementFromReflection(programObject->fragmentReflection, 0x02, fsSrc2);
        supplementFromReflection(programObject->geometryReflection, 0x04, gsSrc2);
        // Tess stages: source the reflection from whichever TES form
        // got translated (compute form for combined VertexTessellation
        // Fragment programs, vertex form would be similar but isn't
        // stashed today). TCS reflection is always stashed when the
        // stage was translated. Stage bits: TCS=0x08, TES=0x10
        // (mirror of glProgramInterfaceiv / GL_REFERENCED_BY_*).
        // Closes the
        //   single.ext_program_interface_query_dependency
        // failure where `glGetProgramResourceIndex(po, GL_UNIFORM,
        // "tc_uniform1")` returned `GL_INVALID_INDEX` because the
        // tess-stage default-block uniforms never made it into
        // `resourceUniforms`.
        const std::string& tcsSrc2 = tessControlShader ? tessControlShader->source : kEmptySrc;
        const std::string& tesSrc2 = tessEvalShader ? tessEvalShader->source : kEmptySrc;
        supplementFromReflection(programObject->tessControlReflection, 0x08, tcsSrc2);
        supplementFromReflection(programObject->tessEvalAsComputeReflection, 0x10, tesSrc2);
        supplementFromReflection(programObject->computeReflection, 0x20, csSrc2);
        if (programObject->isMeshPipelineProgram()) {
            supplementFromReflection(programObject->meshPipeline.taskReflection, 0x40,
                                     taskStageShader != nullptr
                                         ? taskStageShader->source : kEmptySrc);
            supplementFromReflection(programObject->meshPipeline.meshReflection, 0x80,
                                     meshStageShader != nullptr
                                         ? meshStageShader->source : kEmptySrc);
        }

        auto supplementOpaqueUniforms = [&](const ShaderReflection& refl,
                                            GLbitfield stageBit) {
            auto addBinding = [&](const ShaderReflection::ResourceBinding& binding,
                                  GLenum fallbackType,
                                  const std::unordered_map<std::string, GLuint>& explicitBindings) {
                const GLenum glType = binding.glType != 0 ? binding.glType : fallbackType;
                if (glType == 0) {
                    return;
                }
                // A sampler member the intake hoisted out of a struct
                // uniform under arrays: GL's uniforms for it and their
                // locations are the split's (one for each element of the
                // enclosing arrays, where Uniform1i on each location sets
                // that element's texture unit, initially 0), and so are its
                // resources; the hoisted array's elements find them by name
                // at the draw, as a GLSL front end's hoisted member's do.
                if (linkedFromSpirvBinary && !binding.name.empty()) {
                    auto hoistedIt = spirvHoistedOpaqueLeaves.find(binding.name);
                    if (hoistedIt != spirvHoistedOpaqueLeaves.end()) {
                        for (const auto& u : hoistedIt->second.uniforms) {
                            const bool registered = std::any_of(
                                programObject->uniforms.begin(), programObject->uniforms.end(),
                                [&](const GLProgramUniformInfo& info) { return info.location == u.location; });
                            if (registered) continue;  // the same struct in another stage
                            const GLint count = std::max<GLint>(u.arraySize, 1);
                            GLProgramUniformInfo info;
                            info.name = u.name;
                            info.type = glType;
                            info.arraySize = count;
                            info.isArray = u.isArray;
                            info.arrayDimensions = u.arrayDimensions;
                            info.location = u.location;
                            info.explicitLocation = u.location;
                            GLProgramUniformValue value;
                            value.type = glType;
                            value.arraySize = count;
                            value.ints.assign(static_cast<std::size_t>(count), 0);
                            programObject->uniformValues[u.location] = std::move(value);
                            supplementNextLoc = std::max<GLint>(supplementNextLoc, u.location + count);
                            if (!u.name.empty()) knownUniformNames.insert(u.name);
                            programObject->uniforms.push_back(std::move(info));
                        }
                        for (const auto& r : hoistedIt->second.resources) {
                            auto existing = std::find_if(
                                programObject->resourceUniforms.begin(), programObject->resourceUniforms.end(),
                                [&](const GLProgramResourceEntry& e) {
                                    return e.location == r.location && e.type == glType;
                                });
                            if (existing != programObject->resourceUniforms.end()) {
                                existing->referencedBy |= stageBit;
                                continue;
                            }
                            GLProgramResourceEntry entry;
                            entry.name = r.name;
                            entry.type = glType;
                            entry.location = r.location;
                            entry.arraySize = r.arraySize;
                            entry.isArray = r.isArray;
                            entry.referencedBy = stageBit;
                            programObject->resourceUniforms.push_back(std::move(entry));
                        }
                        return;
                    }
                }
                const GLint arraySize =
                    static_cast<GLint>(std::max<std::uint32_t>(binding.arraySize, 1u));
                const std::string canonicalName =
                    (!binding.name.empty() && arraySize > 1)
                        ? (binding.name + "[0]")
                        : binding.name;
                auto withoutArrayZero = [](std::string name) {
                    if (name.size() > 3 &&
                        name.compare(name.size() - 3, 3, "[0]") == 0) {
                        name.resize(name.size() - 3);
                    }
                    return name;
                };
                static constexpr const char* kAppglPrefix = "_appgl_";
                static constexpr std::size_t kAppglPrefixLen = 7;
                const std::string bindingBaseName =
                    withoutArrayZero(binding.name);
                const bool internalCompatName =
                    bindingBaseName.compare(0, kAppglPrefixLen, kAppglPrefix) == 0;
                const std::string sourceVisibleName =
                    internalCompatName
                        ? bindingBaseName.substr(kAppglPrefixLen)
                        : std::string{};
                const std::string sourceCanonicalName =
                    (!sourceVisibleName.empty() && arraySize > 1)
                        ? (sourceVisibleName + "[0]")
                        : sourceVisibleName;
                auto bindingMatchesName = [&](const std::string& name) {
                    if (!binding.name.empty() &&
                        (name == binding.name || name == canonicalName)) {
                        return true;
                    }
                    return !sourceVisibleName.empty() &&
                        (name == sourceVisibleName ||
                         name == sourceCanonicalName);
                };
                GLuint explicitSourceBinding = 0;
                auto hasExplicitSourceBinding = [&]() {
                    auto probe = [&](std::string name) -> bool {
                        if (name.empty()) {
                            return false;
                        }
                        if (name.size() > 3 &&
                            name.compare(name.size() - 3, 3, "[0]") == 0) {
                            name.resize(name.size() - 3);
                        }
                        auto it = explicitBindings.find(name);
                        if (it != explicitBindings.end()) {
                            explicitSourceBinding = it->second;
                            return true;
                        }
                        if (name.compare(0, kAppglPrefixLen, kAppglPrefix) == 0) {
                            it = explicitBindings.find(name.substr(kAppglPrefixLen));
                            if (it != explicitBindings.end()) {
                                explicitSourceBinding = it->second;
                                return true;
                            }
                        }
                        return false;
                    };
                    return probe(binding.name) || probe(canonicalName);
                }();
                const bool hasOpaqueDefaultBinding =
                    hasExplicitSourceBinding || linkedFromSpirvBinary;
                const GLuint opaqueDefaultBinding = hasExplicitSourceBinding
                    ? explicitSourceBinding
                    : binding.glBinding;
                auto uniformIt = std::find_if(
                    programObject->uniforms.begin(),
                    programObject->uniforms.end(),
                    [&](const GLProgramUniformInfo& info) {
                        if (bindingMatchesName(info.name)) {
                            return true;
                        }
                        return binding.uniformLocation >= 0 &&
                               info.location == binding.uniformLocation &&
                               info.type == glType;
                    });
                if (uniformIt != programObject->uniforms.end()) {
                    for (auto& resource : programObject->resourceUniforms) {
                        const bool sameNamed = bindingMatchesName(resource.name);
                        const bool sameLocation =
                            resource.location == uniformIt->location &&
                            resource.type == glType;
                        if (sameNamed || sameLocation) {
                            resource.referencedBy |= stageBit;
                            if (resource.binding < 0 && hasOpaqueDefaultBinding) {
                                resource.binding =
                                    static_cast<GLint>(opaqueDefaultBinding);
                            }
                            break;
                        }
                    }
                    if (uniformIt->explicitBinding < 0 && hasOpaqueDefaultBinding) {
                        uniformIt->explicitBinding =
                            static_cast<GLint>(opaqueDefaultBinding);
                    }
                    return;
                }

                // Adds one GL uniform the source reflection does not carry
                // for this binding (a whole binding, or one element of a
                // hoisted opaque leaf array).
                auto supplementUniform = [&](const std::string& name,
                                             const std::string& canonical,
                                             GLint count,
                                             GLint explicitLocation,
                                             GLint defaultUnitBase) {
                    GLProgramUniformInfo info;
                    info.name = name;
                    info.type = glType;
                    info.arraySize = count;
                    info.isArray = count > 1;
                    info.explicitLocation = explicitLocation;
                    info.explicitBinding = hasOpaqueDefaultBinding
                        ? defaultUnitBase
                        : -1;
                    info.location = explicitLocation >= 0
                        ? explicitLocation
                        : supplementNextLoc;

                    const GLint consumed = std::max<GLint>(info.arraySize, 1);
                    if (explicitLocation < 0 ||
                        supplementNextLoc < info.location + consumed) {
                        supplementNextLoc = info.location + consumed;
                    }

                    GLProgramUniformValue value;
                    value.type = info.type;
                    value.arraySize = info.arraySize;
                    value.ints.resize(static_cast<std::size_t>(consumed));
                    for (GLint i = 0; i < consumed; ++i) {
                        value.ints[static_cast<std::size_t>(i)] =
                            hasOpaqueDefaultBinding
                                ? defaultUnitBase + i
                                : 0;
                    }
                    programObject->uniformValues[info.location] = std::move(value);

                    GLProgramResourceEntry entry;
                    entry.name = canonical;
                    entry.type = info.type;
                    entry.location = info.location;
                    entry.binding = hasOpaqueDefaultBinding
                        ? defaultUnitBase
                        : -1;
                    entry.arraySize = info.arraySize;
                    entry.isArray = info.isArray;
                    entry.referencedBy = stageBit;
                    programObject->resourceUniforms.push_back(std::move(entry));

                    if (!canonical.empty()) {
                        knownUniformNames.insert(canonical);
                        knownUniformNames.insert(name);
                    }
                    programObject->uniforms.push_back(std::move(info));
                };

                {
                    // A hoisted opaque leaf array ("s[4].tex") is the set of
                    // per-element GL uniforms ("s[0].tex" ..): an element the
                    // source reflection carries is marked referenced, any other
                    // is supplemented under its own name, and nothing is ever
                    // added under the array name.
                    std::vector<std::string> elementNames;
                    if (appgl::expandHoistedOpaqueElementNames(
                            binding.name, static_cast<std::uint32_t>(arraySize),
                            elementNames)) {
                        for (std::size_t i = 0; i < elementNames.size(); ++i) {
                            const std::string& elementName = elementNames[i];
                            appgl::OpaqueUniformElement element;
                            if (appgl::resolveOpaqueUniformElement(
                                    programObject->uniforms, elementName, element)) {
                                for (auto& resource : programObject->resourceUniforms) {
                                    if (resource.location == element.location &&
                                        resource.type == glType) {
                                        resource.referencedBy |= stageBit;
                                        break;
                                    }
                                }
                                continue;
                            }
                            if (knownUniformNames.count(elementName)) {
                                continue;
                            }
                            supplementUniform(
                                elementName, elementName, 1,
                                binding.uniformLocation >= 0
                                    ? binding.uniformLocation + static_cast<GLint>(i)
                                    : -1,
                                static_cast<GLint>(opaqueDefaultBinding) +
                                    static_cast<GLint>(i));
                        }
                        return;
                    }
                }

                if (!canonicalName.empty() &&
                    (knownUniformNames.count(canonicalName) ||
                     knownUniformNames.count(binding.name) ||
                     (!sourceVisibleName.empty() &&
                      (knownUniformNames.count(sourceVisibleName) ||
                       knownUniformNames.count(sourceCanonicalName))))) {
                    return;
                }
                supplementUniform(binding.name, canonicalName, arraySize,
                                  binding.uniformLocation,
                                  static_cast<GLint>(opaqueDefaultBinding));
            };

            for (const auto& binding : refl.sampledTextures) {
                addBinding(binding, GL_SAMPLER_2D,
                           programObject->samplerExplicitBindings);
            }
            for (const auto& binding : refl.storageImages) {
                addBinding(binding, GL_IMAGE_2D,
                           programObject->imageExplicitBindings);
            }
        };
        supplementOpaqueUniforms(programObject->vertexReflection, 0x01);
        supplementOpaqueUniforms(programObject->fragmentReflection, 0x02);
        supplementOpaqueUniforms(programObject->geometryReflection, 0x04);
        supplementOpaqueUniforms(programObject->tessControlReflection, 0x08);
        supplementOpaqueUniforms(programObject->tessEvalAsComputeReflection, 0x10);
        supplementOpaqueUniforms(programObject->computeReflection, 0x20);
        if (programObject->isMeshPipelineProgram()) {
            supplementOpaqueUniforms(programObject->meshPipeline.taskReflection, 0x40);
            supplementOpaqueUniforms(programObject->meshPipeline.meshReflection, 0x80);
        }

        // ── Sprint 17 Day 7+ Bank-Group-C: synthetic dispatch uniforms ──
        //
        // The compat rewriter `rewriteSubroutinesForSpirv` emits one
        // `uniform uint _appgl_sub_<UNI>;` per v1-eligible subroutine
        // uniform (void return, no params) so the inline if-else
        // dispatch chain emitted at call sites can branch on the
        // selected impl. These synthetic uniforms appear in EVERY
        // stage's `_DefaultUniforms` block (whichever stage declared
        // the subroutine). Unlike user uniforms, this processing runs
        // for ALL stages — including GS and CS, which
        // `supplementFromReflection` does NOT cover — because the
        // synthetic uniform must be locatable for the
        // `glUniformSubroutinesuiv` setter regardless of which stage
        // emitted it (CTS `viewport_index_subroutine` declares the
        // subroutine in GS only).
        //
        // Names are excluded from `programObject->resourceUniforms`
        // (so glGetActiveUniform / glGetProgramResource* enumeration
        // doesn't expose them — spec-correct: subroutine uniforms are
        // queryable via separate GL_*_SUBROUTINE_UNIFORM interfaces
        // only). The reflection filter at the top of the
        // `supplementFromReflection` member loop also skips them for
        // the VS/FS/TCS/TES paths.
        auto processSubroutineDispatchUniforms = [&](const ShaderReflection& refl) {
            if (refl.uniformBlocks.empty()) return;
            const ShaderReflection::ResourceBinding* defaultBlock = nullptr;
            for (const auto& candidate : refl.uniformBlocks) {
                if (candidate.name == "_DefaultUniforms") {
                    defaultBlock = &candidate;
                    break;
                }
            }
            if (defaultBlock == nullptr) return;
            const auto& block = *defaultBlock;
            for (const auto& member : block.members) {
                if (member.name.compare(0, 11, "_appgl_sub_") != 0) continue;
                // Side-channel keyed by ORIGINAL subroutine-uniform
                // name (strip `_appgl_sub_` 11-char prefix).
                const std::string uniName = member.name.substr(11);
                // Reuse the scanner's pre-existing entry if present
                // (the lightweight GLSL reflector at reflectGLSL()
                // walks the rewritten source and picks up the
                // synthetic `uniform uint _appgl_sub_<UNI>;` decl
                // before this lambda runs); otherwise allocate a
                // fresh default-block slot. Either way the
                // side-channel must be populated so
                // glUniformSubroutinesuiv can locate the dispatch
                // uniform's value cell.
                GLint existingLoc = -1;
                for (const auto& u : programObject->uniforms) {
                    if (u.name == member.name) { existingLoc = u.location; break; }
                }
                GLint targetLoc = existingLoc;
                if (existingLoc < 0) {
                    GLProgramUniformInfo info;
                    info.name = member.name;
                    info.type = GL_UNSIGNED_INT;
                    info.arraySize = 1;
                    info.isArray = false;
                    info.implementationInternal = true;
                    info.explicitLocation = -1;
                    info.explicitBinding = -1;
                    info.location = supplementNextLoc;
                    supplementNextLoc += 1;
                    targetLoc = info.location;
                    knownUniformNames.insert(member.name);
                    programObject->uniforms.push_back(std::move(info));
                }
                // Ensure a zero-seeded value cell exists at the chosen
                // location (the scanner's appendDeclarationsAsUniforms
                // path doesn't seed values for uniforms it discovers
                // by source scanning — only the SPIR-V flatten path
                // does).
                auto& valueSlot = programObject->uniformValues[targetLoc];
                if (valueSlot.uints.empty()) {
                    valueSlot.type = GL_UNSIGNED_INT;
                    valueSlot.arraySize = 1;
                    valueSlot.uints.assign(1, 0u);
                }
                programObject->subroutineDispatchUniformLocations[uniName] = targetLoc;
                // Intentionally NOT pushed into resourceUniforms.
            }
        };
        processSubroutineDispatchUniforms(programObject->vertexReflection);
        processSubroutineDispatchUniforms(programObject->fragmentReflection);
        processSubroutineDispatchUniforms(programObject->geometryReflection);
        processSubroutineDispatchUniforms(programObject->tessControlReflection);
        processSubroutineDispatchUniforms(programObject->tessEvalAsComputeReflection);
        processSubroutineDispatchUniforms(programObject->computeReflection);
        if (programObject->isMeshPipelineProgram()) {
            processSubroutineDispatchUniforms(programObject->meshPipeline.taskReflection);
            processSubroutineDispatchUniforms(programObject->meshPipeline.meshReflection);
        }

        // The uniforms standing in for a binary vertex module's BaseVertex
        // and DrawIndex inputs (lowerSpirvDrawParameterBuiltIns). Every
        // uniform of the program's own is registered by now, so these take
        // the locations after the last one any of them covers, explicit or
        // generated, array elements included, and can never share a
        // location or a value cell with one; the draw path finds them by
        // name and writes them before each draw. They are not part of the
        // uniform interface: nothing is added to resourceUniforms.
        if (linkedFromSpirvBinary) {
            for (const auto& u : programObject->uniforms) {
                if (u.location < 0) continue;
                supplementNextLoc = std::max<GLint>(
                    supplementNextLoc, u.location + std::max<GLint>(u.arraySize, 1));
            }
            for (const auto& block : programObject->vertexReflection.uniformBlocks) {
                if (block.name != "_DefaultUniforms") continue;
                for (const auto& member : block.members) {
                    if (!isSpirvDrawParameterUniformName(member.name)) continue;
                    const bool registered = std::any_of(
                        programObject->uniforms.begin(), programObject->uniforms.end(),
                        [&](const GLProgramUniformInfo& u) { return u.name == member.name; });
                    if (registered) continue;
                    GLProgramUniformInfo info;
                    info.name = member.name;
                    info.type = member.type;
                    info.arraySize = 1;
                    info.isArray = false;
                    info.implementationInternal = true;
                    info.explicitLocation = -1;
                    info.explicitBinding = -1;
                    info.location = supplementNextLoc;
                    supplementNextLoc += 1;
                    GLProgramUniformValue value;
                    value.type = info.type;
                    value.arraySize = 1;
                    value.ints.assign(1, 0);
                    programObject->uniformValues[info.location] = std::move(value);
                    programObject->uniforms.push_back(std::move(info));
                }
                break;
            }
        }
    }

    // Reflection supplementing can add synthesized default-block uniforms
    // that source scanning did not see, notably the FragmentOnly synthetic
    // fixed-function VS matrix uniform.
    refreshSynthesizedUniformLocations();

    // ── Merge SPIRV-Cross uniform block reflection into the program's
    //    resource introspection tables ──
    //
    // The scanner doesn't see interface blocks (see 2d / GLSLReflection
    // brace-depth bug), so SPIRV-Cross reflection is the authoritative
    // source for UBO member metadata. Blocks that appear in both the
    // vertex and fragment reflection (BAR's per-view uniforms are shared
    // across stages) dedup by name, OR-ing the referencedBy bits together.
    //
    // Each block also pushes its members into resourceBufferVariables with
    // `blockIndex` pointing back to the block entry so
    // glGetProgramResourceiv(GL_BUFFER_VARIABLE, ...) can find them.
    if (programObject->linked) {
        auto parsedBlockInstanceCount =
            [](const ParsedInterfaceBlockForValidation* parsed,
               std::uint32_t reflectedCount) -> int {
                if (parsed != nullptr && parsed->instanceIsArray) {
                    return std::max(1, parsed->instanceArraySize);
                }
                return reflectedCount > 0 ? static_cast<int>(reflectedCount) : 1;
            };
        auto parsedBlockInstanceName =
            [](const std::string& baseName,
               const ParsedInterfaceBlockForValidation* parsed,
               int linearIndex,
               const std::vector<std::uint32_t>& reflectedDimensions) {
                std::string out = baseName;
                if (parsed == nullptr ||
                    !parsed->instanceIsArray ||
                    parsed->instanceArrayDimensions.empty()) {
                    // No GLSL to parse (a SPIR-V program): the reflection's
                    // dimensions name the instance the same way.
                    return appgl::blockArrayInstanceName(
                        baseName, reflectedDimensions,
                        static_cast<std::uint32_t>(linearIndex));
                }
                std::vector<int> indices(parsed->instanceArrayDimensions.size(), 0);
                int remain = linearIndex;
                for (std::size_t rev = parsed->instanceArrayDimensions.size(); rev > 0; --rev) {
                    const std::size_t dimIndex = rev - 1;
                    const int dim = std::max(1, parsed->instanceArrayDimensions[dimIndex]);
                    indices[dimIndex] = remain % dim;
                    remain /= dim;
                }
                for (int idx : indices) {
                    out += "[" + std::to_string(idx) + "]";
                }
                return out;
            };
        auto mergeBlocks = [&](const std::vector<ShaderReflection::ResourceBinding>& blocks,
                               GLbitfield stageBit,
                               const std::string& glslSource) {
            std::unordered_map<std::string, ParsedInterfaceBlockForValidation> parsedBlocks;
            for (auto parsed : parseUniformBlocksForValidation(glslSource)) {
                parsedBlocks[parsed.name] = std::move(parsed);
            }
            for (const auto& block : blocks) {
                // Skip glslang's synthesized default-block wrapper —
                // it's not a real user-declared UBO. `supplementFromReflection`
                // above already walked its members and added them as
                // default-block uniforms (BLOCK_INDEX=-1, OFFSET=-1).
                // Exposing it as a GL_UNIFORM_BLOCK resource would
                // inflate GL_ACTIVE_RESOURCES and tag every scalar
                // uniform with a bogus blockIndex. CTS
                // `program_interface_query.uniform-types` expects
                // default-block uniforms to report BLOCK_INDEX=-1
                // and OFFSET=-1.
                if (block.name == "_DefaultUniforms") {
                    continue;
                }
                // Only contribute this stage's REFERENCED_BY_*_SHADER
                // bit when the block is live in the stage's SPIR-V.
                // Declared-but-unused blocks still get an entry so
                // introspection lists them, but without the stage
                // bit. Same logic as mergeStorageBlocks below.
                const GLbitfield blockStageBit = block.active ? stageBit : 0;
                // SPIRV-Cross loses instance name info (varName == typeName
                // for both instanced and non-instanced blocks). Parse the
                // original GLSL source to recover it.
                const auto parsedIt = parsedBlocks.find(block.name);
                const ParsedInterfaceBlockForValidation* parsedBlock =
                    parsedIt != parsedBlocks.end() ? &parsedIt->second : nullptr;
                if (parsedBlock == nullptr &&
                    parsedBlocks.size() == 1 &&
                    blocks.size() == 1) {
                    parsedBlock = &parsedBlocks.begin()->second;
                }
                const bool hasInstance =
                    parsedBlock != nullptr
                        ? parsedBlock->hasInstance
                        : glslBlockHasInstanceName(glslSource, block.name);
                // For an INSTANCED ARRAY block (`} e[2];`), narrow the
                // per-instance stage bit: only the elements actually
                // indexed in the stage's body are active in that stage.
                // CTS `program_interface_query.uniform-block-types`
                // declares `TrickyBlock e[2]` but only reads `e[0].…`,
                // so e[1] must report REFERENCED_BY_FRAGMENT_SHADER=0.
                const std::string instanceName = hasInstance
                    ? (parsedBlock != nullptr && !parsedBlock->instanceName.empty()
                        ? parsedBlock->instanceName
                        : glslBlockInstanceName(glslSource, block.name))
                    : std::string();
                const std::set<int> usedInstanceIndices =
                    !instanceName.empty()
                        ? glslActiveInstanceIndices(glslSource, instanceName)
                        : std::set<int>();
                // If no `inst[N]` usage was found in the source (e.g.
                // the whole block is inactive, OR the instance is not
                // array-indexed), fall back to the block-level active
                // bit for all instances.
                const bool useInstanceNarrowing = !usedInstanceIndices.empty();

                // For array blocks (`uniform B { ... } b[N]`), create one
                // block entry per array element: "BlockName[0]", "BlockName[1]", ...
                // For non-array blocks, create a single entry: "BlockName".
                const int numInstances =
                    parsedBlockInstanceCount(parsedBlock, block.blockArraySize);
                const bool isArray =
                    parsedBlock != nullptr
                        ? parsedBlock->instanceIsArray
                        : (block.blockArraySize > 0);
                const bool hasExplicitBinding =
                    parsedBlock != nullptr
                        ? parsedBlock->hasExplicitBinding
                        : block.hasExplicitBinding;
                const GLint baseBinding =
                    parsedBlock != nullptr
                        ? (parsedBlock->hasExplicitBinding
                            ? static_cast<GLint>(parsedBlock->explicitBinding)
                            : 0)
                        : static_cast<GLint>(block.glBinding);

                // Create block entries for each instance.
                GLint firstBlockIndex = -1;
                // Every instance entry of an arrayed block: GL 4.6 7.3.1 lists
                // the block's members as active variables of EACH instance.
                std::vector<GLint> instanceBlockIndices;
                bool anyNewBlocks = false;
                GLbitfield firstInstStageBit = blockStageBit;  // used for member bit
                for (int inst = 0; inst < numInstances; ++inst) {
                    GLbitfield effStageBit = blockStageBit;
                    if (useInstanceNarrowing &&
                        usedInstanceIndices.count(inst) == 0) {
                        effStageBit = 0;
                    }
                    if (inst == 0) firstInstStageBit = effStageBit;
                    std::string entryName = isArray
                        ? parsedBlockInstanceName(block.name, parsedBlock, inst,
                                                  block.blockArrayDimensions)
                        : block.name;
                    auto existing = std::find_if(
                        programObject->resourceUniformBlocks.begin(),
                        programObject->resourceUniformBlocks.end(),
                        [&](const GLProgramResourceEntry& e) {
                            if (e.name == entryName) return true;
                            // F58-d: a nameless binary program's block names are
                            // SPIRV-Cross's per-stage synthesized spellings (`_8_9`
                            // in one stage, `_5_6` in the next); the same block
                            // declared in two stages rendezvous by its explicit
                            // binding instead of being listed twice.
                            return programObject->spirvResourcesNameless && hasExplicitBinding &&
                                   baseBinding >= 0 &&
                                   (e.binding >= 0 ? e.binding : e.location) ==
                                       baseBinding + static_cast<GLint>(inst);
                        });
                    if (existing != programObject->resourceUniformBlocks.end()) {
                        existing->referencedBy |= effStageBit;
                        instanceBlockIndices.push_back(static_cast<GLint>(
                            existing - programObject->resourceUniformBlocks.begin()));
                        if (inst == 0) {
                            firstBlockIndex = static_cast<GLint>(
                                existing - programObject->resourceUniformBlocks.begin());
                        }
                        continue;
                    }
                    anyNewBlocks = true;
                    GLProgramResourceEntry blockEntry;
                    blockEntry.name = entryName;
                    blockEntry.type = 0;  // blocks have no scalar type
                    // Sprint 8 B Cluster F F1 Day 2 (CKPT74):
                    // explicit-binding block arrays consume consecutive
                    // binding slots (b[0]=N, b[1]=N+1, ...). Implicit-
                    // binding (no layout(binding=N)) defaults to 0 for
                    // ALL instances. CTS layout_binding.block_layout_
                    // binding_block.binding_array_size hits this:
                    //   `layout(binding=81) uniform B { ... } b[2];`
                    //   expects b[0]=81, b[1]=82.
                    GLint instanceBinding = baseBinding;
                    if (hasExplicitBinding && isArray) {
                        instanceBinding += inst;
                    }
                    blockEntry.location = instanceBinding;
                    blockEntry.offset = static_cast<GLint>(block.byteSize); // GL_UNIFORM_BLOCK_DATA_SIZE
                    blockEntry.arraySize = 1;
                    blockEntry.referencedBy = effStageBit;
                    programObject->resourceUniformBlocks.push_back(std::move(blockEntry));
                    instanceBlockIndices.push_back(static_cast<GLint>(
                        programObject->resourceUniformBlocks.size() - 1));
                    if (inst == 0) {
                        firstBlockIndex = static_cast<GLint>(
                            programObject->resourceUniformBlocks.size() - 1);
                    }
                }

                // Member-level merge must run for every stage, even when
                // the block entries were created by an earlier stage. GS
                // reflection in particular often arrives after VS/FS and
                // needs to OR stage bits plus repair active-variable lists.
                (void)anyNewBlocks;

                for (const auto& member : block.members) {
                    // Push into resourceUniforms — the CTS and
                    // glGetActiveUniform / glGetActiveUniformsiv enumerate
                    // ALL active uniforms including those inside blocks.
                    // Per GL spec §7.6, blocks WITHOUT an instance name use
                    // just "memberName"; blocks WITH one use "blockName.memberName".
                    GLProgramResourceEntry memberEntry;
                    std::string uniformName;
                    if (hasInstance) {
                        uniformName = block.name + "." + member.name;
                    } else {
                        uniformName = member.name;
                    }
                    // GL spec: array uniforms have "[0]" appended
                    // to name. Use `isArray` so even sized arrays
                    // with arraySize=1 pick up the suffix.
                    if (member.isArray) {
                        uniformName += "[0]";
                    }
                    memberEntry.name = uniformName;
                    memberEntry.type = member.type;
                    // SPIR-V represents bool in UBOs as uint — detect the
                    // original bool type from the GLSL source.
                    if (member.type == GL_UNSIGNED_INT ||
                        member.type == GL_UNSIGNED_INT_VEC2 ||
                        member.type == GL_UNSIGNED_INT_VEC3 ||
                        member.type == GL_UNSIGNED_INT_VEC4) {
                        GLenum boolType = detectBoolMemberType(
                            glslSource, block.name, member.name);
                        if (boolType != 0) {
                            memberEntry.type = boolType;
                        }
                    }
                    memberEntry.location = -1;  // not queryable via glGetUniformLocation
                    memberEntry.offset = static_cast<GLint>(member.offset);
                    // Keep SPIRV-Cross's raw arraySize (0 for
                    // non-arrays AND for unbounded arrays) and use
                    // the new `isArray` flag to distinguish them.
                    // getResourceProperty(GL_ARRAY_SIZE) reports 1
                    // for non-arrays, arraySize (maybe 0) for arrays.
                    memberEntry.arraySize = static_cast<GLint>(member.arraySize);
                    memberEntry.isArray = member.isArray;
                    memberEntry.blockIndex = firstBlockIndex;
                    // Members are indexed off the FIRST instance of a
                    // block array, so use that instance's effective
                    // stage bit (narrowed per-instance above).
                    memberEntry.referencedBy = firstInstStageBit;
                    memberEntry.isRowMajor = member.isRowMajor;
                    memberEntry.arrayStride = member.arrayStride;
                    memberEntry.matrixStride = member.matrixStride;
                    GLint uniformIndex = -1;
                    auto memberIt = std::find_if(
                        programObject->resourceUniforms.begin(),
                        programObject->resourceUniforms.end(),
                        [&](const GLProgramResourceEntry& entry) {
                            if (entry.name != memberEntry.name) {
                                return false;
                            }
                            // A nameless SPIR-V module leaves every member
                            // name empty, so the name alone identifies
                            // nothing: a blank member is the same resource
                            // only at the same offset of the same block, and
                            // never the blank default-block placeholder. In
                            // a program of nameless modules that holds for
                            // every member: the name the reflection composes
                            // from blank members ("[1]." for each member of
                            // element 1 of a struct array) is the same for
                            // different members.
                            if (memberEntry.name.empty() ||
                                programObject->spirvResourcesNameless) {
                                return firstBlockIndex >= 0 &&
                                       entry.blockIndex == firstBlockIndex &&
                                       entry.offset == memberEntry.offset;
                            }
                            if (firstBlockIndex < 0 ||
                                entry.blockIndex == firstBlockIndex) {
                                return true;
                            }
                            // Some SPIR-V reflection paths seed an
                            // unqualified uniform-block member as a
                            // default-block uniform before the UBO merge
                            // reaches it. Reuse that placeholder instead
                            // of reporting a duplicate active uniform.
                            return entry.blockIndex < 0 &&
                                   entry.offset < 0 &&
                                   entry.arrayStride < 0 &&
                                   entry.matrixStride < 0;
                        });
                    if (memberIt != programObject->resourceUniforms.end()) {
                        memberIt->type = memberEntry.type;
                        memberIt->location = memberEntry.location;
                        memberIt->offset = memberEntry.offset;
                        memberIt->arraySize = memberEntry.arraySize;
                        memberIt->isArray = memberEntry.isArray;
                        memberIt->blockIndex = memberEntry.blockIndex;
                        memberIt->referencedBy |= memberEntry.referencedBy;
                        memberIt->isRowMajor = memberEntry.isRowMajor;
                        memberIt->arrayStride = memberEntry.arrayStride;
                        memberIt->matrixStride = memberEntry.matrixStride;
                        uniformIndex = static_cast<GLint>(
                            memberIt - programObject->resourceUniforms.begin());
                    } else {
                        uniformIndex =
                            static_cast<GLint>(programObject->resourceUniforms.size());
                        programObject->resourceUniforms.push_back(std::move(memberEntry));
                    }

                    // Record the member's index on the first-instance
                    // block entry so GL_NUM_ACTIVE_VARIABLES and
                    // GL_ACTIVE_VARIABLES queries on the UBO return
                    // this member list. SSBO path already does this
                    // (mergeStorageBlocks below); UBO path was missing it.
                    // CTS `program_interface_query.uniform-block-types`
                    // queries ACTIVE_VARIABLES on every UB entry.
                    for (GLint instanceIndex : instanceBlockIndices) {
                        if (instanceIndex < 0 ||
                            static_cast<std::size_t>(instanceIndex) >=
                                programObject->resourceUniformBlocks.size()) {
                            continue;
                        }
                        auto& blockEntry =
                            programObject->resourceUniformBlocks[instanceIndex];
                        if (std::find(blockEntry.activeVariables.begin(),
                                      blockEntry.activeVariables.end(),
                                      uniformIndex) == blockEntry.activeVariables.end()) {
                            blockEntry.activeVariables.push_back(uniformIndex);
                        }
                    }

                    // GL 4.6 §7.3.1.1: the BUFFER_VARIABLE interface lists
                    // shader storage block members only. Uniform-block
                    // members used to be pushed here as well (kept "for
                    // compatibility"); a nameless SPIR-V program showed the
                    // overlap — its ACTIVE_RESOURCES count for BUFFER_VARIABLE
                    // included every UBO member (F58-e) — so the UBO merge no
                    // longer touches resourceBufferVariables.
                }
            }

            for (const auto& [_, parsed] : parsedBlocks) {
                if (!parsed.instanceIsArray) {
                    continue;
                }
                const int numInstances = parsedBlockInstanceCount(&parsed, 0);
                for (int inst = 0; inst < numInstances; ++inst) {
                    std::string entryName =
                        parsedBlockInstanceName(parsed.name, &parsed, inst, {});
                    const auto existing = std::find_if(
                        programObject->resourceUniformBlocks.begin(),
                        programObject->resourceUniformBlocks.end(),
                        [&](const GLProgramResourceEntry& e) {
                            return e.name == entryName;
                        });
                    if (existing != programObject->resourceUniformBlocks.end()) {
                        if (parsed.hasExplicitBinding) {
                            existing->location =
                                static_cast<GLint>(parsed.explicitBinding + inst);
                        }
                        continue;
                    }
                    GLProgramResourceEntry blockEntry;
                    blockEntry.name = std::move(entryName);
                    blockEntry.type = 0;
                    blockEntry.location = parsed.hasExplicitBinding
                        ? static_cast<GLint>(parsed.explicitBinding + inst)
                        : 0;
                    blockEntry.offset = 0;
                    blockEntry.arraySize = 1;
                    blockEntry.referencedBy = 0;
                    programObject->resourceUniformBlocks.push_back(std::move(blockEntry));
                }
            }
        };
    // F58-e: a binary fragment stage has no GLSL reflection, so its
    // PROGRAM_OUTPUT entries come from the stage reflection here (after
    // translation). Names of a nameless binary program are withheld by the
    // query layer (GLProgramObject::spirvResourcesNameless), not blanked in the tables.
    if (linkedFromSpirvBinary) {
        bool haveFragmentOutputs = false;
        for (const auto& e : programObject->resourceOutputs) {
            if ((e.referencedBy & 0x02) != 0) { haveFragmentOutputs = true; break; }
        }
        if (!haveFragmentOutputs && fragmentShader != nullptr &&
            fragmentShader->isSpirvBinary) {
            for (const auto& out : programObject->fragmentReflection.stageOutputs) {
                GLProgramResourceEntry entry;
                entry.name = out.name;
                if (!entry.name.empty() && out.isArray) entry.name += "[0]";
                entry.type = out.glType;
                entry.arraySize = static_cast<GLint>(out.arraySize);
                entry.isArray = out.isArray;
                entry.location = out.location;
                entry.locationIndex = out.index;
                entry.referencedBy = 0x02;
                programObject->resourceOutputs.push_back(std::move(entry));
            }
        }
    }

    // The atomic-counter uniform entries of binary SPIR-V stages come from the
    // per-stage reflections, which exist only after translation, so the
    // GL_ATOMIC_COUNTER_BUFFER table is built here rather than beside the GLSL
    // uniform scan; nothing between the two sites reads it.
    // ARB_gl_spirv: a binary module's atomic counters never pass through the
    // GLSL uniform scan above, so they would be missing from the UNIFORM
    // interface (and from the ACB table built below). GL 4.6 7.3.1 lists one
    // active uniform per innermost array of a counter array of arrays.
    {
        auto reflectionFor = [&](GLenum stage) -> const ShaderReflection* {
            switch (stage) {
                case GL_VERTEX_SHADER: return &programObject->vertexReflection;
                case GL_FRAGMENT_SHADER: return &programObject->fragmentReflection;
                case GL_GEOMETRY_SHADER: return &programObject->geometryReflection;
                case GL_TESS_CONTROL_SHADER: return &programObject->tessControlReflection;
                case GL_TESS_EVALUATION_SHADER: return &programObject->tessEvalAsComputeReflection;
                case GL_COMPUTE_SHADER: return &programObject->computeReflection;
                default: return nullptr;
            }
        };
        auto stageBitFor = [](GLenum stage) -> GLbitfield {
            switch (stage) {
                case GL_VERTEX_SHADER: return 0x01; case GL_FRAGMENT_SHADER: return 0x02;
                case GL_GEOMETRY_SHADER: return 0x04; case GL_TESS_CONTROL_SHADER: return 0x08;
                case GL_TESS_EVALUATION_SHADER: return 0x10; case GL_COMPUTE_SHADER: return 0x20;
                default: return 0;
            }
        };
        for (GLuint shaderId : programObject->attachedShaders) {
            const GLShaderObject* sh = impl_->objects->shaders().get(shaderId);
            if (sh == nullptr || !sh->isSpirvBinary) continue;
            const ShaderReflection* refl = reflectionFor(sh->stage);
            if (refl == nullptr) continue;
            for (const auto& counter : refl->atomicCounters) {
                // Outer dimensions expand into separate active uniforms; the
                // innermost dimension is the entry's array size.
                std::uint32_t innermost = counter.arrayDims.empty() ? 1u : counter.arrayDims.back();
                std::uint32_t outerCombos = 1;
                for (std::size_t d = 0; d + 1 < counter.arrayDims.size(); ++d) outerCombos *= counter.arrayDims[d];
                for (std::uint32_t combo = 0; combo < outerCombos; ++combo) {
                    const GLint offset = counter.atomicCounterOffset + static_cast<GLint>(combo * innermost * 4u);
                    const bool duplicate = std::any_of(
                        programObject->resourceUniforms.begin(), programObject->resourceUniforms.end(),
                        [&](const GLProgramResourceEntry& e) {
                            return e.type == GL_UNSIGNED_INT_ATOMIC_COUNTER && e.binding == static_cast<GLint>(counter.glBinding) &&
                                   e.atomicCounterOffset == offset;
                        });
                    if (duplicate) continue;
                    GLProgramResourceEntry entry;
                    if (!counter.name.empty()) {
                        entry.name = counter.name;
                        if (!counter.arrayDims.empty()) {
                            std::uint32_t rem = combo;
                            std::string subscript;
                            // outer indices, most-significant first
                            std::vector<std::uint32_t> idx(counter.arrayDims.size() - 1, 0u);
                            for (std::size_t d = idx.size(); d-- > 0;) { idx[d] = rem % counter.arrayDims[d]; rem /= counter.arrayDims[d]; }
                            for (std::uint32_t i : idx) subscript += "[" + std::to_string(i) + "]";
                            entry.name += subscript + "[0]";
                        }
                    }
                    entry.type = GL_UNSIGNED_INT_ATOMIC_COUNTER;
                    entry.location = -1;
                    entry.binding = static_cast<GLint>(counter.glBinding);
                    entry.arraySize = static_cast<GLint>(innermost);
                    entry.isArray = !counter.arrayDims.empty();
                    entry.atomicCounterOffset = offset;
                    entry.referencedBy = stageBitFor(sh->stage);
                    programObject->resourceUniforms.push_back(std::move(entry));
                }
            }
        }
    }

    // ─── Build GL_ATOMIC_COUNTER_BUFFER resource entries ────────────────
    // GL 4.6 §7.3.1 Table 7.12: the ATOMIC_COUNTER_BUFFER interface
    // exposes one resource per distinct `binding` index that any
    // atomic_uint uniform targets. For each buffer:
    //   BUFFER_BINDING      = binding index
    //   BUFFER_DATA_SIZE    = max(offset + sizeof(uint) * N) across
    //                          the counters in that binding
    //   NUM_ACTIVE_VARIABLES= number of atomic_uint uniforms that
    //                          target the binding
    //   ACTIVE_VARIABLES    = their indices into resourceUniforms
    //   REFERENCED_BY_*     = union of referencedBy bitmasks
    //                          of the participating uniforms
    // CTS `program_interface_query.atomic-counters` exercises this
    // interface end-to-end.
    {
        struct AcbAccumulator {
            GLint binding = 0;
            GLint dataSize = 0;                 // BUFFER_DATA_SIZE
            std::vector<GLint> activeVariables; // indices into resourceUniforms
            GLbitfield referencedBy = 0;
        };
        std::vector<AcbAccumulator> acbs;
        // Walk resourceUniforms (post-build) so we record the
        // post-"[0]"-suffix index of each atomic uniform.
        for (std::size_t i = 0; i < programObject->resourceUniforms.size(); ++i) {
            auto& ue = programObject->resourceUniforms[i];
            if (ue.type != GL_UNSIGNED_INT_ATOMIC_COUNTER) continue;
            const GLint bind = ue.binding < 0 ? 0 : ue.binding;
            const GLint off = ue.atomicCounterOffset >= 0 ? ue.atomicCounterOffset : 0;
            const GLint count = ue.arraySize > 0 ? ue.arraySize : 1;
            const GLint endByte = off + 4 * count;
            std::size_t bucket = acbs.size();
            for (std::size_t j = 0; j < acbs.size(); ++j) {
                if (acbs[j].binding == bind) { bucket = j; break; }
            }
            if (bucket == acbs.size()) {
                acbs.push_back(AcbAccumulator{});
                acbs.back().binding = bind;
            }
            auto& acb = acbs[bucket];
            if (endByte > acb.dataSize) acb.dataSize = endByte;
            acb.activeVariables.push_back(static_cast<GLint>(i));
            acb.referencedBy |= ue.referencedBy;
            ue.atomicCounterBufferIndex = static_cast<GLint>(bucket);
        }
        for (const auto& acb : acbs) {
            GLProgramResourceEntry be;
            // ATOMIC_COUNTER_BUFFER resources have no name; leave empty.
            be.name = "";
            be.binding = acb.binding;
            be.offset = acb.dataSize;          // reuse offset slot as BUFFER_DATA_SIZE
            be.activeVariables = acb.activeVariables;
            be.referencedBy = acb.referencedBy;
            programObject->resourceAtomicCounterBuffers.push_back(std::move(be));
        }
    }

        static const std::string emptySource;
        const std::string& vsSrc = vertexShader ? vertexShader->source : emptySource;
        const std::string& fsSrc = fragmentShader ? fragmentShader->source : emptySource;
        const std::string& gsSrc = geometryShader ? geometryShader->source : emptySource;
        const std::string& csSrc = computeShader ? computeShader->source : emptySource;
        mergeBlocks(programObject->vertexReflection.uniformBlocks, 0x01, vsSrc);    // vertex
        mergeBlocks(programObject->fragmentReflection.uniformBlocks, 0x02, fsSrc);  // fragment
        // GS uniform blocks — SPIRV-Cross reflection captured from
        // translateCachedStage("geometry") above. Usage-based, so a
        // block declared in the GS source but never accessed in the
        // GS body won't appear and won't set the 0x04 bit. CTS
        // `program_resource.program_resource` needs this for
        // `uni_colors` (expected TRUE: GS reads uni_colors.red) vs
        // `uni_matrices` (expected FALSE: declared but unused).
        mergeBlocks(programObject->geometryReflection.uniformBlocks, 0x04, gsSrc);  // geometry
        // Tess stages — same gap as supplementFromReflection above:
        // TCS uniform_block resources need to flow through this merge
        // path so glGetProgramResourceIndex(po, GL_UNIFORM_BLOCK,
        // "tc_uniform_block1") finds them.
        const std::string& ubTcsSrc = tessControlShader ? tessControlShader->source : "";
        const std::string& ubTesSrc = tessEvalShader ? tessEvalShader->source : "";
        mergeBlocks(programObject->tessControlReflection.uniformBlocks, 0x08, ubTcsSrc);
        mergeBlocks(programObject->tessEvalAsComputeReflection.uniformBlocks, 0x10, ubTesSrc);
        // Compute UBOs — CTS `compute_shader.resource-ubo` declares
        // `uniform InputBuffer { … } g_in_buffer[12];` and queries
        // `glGetUniformBlockIndex("InputBuffer[0]")` + expects
        // `GL_UNIFORM_BLOCK_REFERENCED_BY_COMPUTE_SHADER = TRUE`.
        mergeBlocks(programObject->computeReflection.uniformBlocks, 0x20, csSrc);   // compute
        // GL_EXT_mesh_shader: the task and mesh stages' uniform blocks.
        if (programObject->isMeshPipelineProgram()) {
            mergeBlocks(programObject->meshPipeline.taskReflection.uniformBlocks, 0x40,
                        taskStageShader != nullptr ? taskStageShader->source : emptySource);
            mergeBlocks(programObject->meshPipeline.meshReflection.uniformBlocks, 0x80,
                        meshStageShader != nullptr ? meshStageShader->source : emptySource);
        }

        // Build resourceStorageBlocks from each stage's SSBO reflection so
        // glShaderStorageBlockBinding can look up a block by index and
        // update its effective binding. Dedup by name (an SSBO declared
        // in both VS and FS produces a single resource entry whose
        // `referencedBy` bits OR the stage flags). `location` starts at
        // the shader's `layout(binding=N)` value and is later overwritten
        // by glShaderStorageBlockBinding(program, index, newBinding);
        // resolveSSBOBindings consults this field as the authoritative
        // effective binding for each draw/dispatch. Without this list
        // glShaderStorageBlockBinding hits the range check in
        // shaderStorageBlockBinding() and silently drops the remap.
        auto mergeStorageBlocks = [&](const std::vector<ShaderReflection::ResourceBinding>& blocks,
                                       GLbitfield stageBit,
                                       const std::string& glslSource) {
            std::unordered_map<std::string, ParsedInterfaceBlockForValidation> parsedBlocks;
            for (auto parsed : parseShaderStorageBlocksForValidation(glslSource)) {
                parsedBlocks[parsed.name] = std::move(parsed);
            }
            for (const auto& block : blocks) {
                // Track the per-stage referenced bit ONLY when the
                // block is live in this stage's SPIR-V — a declared-
                // but-unused SSBO still appears as a resource but
                // mustn't contribute the stage's bit. CTS
                // `program_resource.program_resource` expects
                // `Ids` (GS-declared, GS-unused) to have
                // GL_REFERENCED_BY_GEOMETRY_SHADER = FALSE.
                const GLbitfield blockStageBit = block.active ? stageBit : 0;
                const auto parsedIt = parsedBlocks.find(block.name);
                const ParsedInterfaceBlockForValidation* parsedBlock =
                    parsedIt != parsedBlocks.end() ? &parsedIt->second : nullptr;
                if (parsedBlock == nullptr &&
                    parsedBlocks.size() == 1 &&
                    blocks.size() == 1) {
                    parsedBlock = &parsedBlocks.begin()->second;
                }
                const bool hasInstance =
                    parsedBlock != nullptr
                        ? parsedBlock->hasInstance
                        : glslBlockHasInstanceName(glslSource, block.name);
                const std::string instanceName = hasInstance
                    ? (parsedBlock != nullptr && !parsedBlock->instanceName.empty()
                        ? parsedBlock->instanceName
                        : glslBlockInstanceName(glslSource, block.name))
                    : std::string();
                const std::set<int> usedInstanceIndices =
                    !instanceName.empty()
                        ? glslActiveInstanceIndices(glslSource, instanceName)
                        : std::set<int>();
                const bool useInstanceNarrowing = !usedInstanceIndices.empty();

                const int numInstances =
                    parsedBlockInstanceCount(parsedBlock, block.blockArraySize);
                const bool isBlockArray =
                    parsedBlock != nullptr
                        ? parsedBlock->instanceIsArray
                        : (block.blockArraySize > 0);
                const bool hasExplicitBinding =
                    parsedBlock != nullptr
                        ? parsedBlock->hasExplicitBinding
                        : block.hasExplicitBinding;
                const GLint baseBinding =
                    parsedBlock != nullptr
                        ? (parsedBlock->hasExplicitBinding
                            ? static_cast<GLint>(parsedBlock->explicitBinding)
                            : 0)
                        : static_cast<GLint>(block.glBinding);

                // Create one block entry per array instance. For
                // non-array blocks, numInstances=1 and we keep the
                // plain name. CTS `ssb-types` declares
                // `TrickyBuffer ... } e[2];` and asserts both
                // `TrickyBuffer[0]` and `TrickyBuffer[1]` appear
                // in GL_SHADER_STORAGE_BLOCK.
                GLint firstBlockIdx = -1;
                std::vector<GLint> instanceBlockIdxs;
                GLbitfield firstInstStageBit = blockStageBit;
                bool anyNew = false;
                for (int inst = 0; inst < numInstances; ++inst) {
                    GLbitfield effStageBit = blockStageBit;
                    if (useInstanceNarrowing &&
                        usedInstanceIndices.count(inst) == 0) {
                        effStageBit = 0;
                    }
                    if (inst == 0) firstInstStageBit = effStageBit;
                    std::string entryName = isBlockArray
                        ? parsedBlockInstanceName(block.name, parsedBlock, inst,
                                                  block.blockArrayDimensions)
                        : block.name;
                    auto existing = std::find_if(
                        programObject->resourceStorageBlocks.begin(),
                        programObject->resourceStorageBlocks.end(),
                        [&](const GLProgramResourceEntry& e) { return e.name == entryName; });
                    if (existing != programObject->resourceStorageBlocks.end()) {
                        existing->referencedBy |= effStageBit;
                        instanceBlockIdxs.push_back(static_cast<GLint>(
                            existing - programObject->resourceStorageBlocks.begin()));
                        if (inst == 0) {
                            firstBlockIdx = static_cast<GLint>(
                                existing - programObject->resourceStorageBlocks.begin());
                        }
                        continue;
                    }
                    anyNew = true;
                    GLProgramResourceEntry entry;
                    entry.name = std::move(entryName);
                    entry.type = 0;
                    // Sprint 8 B Cluster F F1 Day 2 (CKPT74): same
                    // explicit-binding gate as UBO above. Pre-CKPT74
                    // the SSBO path UNCONDITIONALLY added `inst`,
                    // which is correct for explicit binding (b[i]=N+i)
                    // but wrong for implicit (all default to 0).
                    GLint instanceBinding = baseBinding;
                    if (hasExplicitBinding && isBlockArray) {
                        instanceBinding += inst;
                    }
                    entry.location = instanceBinding;
                    entry.binding = hasExplicitBinding ? instanceBinding : -1;
                    entry.offset = static_cast<GLint>(block.byteSize);
                    entry.arraySize = 1;
                    entry.referencedBy = effStageBit;
                    programObject->resourceStorageBlocks.push_back(std::move(entry));
                    instanceBlockIdxs.push_back(static_cast<GLint>(
                        programObject->resourceStorageBlocks.size() - 1));
                    if (inst == 0) {
                        firstBlockIdx = static_cast<GLint>(
                            programObject->resourceStorageBlocks.size() - 1);
                    }
                }
                // Member-level merge runs every stage, even when the
                // block itself was registered by an earlier stage.
                // CTS `geometry_shader.program_resource` declares
                // `Positions` in both VS (writes) and GS (reads) —
                // the VS pass creates `Positions.position[0]` with
                // refby=0x01; the GS pass must still OR in 0x04 on
                // that existing entry so
                // GL_REFERENCED_BY_GEOMETRY_SHADER reports TRUE.
                (void)anyNew;

                // Populate buffer-variable entries for each SSBO member
                // so glGetProgramResourceiv(GL_BUFFER_VARIABLE, ...) can
                // find "BlockName.memberName" — per GL 4.6 §7.3.1.1 the
                // buffer-variable interface enumerates active SSBO
                // members. Names are prefixed with the block TYPE name
                // when the block declaration has an instance name
                // (`} e[2];` or `} d;`); otherwise bare member names.
                for (const auto& member : block.members) {
                    std::string bvName = hasInstance
                        ? (block.name + "." + member.name)
                        : member.name;
                    // GL 4.6 §7.3.1: array members (including
                    // unbounded `data[]` in SSBOs) get the "[0]"
                    // suffix. `member.isArray` covers both sized
                    // and unsized cases — `arraySize > 0` alone
                    // misses unbounded arrays.
                    if (member.isArray) bvName += "[0]";
                    auto bvIt = std::find_if(
                        programObject->resourceBufferVariables.begin(),
                        programObject->resourceBufferVariables.end(),
                        [&](const GLProgramResourceEntry& e) {
                            if (e.name != bvName) {
                                return false;
                            }
                            // Blank names (nameless SPIR-V) identify a
                            // buffer variable only with its block and offset;
                            // so does every name of a program of nameless
                            // modules (the name composed from blank members
                            // is the same for members of different blocks).
                            return (!bvName.empty() &&
                                    !programObject->spirvResourcesNameless) ||
                                   (e.blockIndex == firstBlockIdx &&
                                    e.offset == static_cast<GLint>(member.offset));
                        });
                    GLint bvIndex = -1;
                    if (bvIt != programObject->resourceBufferVariables.end()) {
                        bvIt->type = member.type;
                        bvIt->location = -1;
                        bvIt->offset = static_cast<GLint>(member.offset);
                        bvIt->arraySize = static_cast<GLint>(member.arraySize);
                        bvIt->isArray = member.isArray;
                        bvIt->blockIndex = firstBlockIdx;
                        bvIt->referencedBy |= firstInstStageBit;
                        bvIt->isRowMajor = member.isRowMajor;
                        bvIt->arrayStride = member.arrayStride;
                        bvIt->matrixStride = member.matrixStride;
                        bvIt->topLevelArraySize = member.topLevelArraySize;
                        bvIt->topLevelArrayStride = member.topLevelArrayStride;
                        bvIndex = static_cast<GLint>(bvIt - programObject->resourceBufferVariables.begin());
                    } else {
                        GLProgramResourceEntry bv;
                        bv.name = std::move(bvName);
                        bv.type = member.type;
                        bv.location = -1;
                        bv.offset = static_cast<GLint>(member.offset);
                        bv.arraySize = static_cast<GLint>(member.arraySize);
                        bv.isArray = member.isArray;
                        bv.blockIndex = firstBlockIdx;
                        bv.referencedBy = firstInstStageBit;
                        bv.isRowMajor = member.isRowMajor;
                        bv.arrayStride = member.arrayStride;
                        bv.matrixStride = member.matrixStride;
                        bv.topLevelArraySize = member.topLevelArraySize;
                        bv.topLevelArrayStride = member.topLevelArrayStride;
                        programObject->resourceBufferVariables.push_back(std::move(bv));
                        bvIndex = static_cast<GLint>(programObject->resourceBufferVariables.size() - 1);
                    }
                    // Record the member's index in the containing
                    // block's active-variables list so
                    // GL_NUM_ACTIVE_VARIABLES / GL_ACTIVE_VARIABLES
                    // queries on the block return the right data.
                    // Every instance of an arrayed block lists the member
                    // (GL 4.6 7.3.1); de-dupe across stages.
                    for (GLint instanceIndex : instanceBlockIdxs) {
                        if (instanceIndex < 0
                            || static_cast<std::size_t>(instanceIndex) >= programObject->resourceStorageBlocks.size()) {
                            continue;
                        }
                        auto& blockEntry = programObject->resourceStorageBlocks[instanceIndex];
                        if (std::find(blockEntry.activeVariables.begin(),
                                      blockEntry.activeVariables.end(),
                                      bvIndex) == blockEntry.activeVariables.end()) {
                            blockEntry.activeVariables.push_back(bvIndex);
                        }
                    }
                }
            }

            for (const auto& [_, parsed] : parsedBlocks) {
                if (!parsed.instanceIsArray) {
                    continue;
                }
                const int numInstances = parsedBlockInstanceCount(&parsed, 0);
                for (int inst = 0; inst < numInstances; ++inst) {
                    std::string entryName =
                        parsedBlockInstanceName(parsed.name, &parsed, inst, {});
                    const auto existing = std::find_if(
                        programObject->resourceStorageBlocks.begin(),
                        programObject->resourceStorageBlocks.end(),
                        [&](const GLProgramResourceEntry& e) {
                            return e.name == entryName;
                        });
                    if (existing != programObject->resourceStorageBlocks.end()) {
                        existing->referencedBy |= stageBit;
                        if (parsed.hasExplicitBinding) {
                            existing->location =
                                static_cast<GLint>(parsed.explicitBinding + inst);
                        }
                        continue;
                    }
                    GLProgramResourceEntry entry;
                    entry.name = std::move(entryName);
                    entry.type = 0;
                    entry.location = parsed.hasExplicitBinding
                        ? static_cast<GLint>(parsed.explicitBinding + inst)
                        : 0;
                    entry.offset = 0;
                    entry.arraySize = 1;
                    entry.referencedBy = stageBit;
                    programObject->resourceStorageBlocks.push_back(std::move(entry));
                }
            }
        };
        static const std::string ssboEmptySrc;
        const std::string& ssboVsSrc = vertexShader ? vertexShader->source : ssboEmptySrc;
        const std::string& ssboFsSrc = fragmentShader ? fragmentShader->source : ssboEmptySrc;
        const std::string& ssboGsSrc = geometryShader ? geometryShader->source : ssboEmptySrc;
        const std::string& ssboCsSrc = computeShader ? computeShader->source : ssboEmptySrc;
        mergeStorageBlocks(programObject->vertexReflection.storageBuffers, 0x01, ssboVsSrc);
        mergeStorageBlocks(programObject->fragmentReflection.storageBuffers, 0x02, ssboFsSrc);
        mergeStorageBlocks(programObject->geometryReflection.storageBuffers, 0x04, ssboGsSrc);
        mergeStorageBlocks(programObject->computeReflection.storageBuffers, 0x20, ssboCsSrc);
        // Tess stages — symmetric to mergeBlocks above. TCS/TES SSBO
        // resources need this path so glGetProgramResourceIndex(po,
        // GL_SHADER_STORAGE_BLOCK, "tc_shader_storage_block1") finds
        // them.
        const std::string& ssboTcsSrc = tessControlShader ? tessControlShader->source : ssboEmptySrc;
        const std::string& ssboTesSrc = tessEvalShader ? tessEvalShader->source : ssboEmptySrc;
        mergeStorageBlocks(programObject->tessControlReflection.storageBuffers, 0x08, ssboTcsSrc);
        mergeStorageBlocks(programObject->tessEvalAsComputeReflection.storageBuffers, 0x10, ssboTesSrc);
        // GL_EXT_mesh_shader: the task and mesh stages' storage blocks.
        if (programObject->isMeshPipelineProgram()) {
            mergeStorageBlocks(programObject->meshPipeline.taskReflection.storageBuffers, 0x40,
                               taskStageShader != nullptr ? taskStageShader->source
                                                          : ssboEmptySrc);
            mergeStorageBlocks(programObject->meshPipeline.meshReflection.storageBuffers, 0x80,
                               meshStageShader != nullptr ? meshStageShader->source
                                                          : ssboEmptySrc);
        }

        // GS reflection: the geometry shader is CPU-emulated — we
        // don't yet run SPIRV-Cross on it to produce a MSL
        // reflection struct, so block-scoped resources (uniform
        // blocks, SSBOs, buffer variables) can't yet tell us
        // "does the GS use this block". Scalar uniforms are
        // already handled via the per-stage scanner's
        // `declaredUniforms` (see computeStageMask above), which
        // gives us an accurate GEOMETRY_SHADER bit for those.
        // Block-scoped REFERENCED_BY_GEOMETRY_SHADER queries stay
        // conservative until GS reflection lands — the CTS
        // program_resource test carries that on the backlog.

        // Post-pass: fix any remaining uint→bool member types that weren't
        // detected during the stage that first created the members. This
        // happens when a linked SPIR-V includes a block in both stages but
        // the block is only declared in one stage's GLSL source.
        for (auto& u : programObject->resourceUniforms) {
            if (u.blockIndex < 0) continue;
            if (u.type != GL_UNSIGNED_INT && u.type != GL_UNSIGNED_INT_VEC2 &&
                u.type != GL_UNSIGNED_INT_VEC3 && u.type != GL_UNSIGNED_INT_VEC4) continue;
            // Find the block name for this uniform.
            const auto& blockEntry = programObject->resourceUniformBlocks[u.blockIndex];
            // Strip array suffix from block name for detection.
            std::string baseName = blockEntry.name;
            auto bracket = baseName.find('[');
            if (bracket != std::string::npos) baseName = baseName.substr(0, bracket);
            // Extract member name: for instanced blocks "Block.member" → "member",
            // for non-instanced blocks "member" stays as is.
            std::string memberName = u.name;
            // Strip trailing "[0]" from arrays
            if (memberName.size() > 3 && memberName.substr(memberName.size()-3) == "[0]") {
                memberName = memberName.substr(0, memberName.size()-3);
            }
            // For instanced blocks, strip "BlockName." prefix
            std::string prefix = baseName + ".";
            if (memberName.size() > prefix.size() &&
                memberName.substr(0, prefix.size()) == prefix) {
                memberName = memberName.substr(prefix.size());
            }
            // Try both VS and FS sources.
            GLenum boolType = detectBoolMemberType(vsSrc, baseName, memberName);
            if (boolType == 0) {
                boolType = detectBoolMemberType(fsSrc, baseName, memberName);
            }
            if (boolType != 0) {
                u.type = boolType;
            }
        }
    }

    auto parsedFallbackBlockInstanceCount =
        [](const ParsedInterfaceBlockForValidation* parsed,
           std::uint32_t reflectedCount) -> int {
            if (parsed != nullptr && parsed->instanceIsArray) {
                return std::max(1, parsed->instanceArraySize);
            }
            return reflectedCount > 0 ? static_cast<int>(reflectedCount) : 1;
        };
    auto parsedFallbackBlockInstanceName =
        [](const std::string& baseName,
           const ParsedInterfaceBlockForValidation* parsed,
           int linearIndex) {
            std::string out = baseName;
            if (parsed == nullptr ||
                !parsed->instanceIsArray ||
                parsed->instanceArrayDimensions.empty()) {
                out += "[" + std::to_string(linearIndex) + "]";
                return out;
            }
            std::vector<int> indices(parsed->instanceArrayDimensions.size(), 0);
            int remain = linearIndex;
            for (std::size_t rev = parsed->instanceArrayDimensions.size(); rev > 0; --rev) {
                const std::size_t dimIndex = rev - 1;
                const int dim = std::max(1, parsed->instanceArrayDimensions[dimIndex]);
                indices[dimIndex] = remain % dim;
                remain /= dim;
            }
            for (int idx : indices) {
                out += "[" + std::to_string(idx) + "]";
            }
            return out;
        };

    auto addParsedBlockArrayResources =
        [&](const std::string& source, GLbitfield stageBit, bool storage) {
            const auto parsedBlocks = storage
                ? parseShaderStorageBlocksForValidation(source)
                : parseUniformBlocksForValidation(source);
            auto& table = storage
                ? programObject->resourceStorageBlocks
                : programObject->resourceUniformBlocks;
            const bool sourceCanImplyStageReference = storage;
            for (const auto& parsed : parsedBlocks) {
                if (!parsed.instanceIsArray) {
                    continue;
                }
                const int numInstances = parsedFallbackBlockInstanceCount(&parsed, 0);
                for (int inst = 0; inst < numInstances; ++inst) {
                    std::string entryName =
                        parsedFallbackBlockInstanceName(parsed.name, &parsed, inst);
                    auto existing = std::find_if(
                        table.begin(),
                        table.end(),
                        [&](const GLProgramResourceEntry& e) {
                            return e.name == entryName;
                        });
                    const GLint binding = parsed.hasExplicitBinding
                        ? static_cast<GLint>(parsed.explicitBinding + inst)
                        : 0;
                    if (existing != table.end()) {
                        if (sourceCanImplyStageReference) {
                            existing->referencedBy |= stageBit;
                        }
                        existing->location = binding;
                        continue;
                    }
                    GLProgramResourceEntry entry;
                    entry.name = std::move(entryName);
                    entry.type = 0;
                    entry.location = binding;
                    entry.offset = 0;
                    entry.arraySize = 1;
                    entry.referencedBy =
                        sourceCanImplyStageReference ? stageBit : 0;
                    table.push_back(std::move(entry));
                }
            }
        };
    static const std::string fallbackEmptySource;
    const std::string& fallbackVsSrc = vertexShader ? vertexShader->source : fallbackEmptySource;
    const std::string& fallbackFsSrc = fragmentShader ? fragmentShader->source : fallbackEmptySource;
    const std::string& fallbackGsSrc = geometryShader ? geometryShader->source : fallbackEmptySource;
    const std::string& fallbackCsSrc = computeShader ? computeShader->source : fallbackEmptySource;
    const std::string& fallbackTcsSrc = tessControlShader ? tessControlShader->source : fallbackEmptySource;
    const std::string& fallbackTesSrc = tessEvalShader ? tessEvalShader->source : fallbackEmptySource;
    addParsedBlockArrayResources(fallbackVsSrc, 0x01, false);
    addParsedBlockArrayResources(fallbackFsSrc, 0x02, false);
    addParsedBlockArrayResources(fallbackGsSrc, 0x04, false);
    addParsedBlockArrayResources(fallbackTcsSrc, 0x08, false);
    addParsedBlockArrayResources(fallbackTesSrc, 0x10, false);
    addParsedBlockArrayResources(fallbackCsSrc, 0x20, false);
    addParsedBlockArrayResources(fallbackVsSrc, 0x01, true);
    addParsedBlockArrayResources(fallbackFsSrc, 0x02, true);
    addParsedBlockArrayResources(fallbackGsSrc, 0x04, true);
    addParsedBlockArrayResources(fallbackTcsSrc, 0x08, true);
    addParsedBlockArrayResources(fallbackTesSrc, 0x10, true);
    addParsedBlockArrayResources(fallbackCsSrc, 0x20, true);
    if (programObject->isMeshPipelineProgram()) {
        const std::string& fallbackTaskSrc =
            taskStageShader != nullptr ? taskStageShader->source : fallbackEmptySource;
        const std::string& fallbackMeshSrc =
            meshStageShader != nullptr ? meshStageShader->source : fallbackEmptySource;
        addParsedBlockArrayResources(fallbackTaskSrc, 0x40, false);
        addParsedBlockArrayResources(fallbackMeshSrc, 0x80, false);
        addParsedBlockArrayResources(fallbackTaskSrc, 0x40, true);
        addParsedBlockArrayResources(fallbackMeshSrc, 0x80, true);
    }

    // The link-local module carries these execution modes already, but publish
    // from the resolved plan at the final commit point so no partial ARB
    // request state can leak through a failed link.
    if (hasGeometryShader4LinkView) {
        programObject->gsPresent = true;
        programObject->gsInputTopology = geometryShader4LinkPlan.inputType;
        programObject->gsOutputTopology = geometryShader4LinkPlan.outputType;
        programObject->gsMaxVertices = static_cast<std::uint32_t>(
            geometryShader4LinkPlan.verticesOut);
    }

    ++programObject->executableGeneration;
    if (programObject->executableGeneration == 0) {
        programObject->executableGeneration = 1;
    }
    // S25 state_resolve lever: this relink rebuilt the program's MSL (the
    // executableGeneration bump is the canonical relink signal). Drop any
    // MSL-FNV memo entry referencing the program's MSL string objects so a
    // same-buffer relink (std::string::operator= can reuse capacity on a
    // same/shorter reassign → {ptr,size,data} identity ABA) cannot serve a
    // stale key. This is the single relink chokepoint → O(1), no per-draw cost,
    // string-semantics-independent. (Production has no P1 backstop — P1 is
    // gate-only/default-OFF — so the relink ABA must be closed structurally.)
    if (impl_->frameGraph != nullptr) {
        impl_->frameGraph->invalidateMslHashMemoForStringObject(
            &programObject->vertexMSL);
        impl_->frameGraph->invalidateMslHashMemoForStringObject(
            &programObject->fragmentMSL);
        impl_->frameGraph->invalidateMslHashMemoForStringObject(
            &programObject->gsPassThroughVertexMSL);
        impl_->frameGraph->invalidateMslHashMemoForStringObject(
            &programObject->gsPassThroughFragmentMSL);
    }

    // GL 4.6 core section 7.3.1 (and GL 2.1 section 2.15.3): an attribute
    // the compiler and linker determine is never accessed when the vertex
    // shader runs, one declared and never used, is not an active attribute
    // and not a resource of the program input interface. The vertex stage's
    // module names the inputs its entry point's call tree reads; the other
    // declared inputs leave the attribute table and the program inputs here,
    // after the link assigned every location and translated the stages, so
    // no other input moves. A stage made of several shaders, a SPIR-V
    // binary (whose active inputs are its entry point's interface) or a
    // module that cannot be read keeps every input.
    if (vertexShader != nullptr && vertexShaderObjects.size() == 1 &&
        vertexShaderObjects.front() == vertexShader &&
        !vertexShader->isSpirvBinary && !vertexShader->spirv.empty() &&
        !programObject->attributes.empty()) {
        std::unordered_set<std::string> readInputs;
        bool vertexModuleRead = false;
        try {
            spirv_cross::Compiler vertexModule(vertexShader->spirv.data(),
                                               vertexShader->spirv.size());
            for (const spirv_cross::VariableID id :
                 vertexModule.get_active_interface_variables()) {
                if (vertexModule.get_storage_class(id) ==
                        spv::StorageClassInput &&
                    !vertexModule.has_decoration(id, spv::DecorationBuiltIn)) {
                    readInputs.insert(vertexModule.get_name(id));
                }
            }
            vertexModuleRead = true;
        } catch (...) {
        }
        if (vertexModuleRead) {
            std::unordered_set<std::string> unreadInputs;
            for (const GLShaderDeclaration& input :
                 vertexShader->declaredInputs) {
                if (!input.name.empty() &&
                    input.name.compare(0, 3, "gl_") != 0 &&
                    readInputs.count(input.name) == 0) {
                    unreadInputs.insert(input.name);
                }
            }
            if (!unreadInputs.empty()) {
                auto& attributes = programObject->attributes;
                attributes.erase(
                    std::remove_if(
                        attributes.begin(), attributes.end(),
                        [&](const GLProgramAttributeInfo& attrib) {
                            return !attrib.conventionalBuiltin &&
                                unreadInputs.count(attrib.name) != 0;
                        }),
                    attributes.end());
                auto& inputs = programObject->resourceInputs;
                inputs.erase(
                    std::remove_if(
                        inputs.begin(), inputs.end(),
                        [&](const GLProgramResourceEntry& entry) {
                            if (entry.referencedBy != 0x01) {
                                return false;
                            }
                            const std::size_t bracket = entry.name.find('[');
                            return unreadInputs.count(
                                       bracket == std::string::npos
                                           ? entry.name
                                           : entry.name.substr(0, bracket)) != 0;
                        }),
                    inputs.end());
            }
        }
    }

    programObject->lastLinkSucceeded = true;
    failedRelinkGuard.release();
    return true;
}
