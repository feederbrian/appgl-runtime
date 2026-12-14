// Textually included before the draw methods in GLContext.mm.
// Compatibility float client arrays retain their logical vertex slots: Metal
// fetches the same index that it exposes as vertex_id. Do not compact or rebase
// this snapshot without a separate shader-visible vertex-ID mapping.

struct AppGLGenericClientSnapshot {
    std::vector<std::uint8_t> vertexBytes;
    std::vector<TranslatedDrawInfo::VertexAttributeLayout> layouts;
    std::size_t vertexStride = 0;
    // Instanced arrays (a non-zero divisor), when the caller admits them: one
    // vertex buffer per divisor, stepped per instance, holding the array from
    // element zero, so that the draw's base instance selects element
    // floor(instance / divisor) + baseinstance (GL 4.6 compatibility section
    // 10.4) as it does for the arrays of a vertex array object.
    std::vector<TranslatedDrawInfo::ExtraVertexBuffer> instancedBuffers;
    // What the snapshot read, for the route trace: arrays converted from
    // another type, arrays stepped per instance, inputs of an integer type.
    std::size_t convertedArrays = 0;
    std::size_t instancedArrays = 0;
    std::size_t bufferArrays = 0;
    std::size_t integerInputs = 0;
    // Inputs of conventional attributes given their own current values.
    std::size_t conventionalCurrentValues = 0;
};

// The current values of the conventional attributes a compatibility vertex
// shader reads through the inputs the compatibility rewrite gives them, and
// whether each one's array is enabled. The colours, the normal, the fog
// coordinate and the texture coordinate sets keep current values of their
// own, apart from those of the generic attributes (GL 4.6 compatibility
// sections 10.2 and 10.2.1). Slot 0 is the colour, 1 the secondary colour,
// 2 the normal, 3 the fog coordinate and 4 + i the coordinates of unit i.
struct AppGLConventionalCurrentValues {
    std::array<std::array<GLfloat, 4>, 12> values{};
    std::array<bool, 12> arrayEnabled{};
};

// The slot of AppGLConventionalCurrentValues an input of the rewrite reads,
// or -1 for any other input, the vertex position included.
static int appglConventionalCurrentValueSlot(
    const ShaderReflection::VertexInput& input)
{
    std::string_view name(input.name);
    if (!name.empty() && name.front() == '_') {
        name.remove_prefix(1);
    }
    if (name == "appgl_Color") {
        return 0;
    }
    if (name == "appgl_SecondaryColor") {
        return 1;
    }
    if (name == "appgl_Normal") {
        return 2;
    }
    if (name == "appgl_FogCoord") {
        return 3;
    }
    constexpr std::string_view kTexCoord = "appgl_MultiTexCoord";
    if (name.size() == kTexCoord.size() + 1 &&
        name.compare(0, kTexCoord.size(), kTexCoord) == 0 &&
        name.back() >= '0' && name.back() <= '7') {
        return 4 + (name.back() - '0');
    }
    return -1;
}

// The conventional current values of the context: the colour and unit 0's
// coordinates the client-array record takes, and the rows the Begin and End
// route latches for the others (currentImmediateGenericAttribSnapshot).
template <typename ImplT>
static AppGLConventionalCurrentValues appglConventionalCurrentValuesOf(
    const ImplT& impl)
{
    using Capture = typename ImplT::ImmediateModeCapture;
    AppGLConventionalCurrentValues out;
    const auto rows = impl.currentImmediateGenericAttribSnapshot().conventional;
    for (std::size_t c = 0; c < 4; ++c) {
        out.values[0][c] = impl.immediate.currentColor[c];
        out.values[4][c] = impl.immediate.currentTexcoord[c];
    }
    out.values[1] = rows[Capture::kConventionalSecondaryColorRow];
    out.values[2] = rows[Capture::kConventionalNormalRow];
    out.values[3] = rows[Capture::kConventionalFogCoordRow];
    for (std::size_t unit = 1; unit < 8; ++unit) {
        out.values[4 + unit] = rows[Capture::kConventionalTexCoordRow + unit - 1];
    }
    out.arrayEnabled[0] = impl.legacyColorArray.enabled;
    out.arrayEnabled[1] = impl.legacySecondaryColorArray.enabled;
    out.arrayEnabled[2] = impl.legacyNormalArray.enabled;
    out.arrayEnabled[3] = impl.legacyFogCoordArray.enabled;
    for (std::size_t unit = 0; unit < 8 && unit < impl.legacyTexCoordArrays.size();
         ++unit) {
        out.arrayEnabled[4 + unit] = impl.legacyTexCoordArrays[unit].enabled;
    }
    return out;
}

// A route whose record holds the program's enabled generic arrays leaves its
// other inputs to the encode's current-value step, which gives each the
// current value of the generic attribute at its location. An input the
// rewrite gives a conventional attribute whose array is disabled takes that
// attribute's own current value instead (GL 4.6 compatibility sections 10.2,
// 10.2.1 and 10.4): it is given here, the same at every vertex, before that
// step runs.
static void appglAppendConventionalCurrentValues(
    TranslatedDrawInfo& tdi,
    const GLProgramObject& program,
    const GLVertexArrayObject& vao,
    const AppGLConventionalCurrentValues& conventional)
{
    TranslatedDrawInfo::ExtraVertexBuffer buffer;
    buffer.constantStep = true;
    buffer.divisor = 0;
    for (const auto& input : program.vertexReflection.vertexInputs) {
        const int slot = appglConventionalCurrentValueSlot(input);
        if (slot < 0 || input.containsFp64 ||
            input.location != input.sourceLocation ||
            conventional.arrayEnabled[static_cast<std::size_t>(slot)] ||
            (input.sourceLocation < vao.attributes.size() &&
             vao.attributes[input.sourceLocation].enabled) ||
            translatedDrawHasVertexLayoutAt(tdi, input.location)) {
            continue;
        }
        const std::size_t offset = buffer.ownedData.size();
        buffer.ownedData.resize(offset + 16u, 0u);
        std::memcpy(buffer.ownedData.data() + offset,
                    conventional.values[static_cast<std::size_t>(slot)].data(),
                    16u);
        TranslatedDrawInfo::VertexAttributeLayout layout;
        layout.location = input.location;
        layout.offset = offset;
        layout.glType = GL_FLOAT;
        layout.glComponentCount = std::max<GLint>(
            1, std::min<GLint>(4, shaderVertexInputComponentCount(input.type)));
        layout.glNormalized = GL_FALSE;
        layout.glIsInteger = false;
        buffer.attributes.push_back(layout);
    }
    if (buffer.attributes.empty()) {
        return;
    }
    buffer.byteCount = buffer.ownedData.size();
    buffer.stride = buffer.byteCount;
    tdi.extraVertexBuffers.push_back(std::move(buffer));
    phase2PlanInvalidateVaoLayoutSegmentHash(tdi);
}

// GL 4.6 compatibility section 10.3.9: the arrays of one drawing command may
// be sourced from any combination of client memory and buffer objects, an
// array from its buffer while its buffer binding is non-zero. A snapshot given
// these sources reads such an array from the buffer's storage, through the
// CPU reader of buffer objects the client-array routes use, beside the client
// arrays of the draw. It also gives an input of an integer type whose array
// is disabled the current value VertexAttribI* specified (section 10.2): the
// signed and unsigned components the context keeps, and the kind of command
// that last specified each attribute.
struct AppGLGenericArraySources {
    GLObjectStore* objects = nullptr;
    std::function<const std::uint8_t*(GLBufferObject&)> bufferBytes;
    const std::array<GLint, 4>* currentIntegers = nullptr;
    const std::array<GLuint, 4>* currentUnsignedIntegers = nullptr;
    const GLVertexAttributeState::ImmediateKind* currentKinds = nullptr;
    std::size_t currentIntegerCount = 0;
};

template <typename ImplT>
static AppGLGenericArraySources appglGenericArraySourcesOf(ImplT& impl)
{
    AppGLGenericArraySources sources;
    sources.objects = impl.objects.get();
    sources.bufferBytes = [&impl](GLBufferObject& buffer) {
        return impl.bufferBytesForCpuRead(buffer);
    };
    sources.currentIntegers = impl.immediateIntAttribs.data();
    sources.currentUnsignedIntegers = impl.immediateUIntAttribs.data();
    sources.currentKinds = impl.immediateAttribKinds.data();
    sources.currentIntegerCount = std::min(
        {impl.immediateIntAttribs.size(), impl.immediateUIntAttribs.size(),
         impl.immediateAttribKinds.size()});
    return sources;
}

// The bytes of one element of an integer array: one to four components of
// byte, ubyte, short, ushort, int or uint (GL 4.6 compatibility table 10.3,
// VertexAttribIFormat); zero for any other size or type.
static std::size_t appglGenericIntegerArrayElementSize(GLenum type, GLint size)
{
    if (size < 1 || size > 4) {
        return 0;
    }
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
            return static_cast<std::size_t>(size);
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
            return static_cast<std::size_t>(size) * 2u;
        case GL_INT:
        case GL_UNSIGNED_INT:
            return static_cast<std::size_t>(size) * 4u;
        default:
            return 0;
    }
}

// One element of an integer array as four 32-bit components. The values
// remain integers (table 10.3): a signed type keeps its sign, an unsigned
// type its magnitude, and the input reads the bits as its own signed or
// unsigned type. The components the array does not supply are 0, 0 and 1
// (section 10.3.5).
static void appglReadGenericIntegerElement(const std::uint8_t* source,
                                           GLenum type,
                                           GLint size,
                                           std::array<std::uint32_t, 4>& out)
{
    out = {0u, 0u, 0u, 1u};
    for (GLint c = 0; c < size && c < 4; ++c) {
        const std::size_t i = static_cast<std::size_t>(c);
        switch (type) {
            case GL_BYTE: {
                std::int8_t v = 0;
                std::memcpy(&v, source + i, sizeof(v));
                out[i] = static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
                break;
            }
            case GL_UNSIGNED_BYTE: {
                std::uint8_t v = 0;
                std::memcpy(&v, source + i, sizeof(v));
                out[i] = v;
                break;
            }
            case GL_SHORT: {
                std::int16_t v = 0;
                std::memcpy(&v, source + i * sizeof(v), sizeof(v));
                out[i] = static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
                break;
            }
            case GL_UNSIGNED_SHORT: {
                std::uint16_t v = 0;
                std::memcpy(&v, source + i * sizeof(v), sizeof(v));
                out[i] = v;
                break;
            }
            case GL_INT: {
                std::int32_t v = 0;
                std::memcpy(&v, source + i * sizeof(v), sizeof(v));
                out[i] = static_cast<std::uint32_t>(v);
                break;
            }
            case GL_UNSIGNED_INT: {
                std::uint32_t v = 0;
                std::memcpy(&v, source + i * sizeof(v), sizeof(v));
                out[i] = v;
                break;
            }
            default:
                break;
        }
    }
}

// The current value an input of an integer type takes while its array is
// disabled (GL 4.6 compatibility sections 10.2 and 10.4): the components
// VertexAttribI* specified, read as the input's signed or unsigned type. A
// value another command specified is undefined for such an input; it is
// converted toward zero, a value the type cannot hold taking the nearest one
// it can, as GetVertexAttribIiv and GetVertexAttribIuiv return it.
static bool appglGenericIntegerCurrentValue(
    const AppGLGenericArraySources& sources,
    std::size_t index,
    bool signedInput,
    const std::array<GLdouble, 4>& specified,
    std::array<std::uint32_t, 4>& out)
{
    if (sources.currentIntegers == nullptr ||
        sources.currentUnsignedIntegers == nullptr ||
        sources.currentKinds == nullptr ||
        index >= sources.currentIntegerCount) {
        return false;
    }
    const GLVertexAttributeState::ImmediateKind kind = sources.currentKinds[index];
    const bool pureInteger =
        kind == GLVertexAttributeState::ImmediateKind::Int ||
        kind == GLVertexAttributeState::ImmediateKind::UInt;
    for (std::size_t c = 0; c < 4; ++c) {
        if (signedInput) {
            out[c] = static_cast<std::uint32_t>(pureInteger
                ? sources.currentIntegers[index][c]
                : currentVertexAttribToInt(specified[c]));
        } else {
            out[c] = pureInteger
                ? sources.currentUnsignedIntegers[index][c]
                : currentVertexAttribToUInt(specified[c]);
        }
    }
    return true;
}

// Whether an input of the program reads an enabled generic array sourced from
// client memory: an array given by VertexAttribPointer with no buffer bound,
// which only a compatibility context draws from.
static bool appglProgramReadsEnabledClientArray(const GLProgramObject& program,
                                                const GLVertexArrayObject& vao)
{
    if (!appglCompatProfileEnabled()) {
        return false;
    }
    for (const auto& input : program.vertexReflection.vertexInputs) {
        if (input.sourceLocation >= vao.attributes.size()) {
            continue;
        }
        const GLVertexAttributeState& attr = vao.attributes[input.sourceLocation];
        if (attr.enabled && !attr.useSeparatedFormat && attr.pointer != 0 &&
            resolveVertexAttrib(attr, vao).bufferName == 0) {
            return true;
        }
    }
    return false;
}

// The packed 2_10_10_10 arrays the vertex fetch has no format for: an array
// of size BGRA, whose first value is in bits 20-29 of the word and whose
// third is in bits 0-9 (GL 4.6 core section 10.3.8, table 10.5), and an
// unnormalized array, whose components are converted to floating point as
// the integers they are (table 10.3).
static bool appglPackedArrayHasNoVertexFormat(const GLVertexAttributeState& attr)
{
    return appglLegacyClientArrayTypeIsPacked(attr.type) && !attr.integer &&
        !attr.longData &&
        (appglVertexArraySizeIsBgra(attr.size) || attr.normalized == GL_FALSE);
}

// Whether an input of the program reads such an array, enabled, from a
// buffer object. The snapshot reads it from the buffer's storage and
// converts it as it converts a client array.
static bool appglProgramReadsBufferArrayWithoutVertexFormat(
    const GLProgramObject& program,
    const GLVertexArrayObject& vao)
{
    for (const auto& input : program.vertexReflection.vertexInputs) {
        if (input.sourceLocation >= vao.attributes.size()) {
            continue;
        }
        const GLVertexAttributeState& attr = vao.attributes[input.sourceLocation];
        if (attr.enabled && appglPackedArrayHasNoVertexFormat(attr) &&
            resolveVertexAttrib(attr, vao).bufferName != 0) {
            return true;
        }
    }
    return false;
}

// Whether a draw of the program reads its generic arrays through the
// snapshot, every array from its own source: one of them is in client
// memory, or one in a buffer object has no vertex format.
static bool appglProgramReadsArraysThroughSnapshot(
    const GLProgramObject& program,
    const GLVertexArrayObject& vao)
{
    return appglProgramReadsEnabledClientArray(program, vao) ||
        appglProgramReadsBufferArrayWithoutVertexFormat(program, vao);
}

// GL 4.6 compatibility profile, section 10.7.4: a drawing command transfers
// each element as ArrayElement does, and ArrayElement takes the vertex from
// generic attribute 0 while that array is enabled and from the vertex array
// only otherwise ("if (generic vertex attribute array 0 enabled) ... else if
// (vertex array enabled)"). The client-array routes cannot read a vertex
// array from its buffer when the buffer has no storage or the array's offset
// lies past the storage, which is what a client address given to
// VertexPointer while a buffer is bound to ARRAY_BUFFER becomes (section
// 10.3.9): they refuse such an array, with INVALID_OPERATION when the offset
// lies past the storage, and DrawArrays then draws nothing. While generic
// attribute array 0 is enabled the vertex array is not transferred at all:
// a drawing command sets such an array aside for its own duration and draws
// as it does with the vertex array disabled, from the generic arrays and
// with no error. A vertex array the routes can read, one in client memory,
// and every draw with generic attribute array 0 disabled are left as they
// were. With APPGL_TRACE_LEGACY_CLIENT_ARRAYS set, a vertex array set aside
// is printed with its drawing command.
template <typename ImplT>
class AppGLUnreadVertexArrayScope {
public:
    AppGLUnreadVertexArrayScope(ImplT& impl, const char* command)
        : impl_(impl) {
        auto& vertexArray = impl.legacyVertexArray;
        if (!appglCompatProfileEnabled() || !vertexArray.enabled ||
            vertexArray.bufferName == 0) {
            return;
        }
        const GLBufferObject* buffer =
            impl.objects->buffers().get(vertexArray.bufferName);
        const std::uintptr_t offset =
            reinterpret_cast<std::uintptr_t>(vertexArray.pointer);
        if (buffer != nullptr && !buffer->shadowBytes.empty() &&
            offset <= buffer->shadowBytes.size()) {
            return;
        }
        const GLVertexArrayObject* vao = impl.currentVertexArrayOrDefault();
        if (vao == nullptr || vao->attributes.empty() ||
            !vao->attributes[0].enabled) {
            return;
        }
        vertexArray.enabled = false;
        setAside_ = true;
        if (std::getenv("APPGL_TRACE_LEGACY_CLIENT_ARRAYS") != nullptr) {
            std::fprintf(stderr,
                         "[APPGL_LEGACY_CLIENT] command=%s vertex-array=set-aside "
                         "generic-array-0=enabled buffer=%u offset=%zu "
                         "storage=%zu\n",
                         command, static_cast<unsigned>(vertexArray.bufferName),
                         static_cast<std::size_t>(offset),
                         buffer != nullptr ? buffer->shadowBytes.size()
                                           : std::size_t{0});
            std::fflush(stderr);
        }
    }
    ~AppGLUnreadVertexArrayScope() {
        if (setAside_) {
            impl_.legacyVertexArray.enabled = true;
        }
    }
    AppGLUnreadVertexArrayScope(const AppGLUnreadVertexArrayScope&) = delete;
    AppGLUnreadVertexArrayScope& operator=(const AppGLUnreadVertexArrayScope&) = delete;

private:
    ImplT& impl_;
    bool setAside_ = false;
};

// The inputs the compatibility rewrite gives the conventional attributes
// (gl_Color, gl_MultiTexCoord0 and the others) are not generic attributes: the
// current value of a generic attribute is not theirs (GL 4.6 compatibility
// section 10.2).
static bool appglInputIsConventionalRewrite(const ShaderReflection::VertexInput& input)
{
    std::string_view name(input.name);
    if (!name.empty() && name.front() == '_') {
        name.remove_prefix(1);
    }
    return name.rfind("appgl_", 0) == 0;
}

// The translated client-array route of the fixed-function arrays feeds a
// program that reads an enabled generic array: the fixed-function record at
// the locations it holds, the enabled generic arrays the program reads, and an
// input whose generic array is disabled its current value (GL 4.6
// compatibility section 10.4), which the encode's current-value step gives it
// as on the other client-array routes. The inputs the compatibility rewrite
// gives the conventional attributes are not generic inputs and keep the routes
// they had. With APPGL_TRACE_CLIENT_ARRAYS set, an input the route takes for
// its current value is printed.
static bool appglLegacyRouteInputTakesCurrentValue(
    const char* command,
    const GLProgramObject& program,
    const ShaderReflection::VertexInput& input,
    const GLVertexArrayObject* vao,
    std::size_t currentValueCount)
{
    const bool takes = vao != nullptr && !input.containsFp64 &&
        input.sourceLocation < vao->attributes.size() &&
        input.sourceLocation < currentValueCount &&
        !vao->attributes[input.sourceLocation].enabled &&
        !appglInputIsConventionalRewrite(input) &&
        appglProgramReadsEnabledGenericArray(program, vao);
    if (takes && std::getenv("APPGL_TRACE_CLIENT_ARRAYS") != nullptr) {
        std::fprintf(stderr,
                     "[APPGL_CLIENT_ARRAYS] command=%s route=fixed-function-arrays "
                     "current-value input=%s location=%u\n",
                     command, input.name.c_str(),
                     static_cast<unsigned>(input.location));
        std::fflush(stderr);
    }
    return takes;
}

// GL 4.6 compatibility sections 10.2, 10.3.3 and 10.4: a drawing command
// transfers every enabled conventional array the vertex shader reads, and an
// attribute whose array is disabled takes its current value; the
// conventional attributes are state apart from the generic ones (section
// 10.2.1). The translated client-array route feeds the inputs the
// compatibility rewrite gives the coordinate sets of units 1 to 7, the normal
// and the fog coordinate beside its record (appendLegacyConventionalArrayBuffer):
// from their arrays when those are enabled and readable, and from their
// current values when those arrays are disabled and the program reads an
// enabled generic array, as for a generic input whose array is disabled. With
// APPGL_TRACE_CLIENT_ARRAYS set, such an input is printed with its source.
template <typename ImplT>
static bool appglLegacyRouteFeedsConventionalInput(
    const char* command,
    const ImplT& impl,
    const GLProgramObject& program,
    const ShaderReflection::VertexInput& input,
    const GLVertexArrayObject* vao)
{
    const auto* array = impl.legacyConventionalArrayBeyondRecord(input);
    if (array == nullptr || input.containsFp64) {
        return false;
    }
    const bool fromArray = appglLegacyConventionalArrayReadable(*array);
    const bool fromCurrentValue = !array->enabled &&
        appglProgramReadsEnabledGenericArray(program, vao);
    if ((fromArray || fromCurrentValue) &&
        std::getenv("APPGL_TRACE_CLIENT_ARRAYS") != nullptr) {
        std::fprintf(stderr,
                     "[APPGL_CLIENT_ARRAYS] command=%s route=fixed-function-arrays "
                     "%s input=%s location=%u\n",
                     command,
                     fromArray ? "conventional-array" : "conventional-current-value",
                     input.name.c_str(), static_cast<unsigned>(input.location));
        std::fflush(stderr);
    }
    return fromArray || fromCurrentValue;
}

// With APPGL_TRACE_CLIENT_ARRAYS set, a draw whose generic arrays are read
// through a snapshot prints the drawing command and what the snapshot holds.
static void appglTraceGenericClientSnapshotDraw(
    const char* command, const AppGLGenericClientSnapshot& snapshot)
{
    if (std::getenv("APPGL_TRACE_CLIENT_ARRAYS") == nullptr) {
        return;
    }
    std::fprintf(stderr,
                 "[APPGL_CLIENT_ARRAYS] command=%s route=snapshot inputs=%zu "
                 "converted=%zu instanced=%zu buffers=%zu integers=%zu\n",
                 command, snapshot.layouts.size() + snapshot.instancedArrays,
                 snapshot.convertedArrays, snapshot.instancedArrays,
                 snapshot.bufferArrays, snapshot.integerInputs);
    if (snapshot.conventionalCurrentValues != 0) {
        std::fprintf(stderr,
                     "[APPGL_CLIENT_ARRAYS] command=%s route=snapshot "
                     "conventional-current-values=%zu\n",
                     command, snapshot.conventionalCurrentValues);
    }
    std::fflush(stderr);
}

static bool appglBuildGenericClientSnapshot(
    const GLProgramObject& program,
    const GLVertexArrayObject& vao,
    const std::array<GLdouble, 4>* currentValues,
    std::size_t currentValueCount,
    GLint first,
    GLsizei count,
    const void* indices,
    GLenum indexType,
    AppGLGenericClientSnapshot& out,
    GLsizei instanceCount = 1,
    GLuint baseInstance = 0,
    bool convertAndInstanceArrays = false,
    const AppGLGenericArraySources* sources = nullptr,
    const AppGLConventionalCurrentValues* conventional = nullptr)
{
    // Client arrays exist in a compatibility context only. A buffer array
    // the vertex fetch has no format for is read, given the sources, in
    // either profile.
    const bool compatibility = appglCompatProfileEnabled();
    if ((!compatibility && sources == nullptr) || count <= 0 || first < 0 ||
        program.vertexReflection.vertexInputs.empty()) {
        return false;
    }

    std::size_t indexBytes = 0;
    if (indices != nullptr) {
        switch (indexType) {
            case GL_UNSIGNED_BYTE: indexBytes = sizeof(GLubyte); break;
            case GL_UNSIGNED_SHORT: indexBytes = sizeof(GLushort); break;
            case GL_UNSIGNED_INT: indexBytes = sizeof(GLuint); break;
            default: return false;
        }
        const std::size_t indexCount = static_cast<std::size_t>(count);
        const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(indices);
        if (indexCount > std::numeric_limits<std::size_t>::max() / indexBytes ||
            indexCount * indexBytes >
                std::numeric_limits<std::uintptr_t>::max() - base) {
            return false;
        }
    } else if (indexType != 0) {
        return false;
    }

    const auto indexAt = [&](GLsizei ordinal) -> std::uint32_t {
        if (indices == nullptr) {
            return static_cast<std::uint32_t>(first) +
                static_cast<std::uint32_t>(ordinal);
        }
        const auto* p = static_cast<const std::uint8_t*>(indices) +
            static_cast<std::size_t>(ordinal) * indexBytes;
        if (indexType == GL_UNSIGNED_BYTE) {
            return *p;
        }
        if (indexType == GL_UNSIGNED_SHORT) {
            GLushort value = 0;
            std::memcpy(&value, p, sizeof(value));
            return value;
        }
        GLuint value = 0;
        std::memcpy(&value, p, sizeof(value));
        return value;
    };

    struct Attribute {
        const GLVertexAttributeState* state = nullptr;
        std::array<GLfloat, 4> current = {0.0f, 0.0f, 0.0f, 1.0f};
        // The first element: client memory, or a buffer's storage at the
        // array's offset (bounded: every element read is checked against
        // the bytes the buffer holds from there).
        const std::uint8_t* base = nullptr;
        bool bounded = false;
        std::size_t availableBytes = 0;
        std::size_t sourceStride = 0;
        std::size_t sourceBytes = 0;
        // A float array is copied as it is; another type is converted.
        bool converted = false;
        GLenum type = GL_FLOAT;
        bool normalized = false;
        GLuint divisor = 0;
        GLuint location = 0;
        // An input of an integer type: its 16-byte slot holds four 32-bit
        // integers, the current value of a disabled array included.
        bool integer = false;
        bool signedInteger = false;
        GLint components = 4;
        std::array<std::uint32_t, 4> currentInteger = {0u, 0u, 0u, 1u};
    };
    std::vector<Attribute> attributes;
    std::vector<Attribute> instanced;
    AppGLGenericClientSnapshot candidate;
    bool hasClientArray = false;
    bool hasBufferArrayWithoutVertexFormat = false;
    for (const auto& input : program.vertexReflection.vertexInputs) {
        // GL 4.6 compatibility table 10.3: an array VertexAttribIPointer
        // specifies keeps integer values for an input of an integer type.
        // Such an input is admitted only with the sources, which carry the
        // integer current values a disabled array's input takes.
        const bool signedIntegerInput = shaderVertexInputIsSignedInteger(input.type);
        const bool integerInput = signedIntegerInput ||
            shaderVertexInputIsUnsignedInteger(input.type);
        if (input.containsFp64 || input.sourceLocation >= vao.attributes.size() ||
            (integerInput
                 ? sources == nullptr
                 : (input.type != GL_FLOAT && input.type != GL_FLOAT_VEC2 &&
                    input.type != GL_FLOAT_VEC3 && input.type != GL_FLOAT_VEC4)) ||
            std::any_of(candidate.layouts.begin(), candidate.layouts.end(),
                [&](const auto& layout) { return layout.location == input.location; }) ||
            std::any_of(instanced.begin(), instanced.end(),
                [&](const auto& other) { return other.location == input.location; })) {
            return false;
        }
        const auto& state = vao.attributes[input.sourceLocation];
        Attribute attribute;
        attribute.state = &state;
        attribute.location = input.location;
        attribute.integer = integerInput;
        attribute.signedInteger = signedIntegerInput;
        if (integerInput) {
            // The input's own component count: its slot holds four values.
            attribute.components = std::max<GLint>(
                1, std::min<GLint>(4, shaderVertexInputComponentCount(input.type)));
            ++candidate.integerInputs;
        }
        if (state.enabled) {
            // A coherent first domain: all enabled shader inputs are float
            // client arrays with per-vertex stepping. VBO authority stays with
            // the existing paths; a caller that admits them also takes arrays
            // of the other types converted for float inputs and instanced
            // arrays.
            const GLuint divisor = effectiveVertexAttribDivisor(state, vao);
            const bool floatArray =
                state.type == GL_FLOAT && state.normalized == GL_FALSE;
            // An array of another type VertexAttribPointer takes is converted
            // to floating point by its integer handling (table 10.3: cast, or
            // normalized when the flag is TRUE), BGRA and the packed words as
            // section 10.3.2 lays them out: the bytes of one element, zero for
            // a type the reader cannot decode.
            const std::size_t convertedBytes =
                convertAndInstanceArrays && !floatArray
                    ? appglLegacyClientArrayElementSize(state.type, state.size)
                    : 0u;
            // With sources, an array whose buffer binding is non-zero is read
            // from that buffer, at the offset and stride its binding gives
            // (section 10.3.9). A store the GPU has written since the CPU
            // last did, or one a GPU write is pending into, is not read here:
            // the draw keeps its other routes.
            GLBufferObject* buffer = nullptr;
            ResolvedVertexAttrib resolved;
            if (sources == nullptr) {
                if (state.useSeparatedFormat || state.buffer != 0 ||
                    state.pointer == 0) {
                    return false;
                }
            } else {
                resolved = resolveVertexAttrib(state, vao);
                if (resolved.bufferName != 0) {
                    buffer = sources->objects != nullptr && sources->bufferBytes
                        ? sources->objects->buffers().get(resolved.bufferName)
                        : nullptr;
                    if (buffer == nullptr || buffer->shadowBytes.empty() ||
                        resolved.offset > buffer->shadowBytes.size() ||
                        resolved.stride == 0 ||
                        buffer->producerPending.hasAny(kProducerAll) ||
                        buffer->gpuAuthoredSinceCpuWrite) {
                        return false;
                    }
                } else if (!compatibility || state.useSeparatedFormat ||
                           state.pointer == 0) {
                    return false;
                }
            }
            // An input of an integer type reads an integer array
            // (VertexAttribIPointer); with any other array, or a float
            // input with an integer array, its values are undefined and the
            // draw keeps its other routes.
            const std::size_t integerBytes = integerInput
                ? appglGenericIntegerArrayElementSize(state.type, state.size)
                : 0u;
            if (integerInput
                    ? (!state.integer || state.longData || integerBytes == 0 ||
                       (divisor != 0 && !convertAndInstanceArrays) ||
                       state.stride < 0)
                    : ((!floatArray && convertedBytes == 0) ||
                       state.integer || state.longData ||
                       (divisor != 0 && !convertAndInstanceArrays) ||
                       ((state.size < 1 || state.size > 4) &&
                        !appglVertexArraySizeIsBgra(state.size)) ||
                       state.stride < 0)) {
                return false;
            }
            attribute.converted = !integerInput && !floatArray;
            attribute.type = state.type;
            attribute.normalized = state.normalized != GL_FALSE;
            attribute.divisor = divisor;
            attribute.sourceBytes = integerInput
                ? integerBytes
                : (floatArray
                       ? static_cast<std::size_t>(
                             appglVertexArrayComponentCount(state.size)) *
                             sizeof(GLfloat)
                       : convertedBytes);
            if (attribute.converted) {
                ++candidate.convertedArrays;
            }
            if (buffer != nullptr) {
                attribute.base = sources->bufferBytes(*buffer) + resolved.offset;
                attribute.bounded = true;
                attribute.availableBytes =
                    buffer->shadowBytes.size() - resolved.offset;
                attribute.sourceStride = resolved.stride;
                ++candidate.bufferArrays;
                if (appglPackedArrayHasNoVertexFormat(state)) {
                    hasBufferArrayWithoutVertexFormat = true;
                }
            } else {
                attribute.base =
                    reinterpret_cast<const std::uint8_t*>(state.pointer);
                attribute.sourceStride = state.stride != 0
                    ? static_cast<std::size_t>(state.stride)
                    : attribute.sourceBytes;
                hasClientArray = true;
            }
            if (divisor != 0) {
                instanced.push_back(attribute);
                ++candidate.instancedArrays;
                continue;
            }
        } else {
            // Current generic attributes are context state, not VAO state.
            // In particular, binding VAO 0 need not refresh its cached values.
            // The downstream alias expander erases disabled aliased layouts,
            // so do not admit those until it can preserve prepared constants.
            // GL 4.6 compatibility sections 10.2, 10.2.1 and 10.4: an input
            // the rewrite gives a conventional attribute whose array is
            // disabled takes that attribute's own current value, not the
            // current value of the generic attribute at its location.
            const int conventionalSlot = conventional != nullptr
                ? appglConventionalCurrentValueSlot(input)
                : -1;
            const bool conventionalCurrent = conventionalSlot >= 0 &&
                !integerInput &&
                !conventional->arrayEnabled[static_cast<std::size_t>(conventionalSlot)];
            if (input.location != input.sourceLocation ||
                (!conventionalCurrent &&
                 (currentValues == nullptr ||
                  input.sourceLocation >= currentValueCount ||
                  (sources != nullptr && appglInputIsConventionalRewrite(input))))) {
                return false;
            }
            if (conventionalCurrent) {
                attribute.current =
                    conventional->values[static_cast<std::size_t>(conventionalSlot)];
                ++candidate.conventionalCurrentValues;
            } else if (integerInput) {
                if (!appglGenericIntegerCurrentValue(
                        *sources, input.sourceLocation, signedIntegerInput,
                        currentValues[input.sourceLocation],
                        attribute.currentInteger)) {
                    return false;
                }
            } else {
                for (std::size_t c = 0; c < 4; ++c) {
                    attribute.current[c] =
                        static_cast<GLfloat>(currentValues[input.sourceLocation][c]);
                }
            }
        }
        TranslatedDrawInfo::VertexAttributeLayout layout;
        layout.location = input.location;
        layout.offset = candidate.vertexStride;
        layout.glType = GL_FLOAT;
        layout.glComponentCount = 4;
        layout.glNormalized = GL_FALSE;
        layout.glIsInteger = false;
        if (integerInput) {
            layout.glType = signedIntegerInput ? GL_INT : GL_UNSIGNED_INT;
            layout.glComponentCount = attribute.components;
            layout.glIsInteger = true;
        }
        candidate.layouts.push_back(layout);
        attributes.push_back(attribute);
        candidate.vertexStride += sizeof(GLfloat) * 4u;
    }
    // A draw whose arrays are all in buffer objects keeps the vertex fetch
    // unless one of them has no vertex format.
    if (!hasClientArray && !hasBufferArrayWithoutVertexFormat) {
        return false;
    }

    std::uint32_t maxIndex = 0;
    for (GLsizei i = 0; i < count; ++i) {
        maxIndex = std::max(maxIndex, indexAt(i));
    }
    // Retaining sparse logical IDs can otherwise allocate an unbounded prefix.
    // This is an admission limit, not a GL error or a lower advertised limit.
    // Outside it the caller keeps its established fallback and no state changes.
    constexpr std::size_t kMaxSnapshotBytes = 16u * 1024u * 1024u;
    const std::uint64_t slotCount = static_cast<std::uint64_t>(maxIndex) + 1u;
    if ((candidate.vertexStride == 0 && instanced.empty()) ||
        (candidate.vertexStride != 0 &&
         slotCount > kMaxSnapshotBytes / candidate.vertexStride)) {
        return false;
    }

    // Guard the ADDRESS ARITHMETIC for every active source, before reading any
    // client attributes: base + maxIndex * stride + bytes must not wrap. This is
    // deliberately not a bounds check -- a GL client array is a bare pointer with
    // no length, so the driver cannot know its extent, and no check here can make
    // an over-long draw safe. Only referenced indices are later read; unused
    // prefix and holes stay zero. A buffer's elements are checked as they are
    // read, against the bytes its storage holds.
    for (const auto& attribute : attributes) {
        if (!attribute.state->enabled || attribute.bounded) {
            continue;
        }
        const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(attribute.base);
        if (maxIndex > std::numeric_limits<std::size_t>::max() / attribute.sourceStride) {
            return false;
        }
        const std::size_t offset = static_cast<std::size_t>(maxIndex) * attribute.sourceStride;
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base ||
            attribute.sourceBytes > std::numeric_limits<std::uintptr_t>::max() - base - offset) {
            return false;
        }
    }
    // An element past the end of a buffer's storage refuses the draw.
    auto readValue = [](const Attribute& attribute, std::size_t element,
                        std::array<GLfloat, 4>& value) {
        value = attribute.current;
        if (attribute.bounded &&
            (element > std::numeric_limits<std::size_t>::max() / attribute.sourceStride ||
             element * attribute.sourceStride > attribute.availableBytes ||
             attribute.sourceBytes >
                 attribute.availableBytes - element * attribute.sourceStride)) {
            return false;
        }
        const auto* source = attribute.base + element * attribute.sourceStride;
        if (!attribute.converted) {
            std::memcpy(value.data(), source, attribute.sourceBytes);
            return true;
        }
        // The components the array does not supply keep (0, 0, 0, 1); for
        // BGRA the first value is the third in memory, the third the first.
        float converted[4] = {};
        (void)appglLegacyClientArrayReadFloatVector(
            source, attribute.sourceBytes, 0, 0, attribute.state->size,
            attribute.type, attribute.normalized, value.data(), converted);
        std::memcpy(value.data(), converted, sizeof(converted));
        return true;
    };
    // An integer array's element, under the same bound as readValue's.
    auto readIntegerValue = [](const Attribute& attribute, std::size_t element,
                               std::array<std::uint32_t, 4>& value) {
        if (attribute.bounded &&
            (element > std::numeric_limits<std::size_t>::max() / attribute.sourceStride ||
             element * attribute.sourceStride > attribute.availableBytes ||
             attribute.sourceBytes >
                 attribute.availableBytes - element * attribute.sourceStride)) {
            return false;
        }
        appglReadGenericIntegerElement(
            attribute.base + element * attribute.sourceStride, attribute.type,
            attribute.state->size, value);
        return true;
    };
    if (candidate.vertexStride != 0) {
        candidate.vertexBytes.assign(
            static_cast<std::size_t>(slotCount) * candidate.vertexStride, 0u);
        for (GLsizei i = 0; i < count; ++i) {
            const std::size_t logicalIndex = indexAt(i);
            for (std::size_t a = 0; a < attributes.size(); ++a) {
                const auto& attribute = attributes[a];
                if (attribute.integer) {
                    std::array<std::uint32_t, 4> bits = attribute.currentInteger;
                    if (attribute.state->enabled &&
                        !readIntegerValue(attribute, logicalIndex, bits)) {
                        return false;
                    }
                    std::memcpy(candidate.vertexBytes.data() +
                                    logicalIndex * candidate.vertexStride +
                                    candidate.layouts[a].offset,
                                bits.data(), sizeof(bits));
                    continue;
                }
                std::array<GLfloat, 4> value = attribute.current;
                if (attribute.state->enabled &&
                    !readValue(attribute, logicalIndex, value)) {
                    return false;
                }
                auto* destination = candidate.vertexBytes.data() +
                    logicalIndex * candidate.vertexStride + candidate.layouts[a].offset;
                std::memcpy(destination, value.data(), sizeof(value));
            }
        }
    }

    // Instanced arrays: per divisor, records 0 .. baseinstance +
    // (instancecount - 1) / divisor; the ones below baseinstance are never
    // fetched and stay zero.
    std::vector<GLuint> divisors;
    for (const auto& attribute : instanced) {
        if (std::find(divisors.begin(), divisors.end(), attribute.divisor) ==
            divisors.end()) {
            divisors.push_back(attribute.divisor);
        }
    }
    if (divisors.size() + 2u >
        static_cast<std::size_t>(BindingMap{}.uniformBufferBase)) {
        return false;
    }
    const std::uint64_t instances =
        static_cast<std::uint64_t>(std::max<GLsizei>(1, instanceCount));
    std::size_t copiedBytes = candidate.vertexBytes.size();
    for (const GLuint divisor : divisors) {
        TranslatedDrawInfo::ExtraVertexBuffer buffer;
        buffer.divisor = divisor;
        buffer.constantStep = false;
        std::vector<const Attribute*> members;
        for (const auto& attribute : instanced) {
            if (attribute.divisor != divisor) {
                continue;
            }
            TranslatedDrawInfo::VertexAttributeLayout layout;
            layout.location = attribute.location;
            layout.offset = members.size() * sizeof(GLfloat) * 4u;
            layout.glType = GL_FLOAT;
            layout.glComponentCount = 4;
            layout.glNormalized = GL_FALSE;
            layout.glIsInteger = false;
            if (attribute.integer) {
                layout.glType = attribute.signedInteger ? GL_INT : GL_UNSIGNED_INT;
                layout.glComponentCount = attribute.components;
                layout.glIsInteger = true;
            }
            buffer.attributes.push_back(layout);
            members.push_back(&attribute);
        }
        const std::size_t recordBytes = members.size() * sizeof(GLfloat) * 4u;
        const std::uint64_t records = static_cast<std::uint64_t>(baseInstance) +
            (instances - 1u) / divisor + 1u;
        if (records > (kMaxSnapshotBytes - std::min(copiedBytes, kMaxSnapshotBytes)) /
                          recordBytes) {
            return false;
        }
        for (const Attribute* attribute : members) {
            if (attribute->bounded) {
                continue;
            }
            const std::uintptr_t base =
                reinterpret_cast<std::uintptr_t>(attribute->base);
            const std::uint64_t last = records - 1u;
            if (last > std::numeric_limits<std::size_t>::max() / attribute->sourceStride ||
                static_cast<std::size_t>(last) * attribute->sourceStride >
                    std::numeric_limits<std::uintptr_t>::max() - base -
                        attribute->sourceBytes) {
                return false;
            }
        }
        buffer.stride = recordBytes;
        buffer.byteCount = static_cast<std::size_t>(records) * recordBytes;
        buffer.ownedData.assign(buffer.byteCount, 0u);
        copiedBytes += buffer.byteCount;
        for (std::uint64_t element = baseInstance; element < records; ++element) {
            for (std::size_t m = 0; m < members.size(); ++m) {
                if (members[m]->integer) {
                    std::array<std::uint32_t, 4> bits = members[m]->currentInteger;
                    if (!readIntegerValue(*members[m],
                                          static_cast<std::size_t>(element), bits)) {
                        return false;
                    }
                    std::memcpy(buffer.ownedData.data() +
                                    static_cast<std::size_t>(element) * recordBytes +
                                    m * sizeof(GLfloat) * 4u,
                                bits.data(), sizeof(bits));
                    continue;
                }
                std::array<GLfloat, 4> value = members[m]->current;
                if (!readValue(*members[m], static_cast<std::size_t>(element),
                               value)) {
                    return false;
                }
                std::memcpy(buffer.ownedData.data() +
                                static_cast<std::size_t>(element) * recordBytes +
                                m * sizeof(GLfloat) * 4u,
                            value.data(), sizeof(value));
            }
        }
        buffer.data = buffer.ownedData.data();
        candidate.instancedBuffers.push_back(std::move(buffer));
    }
    out = std::move(candidate);
    return true;
}

// A compatibility vertex shader reads gl_Color, gl_SecondaryColor and
// gl_MultiTexCoord0 through rewritten inputs at fixed generic locations. A
// vertex array assembled from glVertexPointer alone, for a replay of that
// shader on the CPU (transform-feedback capture, geometry emulation), would
// leave those inputs at the generic defaults. Describe one fixed-function
// attribute in the replay's vertex array: an enabled float client array is
// fetched per vertex from its own storage, and a disabled array supplies the
// current value, which every vertex takes when the array is disabled (GL 4.6
// compatibility profile, sections 10.2 and 10.4). An enabled array of another
// type keeps the replay's existing input.
template <typename LegacyArray>
static void appglDescribeLegacyAttributeForReplay(
    GLVertexArrayObject& vertexArray,
    const GLProgramObject& program,
    std::string_view rewrittenName,
    const LegacyArray& array,
    GLint minSize,
    GLint maxSize,
    const GLfloat* current)
{
    for (const auto& input : program.vertexReflection.vertexInputs) {
        std::string_view inputName(input.name);
        if (!inputName.empty() && inputName.front() == '_') {
            inputName.remove_prefix(1);
        }
        const std::size_t location = input.sourceLocation;
        if (inputName != rewrittenName || location == 0 ||
            location >= vertexArray.attributes.size()) {
            continue;
        }
        GLVertexAttributeState& attr = vertexArray.attributes[location];
        if (!array.enabled) {
            attr.enabled = false;
            attr.immediateKind = GLVertexAttributeState::ImmediateKind::Float;
            for (std::size_t c = 0; c < 4; ++c) {
                attr.immediateDouble[c] = static_cast<GLdouble>(current[c]);
            }
            return;
        }
        if ((array.pointer == nullptr && array.bufferName == 0) ||
            array.type != GL_FLOAT || array.size < minSize ||
            array.size > maxSize) {
            return;
        }
        const std::size_t stride = array.stride > 0
            ? static_cast<std::size_t>(array.stride)
            : static_cast<std::size_t>(array.size) * sizeof(GLfloat);
        attr.enabled = true;
        attr.size = array.size;
        attr.type = GL_FLOAT;
        attr.normalized = GL_FALSE;
        attr.stride = static_cast<GLsizei>(stride);
        attr.pointer = reinterpret_cast<std::uintptr_t>(array.pointer);
        attr.buffer = array.bufferName;
        attr.divisor = 0;
        attr.integer = false;
        attr.longData = false;
        attr.bindingIndex = static_cast<GLuint>(location);
        attr.relativeOffset = 0;
        attr.useSeparatedFormat = false;
        if (location < vertexArray.bindingPoints.size()) {
            GLVertexBindingPoint& binding = vertexArray.bindingPoints[location];
            binding.buffer = array.bufferName;
            binding.offset = static_cast<GLintptr>(attr.pointer);
            binding.stride = static_cast<GLsizei>(stride);
            binding.divisor = 0;
        }
        return;
    }
}

// The fixed-function attributes a translated draw of the same client arrays
// supplies besides the position; the texture coordinate is unit 0's.
template <typename LegacyArray>
static void appglDescribeLegacyAttributesForReplay(
    GLVertexArrayObject& vertexArray,
    const GLProgramObject& program,
    const LegacyArray& colorArray,
    const GLfloat* currentColor,
    const LegacyArray& secondaryColorArray,
    const GLfloat* currentSecondaryColor,
    const LegacyArray& texCoordArray,
    const GLfloat* currentTexCoord)
{
    appglDescribeLegacyAttributeForReplay(
        vertexArray, program, "appgl_Color", colorArray, 3, 4, currentColor);
    appglDescribeLegacyAttributeForReplay(
        vertexArray, program, "appgl_SecondaryColor", secondaryColorArray,
        3, 3, currentSecondaryColor);
    appglDescribeLegacyAttributeForReplay(
        vertexArray, program, "appgl_MultiTexCoord0", texCoordArray, 1, 4,
        currentTexCoord);
}
