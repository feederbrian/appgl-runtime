// This file is textually included by GLContextShader.inc.mm. Do not compile it directly.
// GL 4.6 section 7.5 (program binaries): the one binary format the runtime
// publishes, GetProgramBinary and ProgramBinary, and the record of the inputs
// of each successful link that the format is made from.

namespace {

// A program binary of the runtime's format holds the inputs of the link that
// made the program's executable, and ProgramBinary links them again through
// the ordinary link: the reflection, the default uniform values and the Metal
// pipeline state are rebuilt the way a link builds them, never read back from
// the binary. All integers are little-endian.
//   header   (40 bytes) the magic "AGPB", the format version, the identity of
//            the library build (16 bytes, its LC_UUID), a configuration word
//            (bit 0: the compatibility profile), the payload length and an
//            FNV-1a 64-bit hash of the payload;
//   payload  each shader the link read, in attachment order (its stage, then
//            its compiled source text and include search points, or its
//            SPIR-V module, entry point and specialization constants), the
//            attribute and fragment output binding requests, the transform
//            feedback varyings and buffer mode, PROGRAM_SEPARABLE, the
//            ARB_geometry_shader4 parameters and, when a shader can include
//            named strings, the named strings.
constexpr std::uint32_t kProgramBinaryMagic = 0x42504741u;  // "AGPB"
constexpr std::uint32_t kProgramBinaryFormatVersion = 1u;
constexpr std::size_t kProgramBinaryHeaderBytes = 40;
constexpr std::uint32_t kProgramBinaryUnitSource = 0u;
constexpr std::uint32_t kProgramBinaryUnitSpirv = 1u;

// The identity of this build of the library: the LC_UUID of the image that
// holds this code. The linker derives it from the linked contents, so a binary
// made by another build carries another identity, and its load fails (section
// 7.5: a load may fail after a change in the software configuration).
const std::array<std::uint8_t, 16>& programBinaryBuildIdentity() {
    static const char kIdentityAnchor = 0;
    static const std::array<std::uint8_t, 16> identity = [] {
        std::array<std::uint8_t, 16> value{};
        Dl_info info{};
        if (dladdr(&kIdentityAnchor, &info) == 0 || info.dli_fbase == nullptr) {
            return value;
        }
        const auto* header = static_cast<const mach_header_64*>(info.dli_fbase);
        if (header->magic != MH_MAGIC_64) {
            return value;
        }
        const auto* cursor = reinterpret_cast<const std::uint8_t*>(header + 1);
        for (std::uint32_t i = 0; i < header->ncmds; ++i) {
            const auto* command = reinterpret_cast<const load_command*>(cursor);
            if (command->cmd == LC_UUID) {
                const auto* uuid = reinterpret_cast<const uuid_command*>(cursor);
                std::memcpy(value.data(), uuid->uuid, value.size());
                break;
            }
            cursor += command->cmdsize;
        }
        return value;
    }();
    return identity;
}

// Bit 0: the context's shaders compile under the compatibility profile's
// rules. A binary made under the other profile's rules is not loaded.
std::uint32_t programBinaryConfiguration() {
    return appglCompatProfileEnabled() ? 1u : 0u;
}

std::uint64_t programBinaryPayloadHash(const std::uint8_t* data, std::size_t size) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 0x100000001b3ull;
    }
    return hash;
}

struct ProgramBinaryWriter {
    std::vector<std::uint8_t>& bytes;

    void u32(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<std::uint8_t>((value >> shift) & 0xffu));
        }
    }
    void u64(std::uint64_t value) {
        u32(static_cast<std::uint32_t>(value & 0xffffffffull));
        u32(static_cast<std::uint32_t>(value >> 32));
    }
    void text(const std::string& value) {
        u32(static_cast<std::uint32_t>(value.size()));
        bytes.insert(bytes.end(), value.begin(), value.end());
    }
};

// Reads what ProgramBinaryWriter wrote. Any read past the end, or a count
// larger than the bytes left could hold, marks the binary damaged (ok false)
// and every later read answers zero.
struct ProgramBinaryReader {
    const std::uint8_t* cursor = nullptr;
    std::size_t left = 0;
    bool ok = true;

    std::uint32_t u32() {
        if (!ok || left < 4) {
            ok = false;
            return 0;
        }
        const std::uint32_t value = static_cast<std::uint32_t>(cursor[0]) |
            (static_cast<std::uint32_t>(cursor[1]) << 8) |
            (static_cast<std::uint32_t>(cursor[2]) << 16) |
            (static_cast<std::uint32_t>(cursor[3]) << 24);
        cursor += 4;
        left -= 4;
        return value;
    }
    std::uint64_t u64() {
        const std::uint64_t low = u32();
        const std::uint64_t high = u32();
        return low | (high << 32);
    }
    // A count of items each at least `itemBytes` long.
    std::uint32_t count(std::size_t itemBytes) {
        const std::uint32_t value = u32();
        if (ok && value > left / itemBytes) {
            ok = false;
            return 0;
        }
        return value;
    }
    std::string text() {
        const std::uint32_t size = u32();
        if (!ok || size > left) {
            ok = false;
            return std::string();
        }
        std::string value(reinterpret_cast<const char*>(cursor), size);
        cursor += size;
        left -= size;
        return value;
    }
    void skip(std::size_t size) {
        if (!ok || size > left) {
            ok = false;
            return;
        }
        cursor += size;
        left -= size;
    }
};

// The stages a binary's shader may have: the ones CreateShader takes in this
// context (the task and mesh stages only where they are available).
bool programBinaryStageAvailable(GLenum stage, bool meshStagesAvailable) {
    switch (stage) {
        case GL_VERTEX_SHADER:
        case GL_TESS_CONTROL_SHADER:
        case GL_TESS_EVALUATION_SHADER:
        case GL_GEOMETRY_SHADER:
        case GL_FRAGMENT_SHADER:
        case GL_COMPUTE_SHADER:
            return true;
        case GL_TASK_SHADER_EXT:
        case GL_MESH_SHADER_EXT:
            return meshStagesAvailable;
        default:
            return false;
    }
}

// The inputs the link of `program` reads, taken before the link runs: the
// attached shaders as they are compiled (their compiled text, not text a later
// ShaderSource left pending), the binding requests, the transform feedback
// varyings the link uses (the application's list, also while the last link
// took its layout from the shader's xfb qualifiers), PROGRAM_SEPARABLE and the
// ARB_geometry_shader4 parameters.
std::shared_ptr<GLProgramBinaryLinkInputs> captureProgramLinkInputs(
    const GLProgramObject& program,
    GLObjectStore& objects,
    const std::map<std::string, std::string>& namedStrings) {
    auto inputs = std::make_shared<GLProgramBinaryLinkInputs>();
    bool mayIncludeNamedStrings = false;
    inputs->units.reserve(program.attachedShaders.size());
    for (GLuint shaderId : program.attachedShaders) {
        const GLShaderObject* shader = objects.shaders().get(shaderId);
        if (shader == nullptr) {
            continue;
        }
        GLProgramBinaryUnit unit;
        unit.stage = shader->stage;
        unit.spirvModule = shader->isSpirvBinary;
        if (shader->isSpirvBinary) {
            unit.spirv = shader->spirv;
            unit.spirvEntryPoint = shader->spirvEntryPoint;
            unit.spirvSpecializationConstants.assign(
                shader->spirvSpecializationConstants.begin(),
                shader->spirvSpecializationConstants.end());
            std::sort(unit.spirvSpecializationConstants.begin(),
                      unit.spirvSpecializationConstants.end());
        } else {
            unit.source = shader->source;
            unit.includeSearchPaths = shader->includeSearchPaths;
            mayIncludeNamedStrings = mayIncludeNamedStrings ||
                !shader->includeSearchPaths.empty() ||
                shader->source.find("include") != std::string::npos;
        }
        inputs->units.push_back(std::move(unit));
    }
    auto sortedRequests = [](const std::unordered_map<std::string, GLuint>& requests) {
        std::vector<std::pair<std::string, GLuint>> list(requests.begin(), requests.end());
        std::sort(list.begin(), list.end());
        return list;
    };
    inputs->attribLocations = sortedRequests(program.requestedAttribLocations);
    inputs->fragDataLocations = sortedRequests(program.requestedFragDataLocations);
    inputs->fragDataLocationIndices =
        sortedRequests(program.requestedFragDataLocationIndices);
    inputs->transformFeedbackVaryings = program.tfLayoutFromShader
        ? program.tfApiVaryingNames
        : program.transformFeedbackVaryingNames;
    inputs->transformFeedbackBufferMode = program.tfLayoutFromShader
        ? program.tfApiBufferMode
        : program.transformFeedbackBufferMode;
    inputs->separable = program.separable;
    inputs->geometryInputType = program.arbGeometryShader4.inputType;
    inputs->geometryOutputType = program.arbGeometryShader4.outputType;
    inputs->geometryVerticesOut = program.arbGeometryShader4.verticesOut;
    if (mayIncludeNamedStrings && !namedStrings.empty()) {
        inputs->namedStringsKept = true;
        inputs->namedStrings.assign(namedStrings.begin(), namedStrings.end());
    }
    return inputs;
}

std::vector<std::uint8_t> serializeProgramBinary(const GLProgramBinaryLinkInputs& inputs) {
    std::vector<std::uint8_t> payload;
    ProgramBinaryWriter out{payload};
    out.u32(static_cast<std::uint32_t>(inputs.units.size()));
    for (const GLProgramBinaryUnit& unit : inputs.units) {
        out.u32(unit.stage);
        out.u32(unit.spirvModule ? kProgramBinaryUnitSpirv : kProgramBinaryUnitSource);
        out.text(unit.source);
        out.u32(static_cast<std::uint32_t>(unit.includeSearchPaths.size()));
        for (const std::string& path : unit.includeSearchPaths) {
            out.text(path);
        }
        out.u32(static_cast<std::uint32_t>(unit.spirv.size()));
        for (std::uint32_t word : unit.spirv) {
            out.u32(word);
        }
        out.text(unit.spirvEntryPoint);
        out.u32(static_cast<std::uint32_t>(unit.spirvSpecializationConstants.size()));
        for (const auto& constant : unit.spirvSpecializationConstants) {
            out.u32(constant.first);
            out.u32(constant.second);
        }
    }
    auto writeRequests = [&out](const std::vector<std::pair<std::string, GLuint>>& list) {
        out.u32(static_cast<std::uint32_t>(list.size()));
        for (const auto& request : list) {
            out.text(request.first);
            out.u32(request.second);
        }
    };
    writeRequests(inputs.attribLocations);
    writeRequests(inputs.fragDataLocations);
    writeRequests(inputs.fragDataLocationIndices);
    out.u32(inputs.transformFeedbackBufferMode);
    out.u32(static_cast<std::uint32_t>(inputs.transformFeedbackVaryings.size()));
    for (const std::string& name : inputs.transformFeedbackVaryings) {
        out.text(name);
    }
    out.u32(inputs.separable ? 1u : 0u);
    out.u32(inputs.geometryInputType);
    out.u32(inputs.geometryOutputType);
    out.u32(static_cast<std::uint32_t>(inputs.geometryVerticesOut));
    out.u32(inputs.namedStringsKept ? 1u : 0u);
    out.u32(static_cast<std::uint32_t>(inputs.namedStrings.size()));
    for (const auto& namedString : inputs.namedStrings) {
        out.text(namedString.first);
        out.text(namedString.second);
    }

    std::vector<std::uint8_t> bytes;
    bytes.reserve(kProgramBinaryHeaderBytes + payload.size());
    ProgramBinaryWriter header{bytes};
    header.u32(kProgramBinaryMagic);
    header.u32(kProgramBinaryFormatVersion);
    const std::array<std::uint8_t, 16>& identity = programBinaryBuildIdentity();
    bytes.insert(bytes.end(), identity.begin(), identity.end());
    header.u32(programBinaryConfiguration());
    header.u32(static_cast<std::uint32_t>(payload.size()));
    header.u64(programBinaryPayloadHash(payload.data(), payload.size()));
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return bytes;
}

// Reads a binary GetProgramBinary of this build returned, at the length it
// returned. Anything else is not such a binary, and section 7.5 makes its
// load fail: false, with the reason in `failure`.
bool parseProgramBinary(const void* binary,
                        GLsizei length,
                        bool meshStagesAvailable,
                        GLProgramBinaryLinkInputs& inputs,
                        std::string& failure) {
    if (binary == nullptr ||
        static_cast<std::size_t>(length) < kProgramBinaryHeaderBytes) {
        failure = "the binary is shorter than the format's header";
        return false;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(binary);
    ProgramBinaryReader header{bytes, kProgramBinaryHeaderBytes};
    const std::uint32_t magic = header.u32();
    const std::uint32_t version = header.u32();
    if (magic != kProgramBinaryMagic || version != kProgramBinaryFormatVersion) {
        failure = "the binary is not of this format and version";
        return false;
    }
    std::array<std::uint8_t, 16> identity{};
    std::memcpy(identity.data(), header.cursor, identity.size());
    header.skip(identity.size());
    if (identity != programBinaryBuildIdentity()) {
        failure = "the binary was made by another build of the library";
        return false;
    }
    if (header.u32() != programBinaryConfiguration()) {
        failure = "the binary was made under the other profile's shader rules";
        return false;
    }
    const std::uint32_t payloadBytes = header.u32();
    const std::uint64_t payloadHash = header.u64();
    const std::uint8_t* payload = bytes + kProgramBinaryHeaderBytes;
    if (static_cast<std::size_t>(length) - kProgramBinaryHeaderBytes != payloadBytes ||
        programBinaryPayloadHash(payload, payloadBytes) != payloadHash) {
        failure = "the binary is not the length or the contents GetProgramBinary returned";
        return false;
    }
    ProgramBinaryReader in{payload, payloadBytes};
    // A shader record is at least seven 4-byte fields long.
    const std::uint32_t unitCount = in.count(28);
    for (std::uint32_t i = 0; in.ok && i < unitCount; ++i) {
        GLProgramBinaryUnit unit;
        unit.stage = in.u32();
        const std::uint32_t kind = in.u32();
        if (kind != kProgramBinaryUnitSource && kind != kProgramBinaryUnitSpirv) {
            in.ok = false;
        }
        unit.spirvModule = kind == kProgramBinaryUnitSpirv;
        unit.source = in.text();
        const std::uint32_t pathCount = in.count(4);
        for (std::uint32_t p = 0; in.ok && p < pathCount; ++p) {
            unit.includeSearchPaths.push_back(in.text());
        }
        const std::uint32_t wordCount = in.count(4);
        unit.spirv.reserve(in.ok ? wordCount : 0);
        for (std::uint32_t w = 0; in.ok && w < wordCount; ++w) {
            unit.spirv.push_back(in.u32());
        }
        unit.spirvEntryPoint = in.text();
        const std::uint32_t constantCount = in.count(8);
        for (std::uint32_t c = 0; in.ok && c < constantCount; ++c) {
            const std::uint32_t constantId = in.u32();
            const std::uint32_t constantValue = in.u32();
            unit.spirvSpecializationConstants.emplace_back(constantId, constantValue);
        }
        if (in.ok && !programBinaryStageAvailable(unit.stage, meshStagesAvailable)) {
            failure = "the binary holds a shader stage this context does not have";
            return false;
        }
        inputs.units.push_back(std::move(unit));
    }
    auto readRequests = [&in](std::vector<std::pair<std::string, GLuint>>& list) {
        const std::uint32_t requestCount = in.count(8);
        for (std::uint32_t r = 0; in.ok && r < requestCount; ++r) {
            std::string name = in.text();
            const GLuint index = in.u32();
            list.emplace_back(std::move(name), index);
        }
    };
    readRequests(inputs.attribLocations);
    readRequests(inputs.fragDataLocations);
    readRequests(inputs.fragDataLocationIndices);
    inputs.transformFeedbackBufferMode = in.u32();
    const std::uint32_t varyingCount = in.count(4);
    for (std::uint32_t v = 0; in.ok && v < varyingCount; ++v) {
        inputs.transformFeedbackVaryings.push_back(in.text());
    }
    inputs.separable = in.u32() != 0;
    inputs.geometryInputType = in.u32();
    inputs.geometryOutputType = in.u32();
    inputs.geometryVerticesOut = static_cast<GLint>(in.u32());
    inputs.namedStringsKept = in.u32() != 0;
    const std::uint32_t namedStringCount = in.count(8);
    for (std::uint32_t n = 0; in.ok && n < namedStringCount; ++n) {
        std::string path = in.text();
        std::string text = in.text();
        inputs.namedStrings.emplace_back(std::move(path), std::move(text));
    }
    if (!in.ok || in.left != 0) {
        failure = "the binary's contents are damaged";
        return false;
    }
    return true;
}

// The program binary of `program`'s executable, made on the first request
// after each successful link or load.
const std::vector<std::uint8_t>& programBinaryBytes(const GLProgramObject& program) {
    if (program.binaryBytes.empty() && program.binaryLinkInputs != nullptr) {
        program.binaryBytes = serializeProgramBinary(*program.binaryLinkInputs);
    }
    return program.binaryBytes;
}

// PROGRAM_BINARY_LENGTH: zero while the program has no successfully linked
// executable (section 7.5).
GLint programBinaryLength(const GLProgramObject& program) {
    if (!program.lastLinkSucceeded || program.binaryLinkInputs == nullptr) {
        return 0;
    }
    const std::size_t size = programBinaryBytes(program).size();
    return size > static_cast<std::size_t>(std::numeric_limits<GLint>::max())
        ? std::numeric_limits<GLint>::max()
        : static_cast<GLint>(size);
}

// After a link or a load: a successful one keeps the inputs it linked for
// GetProgramBinary and puts PROGRAM_BINARY_RETRIEVABLE_HINT's request into
// effect (sections 7.3 and 7.5); a failed one leaves no binary to return.
void recordProgramBinaryLinkResult(GLProgramObject& program,
                                   std::shared_ptr<const GLProgramBinaryLinkInputs> inputs) {
    program.binaryBytes.clear();
    if (inputs != nullptr && program.lastLinkSucceeded) {
        program.binaryLinkInputs = std::move(inputs);
        program.binaryRetrievableHint = program.binaryRetrievableHintRequested;
        return;
    }
    program.binaryLinkInputs.reset();
}

}  // namespace

bool GLContext::linkProgram(GLuint program) {
    GLProgramObject* programObject = impl_->objects->programs().get(program);
    if (programObject == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Section 7.5: GetProgramBinary returns the program as this link makes
    // it. The inputs the link reads are taken before it runs and kept with the
    // executable when it succeeds.
    std::shared_ptr<GLProgramBinaryLinkInputs> inputs =
        captureProgramLinkInputs(*programObject, *impl_->objects, impl_->namedStrings);
    const bool linked = linkProgramExecutable(program);
    // The stages a program bound through GL_EXT_separate_shader_objects
    // holds may have changed.
    impl_->refreshExtDrawBindings();
    if (GLProgramObject* linkedObject = impl_->objects->programs().get(program)) {
        recordProgramBinaryLinkResult(
            *linkedObject,
            linked ? std::shared_ptr<const GLProgramBinaryLinkInputs>(std::move(inputs))
                   : nullptr);
    }
    return linked;
}

bool GLContext::getProgramBinary(GLuint program,
                                 GLsizei bufSize,
                                 GLsizei* length,
                                 GLenum* binaryFormat,
                                 void* binary) {
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramObject* object = impl_->objects->programs().get(program);
    if (object == nullptr) {
        pushError(isShader(program) ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
        return false;
    }
    if (bufSize < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // A program that has not been linked successfully has no binary.
    if (!object->lastLinkSucceeded || object->binaryLinkInputs == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const std::vector<std::uint8_t>& bytes = programBinaryBytes(*object);
    if (bytes.size() > static_cast<std::size_t>(bufSize)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (binary != nullptr && !bytes.empty()) {
        std::memcpy(binary, bytes.data(), bytes.size());
    }
    if (length != nullptr) {
        *length = static_cast<GLsizei>(bytes.size());
    }
    if (binaryFormat != nullptr) {
        *binaryFormat = kAppglProgramBinaryFormat;
    }
    return true;
}

bool GLContext::programBinary(GLuint program,
                              GLenum binaryFormat,
                              const void* binary,
                              GLsizei length) {
    if (immediateModeActiveCompat()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    if (impl_->objects->programs().get(program) == nullptr) {
        pushError(isShader(program) ? GL_INVALID_OPERATION : GL_INVALID_VALUE);
        return false;
    }
    if (binaryFormat != kAppglProgramBinaryFormat) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    if (length < 0) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    // Section 13.3.2: as for LinkProgram, a program that transform feedback
    // is recording with cannot be loaded.
    if (isTransformFeedbackActive() && program == impl_->state->currentProgram()) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    const bool meshStagesAvailable =
        impl_->capabilities != nullptr && impl_->capabilities->meshShaderStagesAvailable();
    GLProgramBinaryLinkInputs inputs;
    std::string failure;
    if (!parseProgramBinary(binary, length, meshStagesAvailable, inputs, failure)) {
        return linkProgramFromBinaryInputs(program, nullptr, failure);
    }
    return linkProgramFromBinaryInputs(program, &inputs, std::string());
}

bool GLContext::linkProgramFromBinaryInputs(GLuint program,
                                            const GLProgramBinaryLinkInputs* inputs,
                                            const std::string& failure) {
    if (impl_->objects->programs().get(program) == nullptr) {
        return false;
    }
    std::string loadFailure = failure;
    if (inputs == nullptr && loadFailure.empty()) {
        loadFailure = "the binary could not be read";
    }
    // The named strings the binary's shaders were compiled with stand in for
    // the context's while those shaders compile and link.
    std::map<std::string, std::string> contextNamedStrings;
    const bool binaryNamedStrings = inputs != nullptr && inputs->namedStringsKept;
    if (binaryNamedStrings) {
        contextNamedStrings.swap(impl_->namedStrings);
        impl_->namedStrings.insert(inputs->namedStrings.begin(), inputs->namedStrings.end());
    }
    // One shader object for each shader of the binary, made as the link that
    // made the binary found it: compiled from the same text, or holding the
    // same specialized SPIR-V module. They are linked in place of the
    // program's attached shaders and deleted after the link.
    std::vector<GLuint> loadShaders;
    if (inputs != nullptr && loadFailure.empty()) {
        for (const GLProgramBinaryUnit& unit : inputs->units) {
            const GLuint shader = createShader(unit.stage);
            GLShaderObject* shaderObject = impl_->objects->shaders().get(shader);
            if (shaderObject == nullptr) {
                loadFailure = "a shader of the binary could not be made";
                break;
            }
            loadShaders.push_back(shader);
            if (unit.spirvModule) {
                shaderObject->isSpirvBinary = true;
                shaderObject->spirv = unit.spirv;
                shaderObject->spirvEntryPoint = unit.spirvEntryPoint;
                for (const auto& constant : unit.spirvSpecializationConstants) {
                    shaderObject->spirvSpecializationConstants[constant.first] = constant.second;
                }
                shaderObject->compiled = true;
            } else {
                shaderObject->source = unit.source;
                shaderObject->includeSearchPaths = unit.includeSearchPaths;
                (void)compileShader(shader, /*clearIncludeSearchPaths=*/false);
            }
        }
    }
    const bool loading = loadFailure.empty();
    if (!loading) {
        // A load that fails is a link that fails (section 7.5): the program
        // is linked from one shader object that did not compile, whose log
        // gives the reason.
        for (GLuint shader : loadShaders) {
            (void)deleteShader(shader);
        }
        loadShaders.clear();
        const GLuint shader = createShader(GL_VERTEX_SHADER);
        if (GLShaderObject* shaderObject = impl_->objects->shaders().get(shader)) {
            shaderObject->compileLog = loadFailure;
            loadShaders.push_back(shader);
        }
    }

    // The link reads the binary's link state in place of the program's own:
    // the shaders, the attribute and fragment output binding requests, the
    // transform feedback varyings, PROGRAM_SEPARABLE and the
    // ARB_geometry_shader4 parameters.
    GLProgramObject* object = impl_->objects->programs().get(program);
    std::vector<GLuint> attachedShaders = std::move(object->attachedShaders);
    std::unordered_map<std::string, GLuint> attribRequests =
        std::move(object->requestedAttribLocations);
    std::unordered_map<std::string, GLuint> fragDataRequests =
        std::move(object->requestedFragDataLocations);
    std::unordered_map<std::string, GLuint> fragDataIndexRequests =
        std::move(object->requestedFragDataLocationIndices);
    const std::vector<std::string> varyings = object->transformFeedbackVaryingNames;
    const GLenum varyingMode = object->transformFeedbackBufferMode;
    const std::vector<std::string> apiVaryings = object->tfApiVaryingNames;
    const GLenum apiVaryingMode = object->tfApiBufferMode;
    const bool layoutFromShader = object->tfLayoutFromShader;
    const bool separable = object->separable;
    const ArbGeometryShader4Requests geometryRequests = object->arbGeometryShader4;
    object->attachedShaders = loadShaders;
    object->requestedAttribLocations.clear();
    object->requestedFragDataLocations.clear();
    object->requestedFragDataLocationIndices.clear();
    for (GLuint shader : loadShaders) {
        if (GLShaderObject* shaderObject = impl_->objects->shaders().get(shader)) {
            ++shaderObject->attachmentCount;
        }
    }
    if (loading) {
        for (const auto& request : inputs->attribLocations) {
            object->requestedAttribLocations[request.first] = request.second;
        }
        for (const auto& request : inputs->fragDataLocations) {
            object->requestedFragDataLocations[request.first] = request.second;
        }
        for (const auto& request : inputs->fragDataLocationIndices) {
            object->requestedFragDataLocationIndices[request.first] = request.second;
        }
        object->transformFeedbackVaryingNames = inputs->transformFeedbackVaryings;
        object->transformFeedbackBufferMode = inputs->transformFeedbackBufferMode;
        object->tfLayoutFromShader = false;
        object->separable = inputs->separable;
        object->arbGeometryShader4.inputType = inputs->geometryInputType;
        object->arbGeometryShader4.outputType = inputs->geometryOutputType;
        object->arbGeometryShader4.verticesOut = inputs->geometryVerticesOut;
    }

    const bool linked = linkProgramExecutable(program);
    // The stages a program bound through GL_EXT_separate_shader_objects
    // holds may have changed.
    impl_->refreshExtDrawBindings();

    for (GLuint shader : loadShaders) {
        GLShaderObject* shaderObject = impl_->objects->shaders().get(shader);
        if (shaderObject != nullptr && shaderObject->attachmentCount > 0) {
            --shaderObject->attachmentCount;
        }
    }
    object = impl_->objects->programs().get(program);
    const bool loaded = loading && linked && object != nullptr && object->lastLinkSucceeded;
    if (object != nullptr) {
        // Loaded or not, the program keeps its attached shaders and the
        // binding requests BindAttribLocation and BindFragDataLocation made:
        // they are not state a link changes (section 7.5).
        object->attachedShaders = std::move(attachedShaders);
        object->requestedAttribLocations = std::move(attribRequests);
        object->requestedFragDataLocations = std::move(fragDataRequests);
        object->requestedFragDataLocationIndices = std::move(fragDataIndexRequests);
        if (!loaded) {
            object->transformFeedbackVaryingNames = varyings;
            object->transformFeedbackBufferMode = varyingMode;
            object->tfApiVaryingNames = apiVaryings;
            object->tfApiBufferMode = apiVaryingMode;
            object->tfLayoutFromShader = layoutFromShader;
            object->separable = separable;
            object->arbGeometryShader4 = geometryRequests;
            if (!loadFailure.empty()) {
                object->linkLog = "the program binary was not loaded: " + loadFailure;
            }
        }
        recordProgramBinaryLinkResult(
            *object,
            loaded ? std::make_shared<const GLProgramBinaryLinkInputs>(*inputs) : nullptr);
    }
    for (GLuint shader : loadShaders) {
        (void)deleteShader(shader);
    }
    if (binaryNamedStrings) {
        impl_->namedStrings.swap(contextNamedStrings);
    }
    return loaded;
}
