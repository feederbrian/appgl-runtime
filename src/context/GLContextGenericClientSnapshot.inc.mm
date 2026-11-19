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
};

// GL 4.6 compatibility section 10.2.1 and equations 2.1 and 2.2: a signed or
// unsigned integer component given through VertexAttribPointer (not a pure
// integer) feeds a floating-point input normalized to [-1, 1] or [0, 1] when
// normalized is TRUE and cast directly when it is FALSE.
static std::size_t appglClientArrayComponentBytes(GLenum type)
{
    switch (type) {
        case GL_BYTE:
        case GL_UNSIGNED_BYTE:
            return 1;
        case GL_SHORT:
        case GL_UNSIGNED_SHORT:
            return 2;
        case GL_INT:
        case GL_UNSIGNED_INT:
        case GL_FLOAT:
            return 4;
        default:
            return 0;
    }
}

static GLfloat appglClientArrayComponentAsFloat(const std::uint8_t* source,
                                                GLenum type,
                                                bool normalized)
{
    switch (type) {
        case GL_BYTE: {
            std::int8_t v = 0;
            std::memcpy(&v, source, sizeof(v));
            return normalized
                ? std::max(static_cast<GLfloat>(v) / 127.0f, -1.0f)
                : static_cast<GLfloat>(v);
        }
        case GL_UNSIGNED_BYTE: {
            std::uint8_t v = 0;
            std::memcpy(&v, source, sizeof(v));
            return normalized ? static_cast<GLfloat>(v) / 255.0f
                              : static_cast<GLfloat>(v);
        }
        case GL_SHORT: {
            std::int16_t v = 0;
            std::memcpy(&v, source, sizeof(v));
            return normalized
                ? std::max(static_cast<GLfloat>(v) / 32767.0f, -1.0f)
                : static_cast<GLfloat>(v);
        }
        case GL_UNSIGNED_SHORT: {
            std::uint16_t v = 0;
            std::memcpy(&v, source, sizeof(v));
            return normalized ? static_cast<GLfloat>(v) / 65535.0f
                              : static_cast<GLfloat>(v);
        }
        case GL_INT: {
            std::int32_t v = 0;
            std::memcpy(&v, source, sizeof(v));
            return normalized
                ? std::max(static_cast<GLfloat>(
                               static_cast<double>(v) / 2147483647.0),
                           -1.0f)
                : static_cast<GLfloat>(v);
        }
        case GL_UNSIGNED_INT: {
            std::uint32_t v = 0;
            std::memcpy(&v, source, sizeof(v));
            return normalized
                ? static_cast<GLfloat>(static_cast<double>(v) / 4294967295.0)
                : static_cast<GLfloat>(v);
        }
        default: {
            GLfloat v = 0.0f;
            std::memcpy(&v, source, sizeof(v));
            return v;
        }
    }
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
    bool convertAndInstanceArrays = false)
{
    if (!appglCompatProfileEnabled() || count <= 0 || first < 0 ||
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
        std::size_t sourceStride = 0;
        std::size_t sourceBytes = 0;
        // A float array is copied as it is; another type is converted.
        bool converted = false;
        GLenum type = GL_FLOAT;
        bool normalized = false;
        std::size_t componentBytes = sizeof(GLfloat);
        GLuint divisor = 0;
        GLuint location = 0;
    };
    std::vector<Attribute> attributes;
    std::vector<Attribute> instanced;
    AppGLGenericClientSnapshot candidate;
    bool hasClientArray = false;
    for (const auto& input : program.vertexReflection.vertexInputs) {
        if (input.containsFp64 || input.sourceLocation >= vao.attributes.size() ||
            (input.type != GL_FLOAT && input.type != GL_FLOAT_VEC2 &&
             input.type != GL_FLOAT_VEC3 && input.type != GL_FLOAT_VEC4) ||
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
        if (state.enabled) {
            // A coherent first domain: all enabled shader inputs are float
            // client arrays with per-vertex stepping. VBO authority stays with
            // the existing paths; a caller that admits them also takes integer
            // arrays converted for float inputs and instanced arrays.
            const GLuint divisor = effectiveVertexAttribDivisor(state, vao);
            const bool floatArray =
                state.type == GL_FLOAT && state.normalized == GL_FALSE;
            const std::size_t convertedBytes =
                convertAndInstanceArrays && state.type != GL_FLOAT
                    ? appglClientArrayComponentBytes(state.type) : 0u;
            if (state.useSeparatedFormat || state.buffer != 0 ||
                state.pointer == 0 || (!floatArray && convertedBytes == 0) ||
                state.integer || state.longData ||
                (divisor != 0 && !convertAndInstanceArrays) ||
                ((state.size < 1 || state.size > 4) &&
                 !appglVertexArraySizeIsBgra(state.size)) ||
                state.stride < 0) {
                return false;
            }
            attribute.converted = !floatArray;
            attribute.type = state.type;
            attribute.normalized = state.normalized != GL_FALSE;
            attribute.componentBytes =
                floatArray ? sizeof(GLfloat) : convertedBytes;
            attribute.divisor = divisor;
            attribute.sourceBytes =
                static_cast<std::size_t>(
                    appglVertexArrayComponentCount(state.size)) *
                attribute.componentBytes;
            attribute.sourceStride = state.stride != 0
                ? static_cast<std::size_t>(state.stride) : attribute.sourceBytes;
            hasClientArray = true;
            if (divisor != 0) {
                instanced.push_back(attribute);
                continue;
            }
        } else {
            // Current generic attributes are context state, not VAO state.
            // In particular, binding VAO 0 need not refresh its cached values.
            // The downstream alias expander erases disabled aliased layouts,
            // so do not admit those until it can preserve prepared constants.
            if (input.location != input.sourceLocation || currentValues == nullptr ||
                input.sourceLocation >= currentValueCount) {
                return false;
            }
            for (std::size_t c = 0; c < 4; ++c) {
                attribute.current[c] =
                    static_cast<GLfloat>(currentValues[input.sourceLocation][c]);
            }
        }
        TranslatedDrawInfo::VertexAttributeLayout layout;
        layout.location = input.location;
        layout.offset = candidate.vertexStride;
        layout.glType = GL_FLOAT;
        layout.glComponentCount = 4;
        layout.glNormalized = GL_FALSE;
        layout.glIsInteger = false;
        candidate.layouts.push_back(layout);
        attributes.push_back(attribute);
        candidate.vertexStride += sizeof(GLfloat) * 4u;
    }
    if (!hasClientArray) {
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
    // prefix and holes stay zero.
    for (const auto& attribute : attributes) {
        if (!attribute.state->enabled) {
            continue;
        }
        const std::uintptr_t base = attribute.state->pointer;
        if (maxIndex > std::numeric_limits<std::size_t>::max() / attribute.sourceStride) {
            return false;
        }
        const std::size_t offset = static_cast<std::size_t>(maxIndex) * attribute.sourceStride;
        if (offset > std::numeric_limits<std::uintptr_t>::max() - base ||
            attribute.sourceBytes > std::numeric_limits<std::uintptr_t>::max() - base - offset) {
            return false;
        }
    }
    auto readValue = [](const Attribute& attribute, std::size_t element) {
        std::array<GLfloat, 4> value = attribute.current;
        const auto* source = reinterpret_cast<const std::uint8_t*>(
            attribute.state->pointer) + element * attribute.sourceStride;
        if (!attribute.converted) {
            std::memcpy(value.data(), source, attribute.sourceBytes);
            return value;
        }
        // BGRA: the first value is the third in memory, the third the first.
        const bool bgra = appglVertexArraySizeIsBgra(attribute.state->size);
        const GLint values = appglVertexArrayComponentCount(attribute.state->size);
        for (GLint c = 0; c < values; ++c) {
            const GLint slot = (bgra && (c == 0 || c == 2)) ? 2 - c : c;
            value[static_cast<std::size_t>(slot)] = appglClientArrayComponentAsFloat(
                source + static_cast<std::size_t>(c) * attribute.componentBytes,
                attribute.type, attribute.normalized);
        }
        return value;
    };
    if (candidate.vertexStride != 0) {
        candidate.vertexBytes.assign(
            static_cast<std::size_t>(slotCount) * candidate.vertexStride, 0u);
        for (GLsizei i = 0; i < count; ++i) {
            const std::size_t logicalIndex = indexAt(i);
            for (std::size_t a = 0; a < attributes.size(); ++a) {
                const auto& attribute = attributes[a];
                const std::array<GLfloat, 4> value = attribute.state->enabled
                    ? readValue(attribute, logicalIndex) : attribute.current;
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
            const std::uintptr_t base = attribute->state->pointer;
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
                const std::array<GLfloat, 4> value =
                    readValue(*members[m], static_cast<std::size_t>(element));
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
