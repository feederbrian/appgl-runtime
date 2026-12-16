// This file is textually included by GLContext.mm. Do not compile it directly.
// GL_ARB_bindless_texture: the texture and image handles of the context's
// objects, their residency, and the uniform and vertex-attribute entry points
// that take a 64-bit handle (sections 2.7, 2.14.4, 2.14.6, 3.9.X and 6.1.4 of
// the extension). While the extension is not requested at launch
// (extensions::bindlessTextureRequested) each entry point returns at once,
// with no error and no state: zero, or FALSE.

namespace {

// Table 8.26 of OpenGL 4.6: the formats an image unit takes. An image
// handle's format is one of them, as BindImageTexture's is.
bool bindlessImageFormatAllowed(GLenum format) {
    switch (format) {
        case GL_RGBA32F: case GL_RGBA16F: case GL_RG32F: case GL_RG16F:
        case GL_R11F_G11F_B10F: case GL_R32F: case GL_R16F:
        case GL_RGBA32UI: case GL_RGBA16UI: case GL_RGB10_A2UI: case GL_RGBA8UI:
        case GL_RG32UI: case GL_RG16UI: case GL_RG8UI: case GL_R32UI: case GL_R16UI: case GL_R8UI:
        case GL_RGBA32I: case GL_RGBA16I: case GL_RGBA8I: case GL_RG32I: case GL_RG16I: case GL_RG8I:
        case GL_R32I: case GL_R16I: case GL_R8I:
        case GL_RGBA16: case GL_RGB10_A2: case GL_RGBA8: case GL_RG16: case GL_RG8: case GL_R16: case GL_R8:
        case GL_RGBA16_SNORM: case GL_RGBA8_SNORM: case GL_RG16_SNORM: case GL_RG8_SNORM:
        case GL_R16_SNORM: case GL_R8_SNORM:
            return true;
        default:
            return false;
    }
}

// A texture handle is made only with a border colour of (0, 0, 0, 0),
// (0, 0, 0, 1), (1, 1, 1, 0) or (1, 1, 1, 1): R, G and B equal and 0 or 1,
// A 0 or 1. The colour is compared as the last TexParameter* or
// SamplerParameter* call stored it, integer or floating-point.
bool bindlessBorderColorAllowed(const GLTextureParameters& p) {
    if (p.borderColorIsInteger) {
        const auto& c = p.borderColorInteger;
        return (c[0] == 0 || c[0] == 1) && c[1] == c[0] && c[2] == c[0] && (c[3] == 0 || c[3] == 1);
    }
    const auto& c = p.borderColor;
    return (c[0] == 0.0f || c[0] == 1.0f) && c[1] == c[0] && c[2] == c[0] && (c[3] == 0.0f || c[3] == 1.0f);
}

// The targets GetImageHandleARB takes a layered handle of.
bool bindlessLayeredImageTarget(GLenum target) {
    return target == GL_TEXTURE_3D || target == GL_TEXTURE_1D_ARRAY || target == GL_TEXTURE_2D_ARRAY ||
           target == GL_TEXTURE_CUBE_MAP || target == GL_TEXTURE_CUBE_MAP_ARRAY;
}

}  // namespace

// Section 8.17: the texture is complete with the sampler state the handle
// copies. The level checks are the ones sampling uses; a texture whose
// format is integer, a depth-stencil texture read as stencil, or a stencil
// texture is complete only with nearest filtering.
bool GLContext::bindlessTextureComplete(GLuint texture, const GLTextureParameters& state) {
    GLTextureObject* object = impl_->objects->textures().get(texture);
    if (object == nullptr || !impl_->sampledTextureCompleteForSampler(*object, state)) {
        return false;
    }
    const GLenum target = object->desc.target != 0 ? object->desc.target : object->target;
    if (target == GL_TEXTURE_2D_MULTISAMPLE || target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY || target == GL_TEXTURE_BUFFER) {
        return true;
    }
    GLenum format = object->desc.internalFormat;
    if (const GLTextureImageLevel* base = object->levelForQuery(0, object->params.baseLevel); base != nullptr &&
        base->desc.internalFormat != 0) {
        format = base->desc.internalFormat;
    }
    const bool nearest = state.magFilter == GL_NEAREST &&
                         (state.minFilter == GL_NEAREST || state.minFilter == GL_NEAREST_MIPMAP_NEAREST);
    const bool readsStencil = format == GL_STENCIL_INDEX8 || format == GL_STENCIL_INDEX ||
                              ((format == GL_DEPTH24_STENCIL8 || format == GL_DEPTH32F_STENCIL8 || format == GL_DEPTH_STENCIL) &&
                               object->params.depthStencilTextureMode == GL_STENCIL_INDEX);
    if (!nearest && (Impl::isIntegerInternalFormat(format) || readsStencil)) {
        return false;
    }
    return true;
}

GLuint64 GLContext::getTextureHandle(GLuint texture, GLuint sampler, bool withSampler) {
    if (!extensions::bindlessTextureRequested()) {
        return 0;
    }
    GLTextureObject* object = texture != 0 ? impl_->objects->textures().get(texture) : nullptr;
    if (object == nullptr || !object->instantiated) {
        pushError(GL_INVALID_VALUE);
        return 0;
    }
    const GLTextureParameters* state = &object->params;
    if (withSampler) {
        const GLSamplerObject* samplerObject = sampler != 0 ? impl_->objects->samplers().get(sampler) : nullptr;
        if (samplerObject == nullptr || !samplerObject->instantiated) {
            pushError(GL_INVALID_VALUE);
            return 0;
        }
        state = &samplerObject->params;
    }
    if (!bindlessTextureComplete(texture, *state) || !bindlessBorderColorAllowed(*state)) {
        pushError(GL_INVALID_OPERATION);
        return 0;
    }
    // A new handle's sampler state is made now: a state the device cannot
    // take as one more distinct argument-buffer sampler refuses the handle
    // (OpenGL 4.6 section 2.3.1: any command may generate OUT_OF_MEMORY).
    // The same texture or pair keeps its handle and its state.
    if (impl_->bindlessHandles.textureHandleIfMade(texture, withSampler ? sampler : 0) == 0) {
        const GLenum target = object->desc.target != 0 ? object->desc.target : object->target;
        if (impl_->device != nil && impl_->bindlessSamplerStateFor(*state, target) == nullptr) {
            pushError(GL_OUT_OF_MEMORY);
            return 0;
        }
    }
    const GLuint64 handle = impl_->bindlessHandles.textureHandle(texture, withSampler ? sampler : 0, *state);
    if (handle == 0) {
        pushError(GL_OUT_OF_MEMORY);
    }
    return handle;
}

bool GLContext::makeTextureHandleResident(GLuint64 handle, bool resident) {
    if (!extensions::bindlessTextureRequested()) {
        return false;
    }
    BindlessTextureHandles::TextureHandle* h = impl_->bindlessHandles.findTexture(handle);
    if (h == nullptr || h->resident == resident) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    h->resident = resident;
    if (!resident) {
        impl_->bindlessHandles.releaseIfSamplerDeleted(handle);
    }
    return true;
}

GLboolean GLContext::isTextureHandleResident(GLuint64 handle) {
    if (!extensions::bindlessTextureRequested()) {
        return GL_FALSE;
    }
    const BindlessTextureHandles::TextureHandle* h = impl_->bindlessHandles.findTexture(handle);
    if (h == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    return h->resident ? GL_TRUE : GL_FALSE;
}

// The errors in the order the arguments decide them before the texture's
// state does: a texture that does not exist, a level outside every texture's
// range, a negative layer and a format outside Table 8.26 (INVALID_VALUE);
// then a texture that is not complete (INVALID_OPERATION), a level the
// texture has no image for and a layer past the level's layers
// (INVALID_VALUE), and a layered handle of a texture that has no layers
// (INVALID_OPERATION).
GLuint64 GLContext::getImageHandle(GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum format) {
    if (!extensions::bindlessTextureRequested()) {
        return 0;
    }
    GLTextureObject* object = texture != 0 ? impl_->objects->textures().get(texture) : nullptr;
    if (object == nullptr || !object->instantiated) {
        pushError(GL_INVALID_VALUE);
        return 0;
    }
    constexpr GLint kLevelLimit = 16;  // 2^15 texels per side is past every target's limit
    if (level < 0 || level >= kLevelLimit || (!layered && layer < 0) || !bindlessImageFormatAllowed(format)) {
        pushError(GL_INVALID_VALUE);
        return 0;
    }
    if (!bindlessTextureComplete(texture, object->params)) {
        pushError(GL_INVALID_OPERATION);
        return 0;
    }
    const GLenum target = Impl::normalizeTextureBindingTarget(object->desc.target != 0 ? object->desc.target : object->target);
    GLint layers = 0;
    if (target == GL_TEXTURE_BUFFER) {
        layers = level == 0 && object->metalTexture != nullptr ? 1 : 0;
    } else if (const GLTextureImageLevel* image =
                   object->levelForQuery(target == GL_TEXTURE_CUBE_MAP ? GL_TEXTURE_CUBE_MAP_POSITIVE_X : 0, level);
               image != nullptr && image->desc.width > 0) {
        switch (target) {
            case GL_TEXTURE_3D:
            case GL_TEXTURE_2D_ARRAY:
            case GL_TEXTURE_2D_MULTISAMPLE_ARRAY:
            case GL_TEXTURE_CUBE_MAP_ARRAY:
                layers = std::max<GLint>(image->desc.depth, 1);
                break;
            case GL_TEXTURE_1D_ARRAY:
                layers = std::max<GLint>(image->desc.height, 1);
                break;
            case GL_TEXTURE_CUBE_MAP:
                layers = 6;
                break;
            default:
                layers = 1;
                break;
        }
    }
    if (layers == 0 || (!layered && layer >= layers)) {
        pushError(GL_INVALID_VALUE);
        return 0;
    }
    if (layered && !bindlessLayeredImageTarget(target)) {
        pushError(GL_INVALID_OPERATION);
        return 0;
    }
    const GLuint64 handle = impl_->bindlessHandles.imageHandle(texture, level, layered == GL_TRUE, layer, format);
    if (handle == 0) {
        pushError(GL_OUT_OF_MEMORY);
    }
    return handle;
}

bool GLContext::makeImageHandleResident(GLuint64 handle, GLenum access) {
    if (!extensions::bindlessTextureRequested()) {
        return false;
    }
    if (access != GL_READ_ONLY && access != GL_WRITE_ONLY && access != GL_READ_WRITE) {
        pushError(GL_INVALID_ENUM);
        return false;
    }
    BindlessTextureHandles::ImageHandle* h = impl_->bindlessHandles.findImage(handle);
    if (h == nullptr || h->resident) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    h->resident = true;
    h->access = access;
    // Image stores through the handle store texels in the level it names:
    // their row order matters there (as for an image unit bound to write).
    if (access != GL_READ_ONLY) {
        if (GLTextureObject* object = impl_->objects->textures().get(h->texture)) {
            impl_->markImageLevelTexelsStored(*object, h->level);
        }
    }
    return true;
}

bool GLContext::makeImageHandleNonResident(GLuint64 handle) {
    if (!extensions::bindlessTextureRequested()) {
        return false;
    }
    BindlessTextureHandles::ImageHandle* h = impl_->bindlessHandles.findImage(handle);
    if (h == nullptr || !h->resident) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    h->resident = false;
    h->access = 0;
    return true;
}

GLboolean GLContext::isImageHandleResident(GLuint64 handle) {
    if (!extensions::bindlessTextureRequested()) {
        return GL_FALSE;
    }
    const BindlessTextureHandles::ImageHandle* h = impl_->bindlessHandles.findImage(handle);
    if (h == nullptr) {
        pushError(GL_INVALID_OPERATION);
        return GL_FALSE;
    }
    return h->resident ? GL_TRUE : GL_FALSE;
}

// UniformHandleui64{v}ARB and ProgramUniformHandleui64{v}ARB load handles
// into a sampler or image uniform of the default block declared
// bindless_sampler or bindless_image (section 2.14.4 and GLSL section 4.4.6
// as the extension edits them). A uniform without that qualifier is "bound",
// and so is every sampler and image uniform of a shader that does not enable
// the extension: the commands are INVALID_OPERATION on it, as on a uniform of
// any other type. The location, count and program checks are the ones every
// Uniform* command makes. The value is not checked (issue 13): an element
// keeps the 64 bits it was given, and GetUniform* returns the value most
// recently loaded through either command, converted to the type asked for
// (issue 12).
namespace {

// The uniform whose locations hold `location`, or null.
const GLProgramUniformInfo* bindlessUniformAtLocation(const GLProgramObject& program, GLint location) {
    for (const auto& u : program.uniforms) {
        if (!isPublicProgramUniform(u) || u.location < 0) {
            continue;
        }
        if (location >= u.location && location < u.location + std::max<GLint>(u.arraySize, 1)) {
            return &u;
        }
    }
    return nullptr;
}

}  // namespace

bool GLContext::uniformHandle(GLuint program, bool programGiven, GLint location, GLsizei count, const GLuint64* values) {
    if (!extensions::bindlessTextureRequested()) {
        return false;
    }
    GLProgramObject* object = nullptr;
    if (programGiven) {
        object = validateProgramUniformTarget(program);
        if (object == nullptr) {
            return false;
        }
    }
    if (!validateUniformLocationCompat(this, location)) {
        return false;
    }
    if (location == -1) {
        return true;
    }
    if (count < 0 || values == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (!programGiven) {
        GLuint currentProgram = impl_->state->uniformCommandProgram();
        if (currentProgram == 0 && !impl_->state->extProgramsEstablished()) {
            const GLuint pipelineName = impl_->state->currentProgramPipeline();
            if (pipelineName != 0) {
                if (GLProgramPipelineObject* ppo = impl_->objects->programPipelines().get(pipelineName)) {
                    currentProgram = ppo->activeShaderProgram;
                }
            }
        }
        object = impl_->objects->programs().get(currentProgram);
        if (object == nullptr) {
            pushError(GL_INVALID_OPERATION);
            return false;
        }
    }
    const UniformSlotRef ref = resolveUniformSlot(object, *impl_->objects, location);
    if (ref.inactiveExplicitNoop) {
        return true;
    }
    // A missing location, a uniform of another type, a bound sampler or
    // image uniform, and more values than the uniform has elements from the
    // location on.
    const GLProgramUniformInfo* info = bindlessUniformAtLocation(*object, location);
    if (ref.slot == nullptr || info == nullptr || !info->bindlessHandleAllowed ||
        !(appglUniformTypeIsSampler(ref.type) || isImageUniformType(ref.type)) ||
        !uniformWriteCountFits(ref, count)) {
        pushError(GL_INVALID_OPERATION);
        return false;
    }
    GLProgramUniformValue& slot = *ref.slot;
    const std::size_t elements = static_cast<std::size_t>(std::max<GLint>(ref.arraySize, 1));
    if (slot.uint64s.size() < elements) {
        // The elements loaded through Uniform1i{v} so far keep their units.
        const std::size_t had = slot.uint64s.size();
        slot.uint64s.resize(elements, 0u);
        for (std::size_t i = had; i < elements && i < slot.ints.size(); ++i) {
            slot.uint64s[i] = static_cast<GLuint64>(static_cast<GLuint>(slot.ints[i]));
        }
    }
    if (slot.ints.size() < elements) {
        slot.ints.resize(elements, 0);
    }
    const std::size_t first = static_cast<std::size_t>(ref.elementIndex);
    for (GLsizei i = 0; i < count; ++i) {
        const std::size_t at = first + static_cast<std::size_t>(i);
        if (at >= elements) {
            break;
        }
        slot.uint64s[at] = values[i];
        // GetUniformiv reads the 32-bit view: the low word.
        slot.ints[at] = static_cast<GLint>(static_cast<GLuint>(values[i] & 0xFFFFFFFFull));
    }
    ++object->samplerUniformValueGen;
    object->markUniformsDirty();
    return true;
}

// VertexAttribL1ui64{v}ARB (section 2.7 as the extension edits it, and the
// commands it takes from NV_vertex_attrib_integer_64bit): a 64-bit value,
// the form a sampler or image vertex input is loaded with. The context keeps
// the value whole; GetVertexAttribLui64vARB returns it as (x, 0, 0, 1). GL
// leaves a query of a value set with another type undefined, and the other
// current-value queries keep the value they had.
bool GLContext::vertexAttribL1ui64(GLuint index, const GLuint64* value) {
    if (!extensions::bindlessTextureRequested()) {
        return false;
    }
    if (index >= impl_->kMaxImmediateDoubleAttribs) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (value == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (impl_->displayLists.compiling && !impl_->displayLists.replaying) {
        const GLuint64 captured = *value;
        if (recordDisplayListCallback(
                [index, captured](GLContext& replayContext) {
                    (void)replayContext.vertexAttribL1ui64(index, &captured);
                },
                /*vertexData=*/true)) {
            return true;
        }
    }
    impl_->immediateUint64Attribs[index] = *value;
    // A sampler or image vertex input of a unit that enables the extension
    // is the two 32-bit words of its value, the low word first (the front
    // end's lowering takes it as a uvec2): the attribute's integer current
    // value carries them, as VertexAttribI4ui(index, low, high, 0, 1) would.
    const GLint words[4] = {
        static_cast<GLint>(static_cast<GLuint>(*value & 0xFFFFFFFFull)),
        static_cast<GLint>(static_cast<GLuint>(*value >> 32)),
        0,
        1,
    };
    (void)setVertexAttribIImmediate(index, words, true);
    return true;
}

bool GLContext::getVertexAttribLui64v(GLuint index, GLenum pname, GLuint64* params) {
    if (!extensions::bindlessTextureRequested()) {
        return false;
    }
    if (params == nullptr) {
        pushError(GL_INVALID_VALUE);
        return false;
    }
    if (pname == GL_CURRENT_VERTEX_ATTRIB) {
        if (index >= impl_->kMaxImmediateDoubleAttribs) {
            pushError(GL_INVALID_VALUE);
            return false;
        }
        params[0] = impl_->immediateUint64Attribs[index];
        params[1] = 0;
        params[2] = 0;
        params[3] = 1;
        return true;
    }
    GLint values[4] = {};
    if (!getVertexAttribInteger(index, pname, values)) {
        return false;
    }
    params[0] = static_cast<GLuint64>(static_cast<std::int64_t>(values[0]));
    return true;
}

// ---- Descriptor tables (the lookups made through sampler values) ----
//
// The front end lowers a lookup through a sampler value to an access of the
// descriptor table of the lookup's form, at the entry in bits 0-15 of the
// value's low word (GlslangToSpv appglBindlessTableElement); the translator
// gives each table two buffer arguments, `spvDescriptorSet7Binding<b>` (the
// textures) and `...Smplr` (the sampler states). A value is a texture handle
// (section 3.9.X: resident, its entry from kTextureUnitEntries on) or a
// texture image unit (section 2.14.6 as the extension edits it: a uniform's
// value below kTextureUnitEntries, the unit's texture bound to the target of
// the uniform's type).
namespace {

constexpr std::size_t kBindlessTableEntries = 65536;

struct BindlessTableUse {
    std::string form;
    std::uint32_t slot = 0;
    std::int32_t samplerSlot = -1;
    bool vertex = false;
};

bool readBindlessBufferSlot(const std::string& msl, const std::string& argument, std::uint32_t& slot) {
    const std::string needle = argument + " [[buffer(";
    const std::size_t at = msl.find(needle);
    if (at == std::string::npos) {
        return false;
    }
    std::size_t cursor = at + needle.size();
    std::uint32_t value = 0;
    bool digit = false;
    while (cursor < msl.size() && std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
        digit = true;
        value = value * 10u + static_cast<std::uint32_t>(msl[cursor] - '0');
        ++cursor;
    }
    if (!digit) {
        return false;
    }
    slot = value;
    return true;
}

// The tables a translated function takes, read from the declarations the
// cross-compiler writes: `spvDescriptorArray<T> appgl_bt_<form>
// {spvDescriptorSet7Binding<b>};` and the arguments
// `device const void* spvDescriptorSet7Binding<b> [[buffer(N)]]`.
void parseBindlessTableUses(const std::string& msl, bool vertex, std::vector<BindlessTableUse>& out) {
    static const std::string kPrefix = "appgl_bt_";
    static const std::string kBinding = " {spvDescriptorSet7Binding";
    if (msl.find("spvDescriptorSet7Binding") == std::string::npos) {
        return;
    }
    auto identifierChar = [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    };
    std::size_t pos = 0;
    while ((pos = msl.find(kPrefix, pos)) != std::string::npos) {
        std::size_t end = pos + kPrefix.size();
        while (end < msl.size() && identifierChar(msl[end])) {
            ++end;
        }
        const bool bounded = pos == 0 || !identifierChar(msl[pos - 1]);
        const std::string form = msl.substr(pos + kPrefix.size(), end - pos - kPrefix.size());
        const bool samplerHalf = form.size() > 5 && form.compare(form.size() - 5, 5, "Smplr") == 0;
        if (!bounded || form.empty() || samplerHalf || msl.compare(end, kBinding.size(), kBinding) != 0) {
            pos = end;
            continue;
        }
        std::size_t cursor = end + kBinding.size();
        std::string binding;
        while (cursor < msl.size() && std::isdigit(static_cast<unsigned char>(msl[cursor]))) {
            binding += msl[cursor++];
        }
        BindlessTableUse use;
        use.form = form;
        use.vertex = vertex;
        const std::string argument = "spvDescriptorSet7Binding" + binding;
        std::uint32_t samplerSlot = 0;
        if (binding.empty() || cursor >= msl.size() || msl[cursor] != '}' ||
            !readBindlessBufferSlot(msl, argument, use.slot)) {
            pos = end;
            continue;
        }
        if (readBindlessBufferSlot(msl, argument + "Smplr", samplerSlot)) {
            use.samplerSlot = static_cast<std::int32_t>(samplerSlot);
        }
        bool seen = false;
        for (const auto& u : out) {
            if (u.vertex == vertex && u.form == form) {
                seen = true;
                break;
            }
        }
        if (!seen) {
            out.push_back(std::move(use));
        }
        pos = end;
    }
}

// A table's form: <s|i><1D|2D|3D|Cube|Rect|Buffer>[Array][MS][Shadow]_<f|i|u>
// and, for an image, _<r|w|rw|rwa>.
struct BindlessForm {
    bool valid = false;
    bool image = false;
    std::string dim;
    bool arrayed = false;
    bool multisample = false;
    bool shadow = false;
    char sampledType = 'f';
    // An image table's access: 'r' (read), 'w' (write), 'b' (read and
    // write) or 'a' (atomic operations, which read and write); 0 for a
    // sampler table.
    char access = 0;
};

BindlessForm decodeBindlessForm(const std::string& form) {
    BindlessForm f;
    if (form.size() < 4 || (form[0] != 's' && form[0] != 'i')) {
        return f;
    }
    f.image = form[0] == 'i';
    std::size_t at = 1;
    for (const char* dim : {"Buffer", "Cube", "Rect", "1D", "2D", "3D"}) {
        const std::size_t n = std::strlen(dim);
        if (form.compare(at, n, dim) == 0) {
            f.dim = dim;
            at += n;
            break;
        }
    }
    if (f.dim.empty()) {
        return f;
    }
    auto take = [&](const char* word) {
        const std::size_t n = std::strlen(word);
        if (form.compare(at, n, word) == 0) {
            at += n;
            return true;
        }
        return false;
    };
    f.arrayed = take("Array");
    f.multisample = take("MS");
    f.shadow = take("Shadow");
    if (at + 1 >= form.size() || form[at] != '_') {
        return f;
    }
    f.sampledType = form[at + 1];
    f.valid = f.sampledType == 'f' || f.sampledType == 'i' || f.sampledType == 'u';
    if (f.valid && f.image) {
        const std::string access = form.substr(std::min(form.size(), at + 2));
        f.access = access == "_r" ? 'r' : access == "_w" ? 'w' : access == "_rw" ? 'b'
            : access == "_rwa" ? 'a' : 0;
        f.valid = f.access != 0;
    }
    return f;
}

MTLTextureType bindlessFormTextureType(const BindlessForm& f) {
    if (f.dim == "1D") return f.arrayed ? MTLTextureType1DArray : MTLTextureType1D;
    if (f.dim == "3D") return MTLTextureType3D;
    if (f.dim == "Cube") return f.arrayed ? MTLTextureTypeCubeArray : MTLTextureTypeCube;
    if (f.dim == "Buffer") return MTLTextureTypeTextureBuffer;
    if (f.multisample) return f.arrayed ? MTLTextureType2DMultisampleArray : MTLTextureType2DMultisample;
    return f.arrayed ? MTLTextureType2DArray : MTLTextureType2D;  // 2D, Rect
}

// 'i', 'u' or 'f' (a floating-point, normalized or depth format) for the
// texel type a lookup of the format returns; `depth` for a depth format.
char bindlessPixelFormatSampledType(MTLPixelFormat format, bool& depth) {
    depth = false;
    switch (format) {
        case MTLPixelFormatR8Sint: case MTLPixelFormatR16Sint: case MTLPixelFormatR32Sint:
        case MTLPixelFormatRG8Sint: case MTLPixelFormatRG16Sint: case MTLPixelFormatRG32Sint:
        case MTLPixelFormatRGBA8Sint: case MTLPixelFormatRGBA16Sint: case MTLPixelFormatRGBA32Sint:
            return 'i';
        case MTLPixelFormatR8Uint: case MTLPixelFormatR16Uint: case MTLPixelFormatR32Uint:
        case MTLPixelFormatRG8Uint: case MTLPixelFormatRG16Uint: case MTLPixelFormatRG32Uint:
        case MTLPixelFormatRGBA8Uint: case MTLPixelFormatRGBA16Uint: case MTLPixelFormatRGBA32Uint:
        case MTLPixelFormatRGB10A2Uint: case MTLPixelFormatStencil8:
        case MTLPixelFormatX32_Stencil8:
            return 'u';
        case MTLPixelFormatDepth16Unorm: case MTLPixelFormatDepth32Float:
        case MTLPixelFormatDepth24Unorm_Stencil8: case MTLPixelFormatDepth32Float_Stencil8:
            depth = true;
            return 'f';
        default:
            return 'f';
    }
}

// Whether `texture` is of the type and texel type a lookup of the form takes:
// a value naming another texture reads the table's stand-in instead (the
// extension leaves such a lookup undefined, without program termination).
bool bindlessTextureMatchesForm(id<MTLTexture> texture, const BindlessForm& f) {
    if (texture == nil || texture.textureType != bindlessFormTextureType(f)) {
        return false;
    }
    bool depth = false;
    const char sampled = bindlessPixelFormatSampledType(texture.pixelFormat, depth);
    if (f.shadow) {
        return depth;
    }
    return sampled == f.sampledType;
}

std::uint64_t bindlessResourceId(id<MTLTexture> texture) {
    if (texture == nil) {
        return 0;
    }
    const MTLResourceID resourceId = texture.gpuResourceID;
    std::uint64_t value = 0;
    std::memcpy(&value, &resourceId, sizeof(value));
    return value;
}

std::uint64_t bindlessSamplerResourceId(id<MTLSamplerState> sampler) {
    if (sampler == nil) {
        return 0;
    }
    const MTLResourceID resourceId = sampler.gpuResourceID;
    std::uint64_t value = 0;
    std::memcpy(&value, &resourceId, sizeof(value));
    return value;
}

// A texture of the form's type, one texel (or one texel per sample) of zero
// where Metal lets the contents be written: what a lookup through a value
// that names no texture of the table reads.
void* makeBindlessStandInTexture(id<MTLDevice> device, const BindlessForm& f) {
    if (device == nil) {
        return nullptr;
    }
    // An image table's stand-in has one 32-bit component: every access a
    // table's form allows (reads, writes, both, atomic operations on an
    // integer one) takes that format on every GPU this runtime runs on.
    const MTLPixelFormat format = f.image
        ? (f.sampledType == 'i' ? MTLPixelFormatR32Sint
           : f.sampledType == 'u' ? MTLPixelFormatR32Uint
           : MTLPixelFormatR32Float)
        : f.shadow ? MTLPixelFormatDepth32Float
        : f.sampledType == 'i' ? MTLPixelFormatRGBA8Sint
        : f.sampledType == 'u' ? MTLPixelFormatRGBA8Uint
        : MTLPixelFormatRGBA8Unorm;
    if (f.dim == "Buffer") {
        id<MTLBuffer> storage = [device newBufferWithLength:256 options:MTLResourceStorageModeShared];
        if (storage == nil) {
            return nullptr;
        }
        std::memset([storage contents], 0, 256);
        MTLTextureDescriptor* bufferDescriptor =
            [MTLTextureDescriptor textureBufferDescriptorWithPixelFormat:format
                                                                   width:1
                                                         resourceOptions:MTLResourceStorageModeShared
                                                                   usage:MTLTextureUsageShaderRead];
        // The storage stays allocated for the context's life with the
        // texture it backs (one per table of a buffer form).
        id<MTLTexture> texture = [storage newTextureWithDescriptor:bufferDescriptor offset:0 bytesPerRow:256];
        return transferRetainedMetalObject(texture);
    }
    MTLTextureDescriptor* descriptor = [[MTLTextureDescriptor alloc] init];
    ScopedOwnedMetalObject descriptorRelease(descriptor);
    descriptor.textureType = bindlessFormTextureType(f);
    descriptor.pixelFormat = format;
    descriptor.width = 1;
    descriptor.height = 1;
    descriptor.depth = 1;
    descriptor.arrayLength = 1;
    descriptor.usage = MTLTextureUsageShaderRead;
    if (f.image) {
        descriptor.usage |= MTLTextureUsageShaderWrite;
        if (f.access == 'a' && f.sampledType != 'f') {
            descriptor.usage |= MTLTextureUsageShaderAtomic;
        }
    }
    const bool writable = !f.shadow && !f.multisample;
    descriptor.storageMode = writable ? MTLStorageModeShared : MTLStorageModePrivate;
    if (f.multisample) {
        descriptor.sampleCount = [device supportsTextureSampleCount:4] ? 4 : 2;
    }
    id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor];
    if (texture == nil) {
        return nullptr;
    }
    if (writable) {
        const std::uint8_t zero[16] = {};
        const NSUInteger slices = descriptor.textureType == MTLTextureTypeCube ? 6
            : descriptor.textureType == MTLTextureTypeCubeArray ? 6 : 1;
        for (NSUInteger slice = 0; slice < slices; ++slice) {
            [texture replaceRegion:MTLRegionMake3D(0, 0, 0, 1, 1, 1)
                       mipmapLevel:0
                             slice:slice
                         withBytes:zero
                       bytesPerRow:16
                     bytesPerImage:16];
        }
    }
    return transferRetainedMetalObject(texture);
}

// The texture target a sampler type of a uniform selects on a texture image
// unit, and the form of the table its lookups take.
bool bindlessSamplerUniformForm(GLenum type, GLenum& target, std::string& form) {
    struct Entry { GLenum type; GLenum target; const char* form; };
    static const Entry kEntries[] = {
        {GL_SAMPLER_1D, GL_TEXTURE_1D, "s1D_f"},
        {GL_SAMPLER_2D, GL_TEXTURE_2D, "s2D_f"},
        {GL_SAMPLER_3D, GL_TEXTURE_3D, "s3D_f"},
        {GL_SAMPLER_CUBE, GL_TEXTURE_CUBE_MAP, "sCube_f"},
        {GL_SAMPLER_1D_SHADOW, GL_TEXTURE_1D, "s1DShadow_f"},
        {GL_SAMPLER_2D_SHADOW, GL_TEXTURE_2D, "s2DShadow_f"},
        {GL_SAMPLER_1D_ARRAY, GL_TEXTURE_1D_ARRAY, "s1DArray_f"},
        {GL_SAMPLER_2D_ARRAY, GL_TEXTURE_2D_ARRAY, "s2DArray_f"},
        {GL_SAMPLER_1D_ARRAY_SHADOW, GL_TEXTURE_1D_ARRAY, "s1DArrayShadow_f"},
        {GL_SAMPLER_2D_ARRAY_SHADOW, GL_TEXTURE_2D_ARRAY, "s2DArrayShadow_f"},
        {GL_SAMPLER_2D_MULTISAMPLE, GL_TEXTURE_2D_MULTISAMPLE, "s2DMS_f"},
        {GL_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_TEXTURE_2D_MULTISAMPLE_ARRAY, "s2DArrayMS_f"},
        {GL_SAMPLER_CUBE_SHADOW, GL_TEXTURE_CUBE_MAP, "sCubeShadow_f"},
        {GL_SAMPLER_BUFFER, GL_TEXTURE_BUFFER, "sBuffer_f"},
        {GL_SAMPLER_2D_RECT, GL_TEXTURE_RECTANGLE, "sRect_f"},
        {GL_SAMPLER_2D_RECT_SHADOW, GL_TEXTURE_RECTANGLE, "sRectShadow_f"},
        {GL_SAMPLER_CUBE_MAP_ARRAY, GL_TEXTURE_CUBE_MAP_ARRAY, "sCubeArray_f"},
        {GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW, GL_TEXTURE_CUBE_MAP_ARRAY, "sCubeArrayShadow_f"},
        {GL_INT_SAMPLER_1D, GL_TEXTURE_1D, "s1D_i"},
        {GL_INT_SAMPLER_2D, GL_TEXTURE_2D, "s2D_i"},
        {GL_INT_SAMPLER_3D, GL_TEXTURE_3D, "s3D_i"},
        {GL_INT_SAMPLER_CUBE, GL_TEXTURE_CUBE_MAP, "sCube_i"},
        {GL_INT_SAMPLER_1D_ARRAY, GL_TEXTURE_1D_ARRAY, "s1DArray_i"},
        {GL_INT_SAMPLER_2D_ARRAY, GL_TEXTURE_2D_ARRAY, "s2DArray_i"},
        {GL_INT_SAMPLER_2D_MULTISAMPLE, GL_TEXTURE_2D_MULTISAMPLE, "s2DMS_i"},
        {GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_TEXTURE_2D_MULTISAMPLE_ARRAY, "s2DArrayMS_i"},
        {GL_INT_SAMPLER_BUFFER, GL_TEXTURE_BUFFER, "sBuffer_i"},
        {GL_INT_SAMPLER_2D_RECT, GL_TEXTURE_RECTANGLE, "sRect_i"},
        {GL_INT_SAMPLER_CUBE_MAP_ARRAY, GL_TEXTURE_CUBE_MAP_ARRAY, "sCubeArray_i"},
        {GL_UNSIGNED_INT_SAMPLER_1D, GL_TEXTURE_1D, "s1D_u"},
        {GL_UNSIGNED_INT_SAMPLER_2D, GL_TEXTURE_2D, "s2D_u"},
        {GL_UNSIGNED_INT_SAMPLER_3D, GL_TEXTURE_3D, "s3D_u"},
        {GL_UNSIGNED_INT_SAMPLER_CUBE, GL_TEXTURE_CUBE_MAP, "sCube_u"},
        {GL_UNSIGNED_INT_SAMPLER_1D_ARRAY, GL_TEXTURE_1D_ARRAY, "s1DArray_u"},
        {GL_UNSIGNED_INT_SAMPLER_2D_ARRAY, GL_TEXTURE_2D_ARRAY, "s2DArray_u"},
        {GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE, GL_TEXTURE_2D_MULTISAMPLE, "s2DMS_u"},
        {GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_TEXTURE_2D_MULTISAMPLE_ARRAY, "s2DArrayMS_u"},
        {GL_UNSIGNED_INT_SAMPLER_BUFFER, GL_TEXTURE_BUFFER, "sBuffer_u"},
        {GL_UNSIGNED_INT_SAMPLER_2D_RECT, GL_TEXTURE_RECTANGLE, "sRect_u"},
        {GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY, GL_TEXTURE_CUBE_MAP_ARRAY, "sCubeArray_u"},
    };
    for (const Entry& e : kEntries) {
        if (e.type == type) {
            target = e.target;
            form = e.form;
            return true;
        }
    }
    return false;
}

// The form an image uniform's lookups take, without the access the shader's
// memory qualifiers give it: i<dim>[Array]_<f|i|u>; empty for a type no
// image table is drawn for.
std::string bindlessImageUniformFormPrefix(GLenum type) {
    switch (type) {
        case GL_IMAGE_2D: return "i2D_f";
        case GL_IMAGE_2D_ARRAY: return "i2DArray_f";
        case GL_IMAGE_2D_RECT: return "iRect_f";
        case GL_IMAGE_3D: return "i3D_f";
        case GL_INT_IMAGE_2D: return "i2D_i";
        case GL_INT_IMAGE_2D_ARRAY: return "i2DArray_i";
        case GL_INT_IMAGE_2D_RECT: return "iRect_i";
        case GL_INT_IMAGE_3D: return "i3D_i";
        case GL_UNSIGNED_INT_IMAGE_2D: return "i2D_u";
        case GL_UNSIGNED_INT_IMAGE_2D_ARRAY: return "i2DArray_u";
        case GL_UNSIGNED_INT_IMAGE_2D_RECT: return "iRect_u";
        case GL_UNSIGNED_INT_IMAGE_3D: return "i3D_u";
        default: return std::string();
    }
}

// The texture target of the image type an image table's form names, or 0
// for the image types no table is drawn for (cube, buffer, one-dimensional
// and multisample images: the translator refuses their tables).
GLenum bindlessImageFormTarget(const BindlessForm& f) {
    if (!f.image || f.multisample) {
        return 0;
    }
    if (f.dim == "2D") {
        return f.arrayed ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    }
    if (f.dim == "Rect" && !f.arrayed) {
        return GL_TEXTURE_RECTANGLE;
    }
    if (f.dim == "3D" && !f.arrayed) {
        return GL_TEXTURE_3D;
    }
    return 0;
}

}  // namespace

GLContext::Impl::BindlessDescriptorTable* GLContext::Impl::bindlessTableForForm(const std::string& form) {
    if (const auto it = bindlessTables.find(form); it != bindlessTables.end()) {
        return &it->second;
    }
    const BindlessForm f = decodeBindlessForm(form);
    if (!f.valid || device == nil || (f.image && bindlessImageFormTarget(f) == 0)) {
        return nullptr;
    }
    if (bindlessStandInSampler == nullptr) {
        MTLSamplerDescriptor* descriptor = [[MTLSamplerDescriptor alloc] init];
        ScopedOwnedMetalObject descriptorRelease(descriptor);
        descriptor.supportArgumentBuffers = YES;
        bindlessStandInSampler = transferRetainedMetalObject([device newSamplerStateWithDescriptor:descriptor]);
        if (bindlessStandInSampler == nullptr) {
            return nullptr;
        }
    }
    BindlessDescriptorTable table;
    table.standInTexture = makeBindlessStandInTexture(device, f);
    if (table.standInTexture == nullptr) {
        return nullptr;
    }
    table.standInTextureId = bindlessResourceId((__bridge id<MTLTexture>)table.standInTexture);
    table.textureIds.assign(kBindlessTableEntries, table.standInTextureId);
    if (!f.image) {
        table.samplerIds.assign(kBindlessTableEntries,
                                bindlessSamplerResourceId((__bridge id<MTLSamplerState>)bindlessStandInSampler));
    }
    table.dirty = true;
    return &bindlessTables.emplace(form, std::move(table)).first->second;
}

// The sampler state of a texture handle: the copied sampler state's filters,
// address modes, border colour, level-of-detail clamps, comparison and
// anisotropy, made for argument buffers (unnormalized coordinates for a
// rectangle texture), one per distinct descriptor.
void* GLContext::Impl::bindlessSamplerStateFor(const GLTextureParameters& params, GLenum target) {
    const bool rectangle = target == GL_TEXTURE_RECTANGLE;
    std::vector<std::uint32_t> key;
    auto put = [&](std::uint32_t v) { key.push_back(v); };
    auto putFloat = [&](float v) { std::uint32_t bits = 0; std::memcpy(&bits, &v, sizeof(bits)); put(bits); };
    put(static_cast<std::uint32_t>(params.minFilter));
    put(static_cast<std::uint32_t>(params.magFilter));
    put(static_cast<std::uint32_t>(params.wrapS));
    put(static_cast<std::uint32_t>(params.wrapT));
    put(static_cast<std::uint32_t>(params.wrapR));
    putFloat(params.minLod);
    putFloat(params.maxLod);
    put(static_cast<std::uint32_t>(params.compareMode));
    put(static_cast<std::uint32_t>(params.compareFunc));
    putFloat(params.maxAnisotropy);
    put(params.borderColorIsInteger ? 1u : 0u);
    for (int i = 0; i < 4; ++i) {
        if (params.borderColorIsInteger) {
            put(static_cast<std::uint32_t>(params.borderColorInteger[i]));
        } else {
            putFloat(params.borderColor[i]);
        }
    }
    put(rectangle ? 1u : 0u);
    if (const auto it = bindlessHandleSamplers.find(key); it != bindlessHandleSamplers.end()) {
        return it->second;
    }
    if (device == nil) {
        return nullptr;
    }
    MTLSamplerDescriptor* descriptor = [[MTLSamplerDescriptor alloc] init];
    ScopedOwnedMetalObject descriptorRelease(descriptor);
    descriptor.minFilter = metalMinMagFilter(params.minFilter);
    descriptor.magFilter = metalMinMagFilter(params.magFilter);
    descriptor.mipFilter = metalMipFilter(params.minFilter);
    descriptor.sAddressMode = metalAddressMode(params.wrapS);
    descriptor.tAddressMode = metalAddressMode(params.wrapT);
    descriptor.rAddressMode = metalAddressMode(params.wrapR);
    applyMetalBorderColor(descriptor, params);
    descriptor.lodMinClamp = std::max(0.0f, params.minLod);
    descriptor.lodMaxClamp = std::max(descriptor.lodMinClamp, params.maxLod);
    descriptor.compareFunction = params.compareMode == GL_COMPARE_REF_TO_TEXTURE
        ? metalCompareFunction(params.compareFunc)
        : MTLCompareFunctionNever;
    descriptor.maxAnisotropy = static_cast<NSUInteger>(std::max(1.0f, std::min(16.0f, params.maxAnisotropy)));
    descriptor.supportArgumentBuffers = YES;
    if (rectangle) {
        descriptor.normalizedCoordinates = NO;
        descriptor.mipFilter = MTLSamplerMipFilterNotMipmapped;
        descriptor.magFilter = descriptor.minFilter;
        descriptor.maxAnisotropy = 1;
        auto clampMode = [](MTLSamplerAddressMode mode) {
            return mode == MTLSamplerAddressModeClampToBorderColor || mode == MTLSamplerAddressModeClampToZero
                ? mode : MTLSamplerAddressModeClampToEdge;
        };
        descriptor.sAddressMode = clampMode(descriptor.sAddressMode);
        descriptor.tAddressMode = clampMode(descriptor.tAddressMode);
        descriptor.rAddressMode = MTLSamplerAddressModeClampToEdge;
    }
    void* sampler = transferRetainedMetalObject([device newSamplerStateWithDescriptor:descriptor]);
    if (sampler == nullptr) {
        return nullptr;
    }
    // Past one less than the device's limit of distinct argument-buffer
    // sampler states, a state whose id is new is not kept (ruling: one
    // process-wide count, identical states counted once).
    const NSUInteger limit = [device maxArgumentBufferSamplerCount];
    if (noteArgumentBufferSamplerCreated(sampler) && limit > 0 &&
        distinctArgumentBufferSamplers() > static_cast<std::size_t>(limit - 1)) {
        noteArgumentBufferSamplerReleased(sampler);
        releaseRetainedMetalObject(sampler);
        return nullptr;
    }
    bindlessHandleSamplers.emplace(std::move(key), sampler);
    return sampler;
}

void GLContext::Impl::releaseBindlessTables() {
    for (auto& [form, table] : bindlessTables) {
        (void)form;
        releaseRetainedMetalObject(table.textureBuffer);
        releaseRetainedMetalObject(table.samplerBuffer);
        releaseRetainedMetalObject(table.standInTexture);
        table.textureBuffer = table.samplerBuffer = table.standInTexture = nullptr;
    }
    bindlessTables.clear();
    for (auto& [key, sampler] : bindlessHandleSamplers) {
        (void)key;
        noteArgumentBufferSamplerReleased(sampler);
        releaseRetainedMetalObject(sampler);
    }
    bindlessHandleSamplers.clear();
    releaseRetainedMetalObject(bindlessStandInSampler);
    bindlessStandInSampler = nullptr;
    for (auto& [value, binding] : bindlessImageViews) {
        (void)value;
        binding.invalidateMetalView();
    }
    bindlessImageViews.clear();
    for (auto& [value, twin] : bindlessAtomicTwins) {
        (void)value;
        releaseBindlessAtomicTwin(twin);
    }
    bindlessAtomicTwins.clear();
    bindlessAtomicTwinsInUse.clear();
}

// Every draw of the translated route whose vertex or fragment function takes
// descriptor tables: the entries of the resident texture handles and of the
// texture image units the program's sampler uniforms reference, the tables'
// buffers at the slots the functions declare, and every texture an entry
// names (made ready as the bound path makes a sampled texture ready, and
// listed for residency and for the reads the draw's ordering tracks).
void GLContext::Impl::resolveBindlessTables(GLProgramObject& program, TranslatedDrawInfo& info) {
    info.bindlessTableBindings.clear();
    info.bindlessResidentTextures.clear();
    info.bindlessWrittenResidentTextures.clear();
    if (!extensions::bindlessTextureRequested()) {
        return;
    }
    std::vector<BindlessTableUse> uses;
    if (info.vertexMSL != nullptr) {
        parseBindlessTableUses(*info.vertexMSL, true, uses);
    }
    if (info.fragmentMSL != nullptr) {
        parseBindlessTableUses(*info.fragmentMSL, false, uses);
    }
    if (uses.empty()) {
        return;
    }

    std::unordered_set<void*> resident;
    std::unordered_set<GLuint> readNames;
    prepareBindlessAtomicTwins(uses);
    // A texture an entry names, made ready to be read as the bound path makes
    // a sampled texture ready; null when it has no Metal texture. A lookup
    // through a handle or a unit reference reads the texture as a lookup
    // through a bound unit does (section 3.9.X): the texture's swizzle, its
    // base and maximum levels, its depth-stencil mode and its base format
    // take effect through the same sampling texture. A shadow form names the
    // texture itself, as before.
    // `lookupParams`: the sampler state the lookup takes (a handle's, taken
    // when the handle was made, or the unit's sampler object's), null for
    // the texture's own.
    auto readyTexture = [&](GLuint name, bool shadowForm,
                            const GLTextureParameters* lookupParams) -> id<MTLTexture> {
        GLTextureObject* texture = name != 0 ? objects->textures().get(name) : nullptr;
        if (texture == nullptr) {
            return nil;
        }
        if (readNames.insert(name).second) {
            if (texture->viewSourceTexture != 0) {
                (void)materializeTextureView(*texture);
            } else {
                (void)rebuildReleasedTextureStorage(*texture, name);
            }
            GpuResourceReadSet reads = {{GpuResourceAccess::Kind::Texture, name, kProducerAll}};
            if (texture->target == GL_TEXTURE_BUFFER && texture->desc.sourceBuffer != 0) {
                reads.push_back({GpuResourceAccess::Kind::Buffer, texture->desc.sourceBuffer, kProducerAll});
            }
            drainSamplerGpuProducers(reads);
            if (texture->target == GL_TEXTURE_BUFFER && texture->desc.sourceBuffer != 0) {
                (void)refreshBufferTextureView(*texture);
            }
            info.sampledTextureNames.push_back(name);
        }
        void* sampling = shadowForm ? texture->metalTexture : resolveSwizzledTexture(*texture);
        // EXT_texture_sRGB_decode: the lookup's decode state, as on the
        // other sampling routes.
        if (!shadowForm) {
            sampling = srgbDecodeSamplingTexture(
                *texture, sampling,
                lookupParams != nullptr ? *lookupParams : texture->params);
        }
        return (__bridge id<MTLTexture>)(sampling != nullptr ? sampling : texture->metalTexture);
    };
    auto setEntry = [](BindlessDescriptorTable& table, std::uint32_t entry,
                       std::uint64_t textureId, std::uint64_t samplerId) {
        if (table.textureIds[entry] != textureId || table.samplerIds[entry] != samplerId) {
            table.textureIds[entry] = textureId;
            table.samplerIds[entry] = samplerId;
            table.dirty = true;
        }
    };

    std::unordered_set<void*> writtenResident;
    for (const BindlessTableUse& use : uses) {
        if (!use.form.empty() && use.form[0] == 'i') {
            // A table of image values: one buffer of the views' resource ids.
            BindlessImageTableResult image;
            const auto& imageLayout = use.vertex ? program.vertexUniformLayout : program.fragmentUniformLayout;
            if (!fillBindlessImageTable(program, imageLayout, use.form, image)) {
                continue;
            }
            TranslatedDrawInfo::BindlessTableBinding images;
            images.metalSlot = use.slot;
            images.metalBuffer = image.tableBuffer;
            images.isVertex = use.vertex;
            images.isFragment = !use.vertex;
            info.bindlessTableBindings.push_back(images);
            resident.insert(image.readTextures.begin(), image.readTextures.end());
            writtenResident.insert(image.writtenTextures.begin(), image.writtenTextures.end());
            // The marks an image unit gives the textures it names: the draw
            // waits for their writers, and its writes make the Metal texture
            // the newer store of every level a reader takes.
            for (GLuint name : image.readNames) {
                if (std::find(info.readImageTextureNames.begin(), info.readImageTextureNames.end(), name) ==
                    info.readImageTextureNames.end()) {
                    info.readImageTextureNames.push_back(name);
                }
            }
            for (GLuint name : image.writtenNames) {
                if (std::find(info.writtenImageTextureNames.begin(), info.writtenImageTextureNames.end(), name) ==
                    info.writtenImageTextureNames.end()) {
                    info.writtenImageTextureNames.push_back(name);
                }
            }
            continue;
        }
        BindlessDescriptorTable* table = bindlessTableForForm(use.form);
        if (table == nullptr || use.samplerSlot < 0) {
            continue;
        }
        const BindlessForm f = decodeBindlessForm(use.form);
        const std::uint64_t standInSamplerId =
            bindlessSamplerResourceId((__bridge id<MTLSamplerState>)bindlessStandInSampler);

        // The resident texture handles (section 3.9.X).
        std::unordered_set<std::uint32_t> visited;
        bindlessHandles.forEachResidentTexture([&](GLuint64 value, const BindlessTextureHandles::TextureHandle& h) {
            const std::uint32_t entry = static_cast<std::uint32_t>(value & BindlessTextureHandles::kMaxEntries);
            if (entry < BindlessTextureHandles::kTextureUnitEntries || entry >= kBindlessTableEntries) {
                return;
            }
            visited.insert(entry);
            id<MTLTexture> texture = readyTexture(h.texture, f.shadow, &h.samplerState);
            const GLTextureObject* object = objects->textures().get(h.texture);
            const GLenum target = object != nullptr
                ? (object->desc.target != 0 ? object->desc.target : object->target) : 0;
            if (!bindlessTextureMatchesForm(texture, f)) {
                setEntry(*table, entry, table->standInTextureId, standInSamplerId);
                table->filled.erase(entry);
                table->handleEntries.insert(entry);
                return;
            }
            id<MTLSamplerState> sampler =
                (__bridge id<MTLSamplerState>)bindlessSamplerStateFor(h.samplerState, target);
            setEntry(*table, entry, bindlessResourceId(texture),
                     sampler != nil ? bindlessSamplerResourceId(sampler) : standInSamplerId);
            table->filled[entry] = (__bridge void*)texture;
            table->handleEntries.insert(entry);
        });
        // An entry of a handle made non-resident or deleted names the stand-in.
        for (auto it = table->handleEntries.begin(); it != table->handleEntries.end();) {
            if (visited.count(*it) == 0) {
                setEntry(*table, *it, table->standInTextureId, standInSamplerId);
                table->filled.erase(*it);
                it = table->handleEntries.erase(it);
            } else {
                ++it;
            }
        }

        // The texture image units the program's sampler uniforms of this
        // form reference (a value below kTextureUnitEntries). A unit entry
        // an earlier draw filled and this one does not reference names the
        // stand-in again, so every entry the table holds names a texture
        // this draw makes resident.
        std::unordered_set<std::uint32_t> unitsNow;
        const auto& layout = use.vertex ? program.vertexUniformLayout : program.fragmentUniformLayout;
        for (const auto& entryLayout : layout) {
            if (!entryLayout.handleValue || entryLayout.location < 0) {
                continue;
            }
            const GLProgramUniformInfo* uniform = bindlessUniformAtLocation(program, entryLayout.location);
            GLenum unitTarget = 0;
            std::string unitForm;
            if (uniform == nullptr || !bindlessSamplerUniformForm(uniform->type, unitTarget, unitForm) ||
                unitForm != use.form) {
                continue;
            }
            const auto valueIt = program.uniformValues.find(entryLayout.location);
            if (valueIt == program.uniformValues.end()) {
                continue;
            }
            const GLProgramUniformValue& value = valueIt->second;
            const std::size_t elements = entryLayout.arrayCount > 0 ? entryLayout.arrayCount : 1u;
            for (std::size_t k = 0; k < elements; ++k) {
                const std::size_t source = entryLayout.sourceElementOffset + k;
                std::uint64_t v = 0;
                if (source < value.uint64s.size()) {
                    v = value.uint64s[source];
                } else if (source < value.ints.size()) {
                    v = static_cast<std::uint32_t>(value.ints[source]);
                }
                if (v >= BindlessTextureHandles::kTextureUnitEntries) {
                    continue;  // a handle, or out of range
                }
                const GLuint unit = static_cast<GLuint>(v);
                unitsNow.insert(unit);
                const GLuint name = state->boundTextureOnUnit(unit, unitTarget);
                const GLTextureParameters* unitParams = nullptr;
                if (const GLuint unitSampler = state->boundSampler(unit); unitSampler != 0) {
                    if (GLSamplerObject* unitSamplerObject = objects->samplers().get(unitSampler)) {
                        unitParams = &unitSamplerObject->params;
                    }
                }
                id<MTLTexture> texture = readyTexture(name, f.shadow, unitParams);
                GLTextureObject* object = name != 0 ? objects->textures().get(name) : nullptr;
                void* sampler = nullptr;
                if (object != nullptr) {
                    if (const GLuint samplerName = state->boundSampler(unit); samplerName != 0) {
                        if (GLSamplerObject* samplerObject = objects->samplers().get(samplerName)) {
                            sampler = samplerStateForTarget(*samplerObject, unitTarget);
                        }
                    }
                    if (sampler == nullptr) {
                        if (object->samplerDirty || object->metalSampler == nullptr) {
                            (void)rebuildTextureSamplerState(name, *object);
                        }
                        sampler = object->metalSampler;
                    }
                }
                if (object == nullptr || sampler == nullptr || !bindlessTextureMatchesForm(texture, f)) {
                    setEntry(*table, unit, table->standInTextureId, standInSamplerId);
                    table->filled.erase(unit);
                    continue;
                }
                setEntry(*table, unit, bindlessResourceId(texture),
                         bindlessSamplerResourceId((__bridge id<MTLSamplerState>)sampler));
                table->filled[unit] = (__bridge void*)texture;
            }
        }
        for (const std::uint32_t unit : table->unitEntries) {
            if (unitsNow.count(unit) == 0) {
                setEntry(*table, unit, table->standInTextureId, standInSamplerId);
                table->filled.erase(unit);
            }
        }
        table->unitEntries = std::move(unitsNow);

        if (table->dirty || table->textureBuffer == nullptr || table->samplerBuffer == nullptr) {
            id<MTLBuffer> textures = [device newBufferWithBytes:table->textureIds.data()
                                                         length:table->textureIds.size() * sizeof(std::uint64_t)
                                                        options:MTLResourceStorageModeShared];
            id<MTLBuffer> samplers = [device newBufferWithBytes:table->samplerIds.data()
                                                         length:table->samplerIds.size() * sizeof(std::uint64_t)
                                                        options:MTLResourceStorageModeShared];
            if (textures == nil || samplers == nil) {
                releaseOwnedMetalObject(textures);
                releaseOwnedMetalObject(samplers);
                continue;
            }
            releaseRetainedMetalObject(table->textureBuffer);
            releaseRetainedMetalObject(table->samplerBuffer);
            table->textureBuffer = transferRetainedMetalObject(textures);
            table->samplerBuffer = transferRetainedMetalObject(samplers);
            table->dirty = false;
        }
        TranslatedDrawInfo::BindlessTableBinding textures;
        textures.metalSlot = use.slot;
        textures.metalBuffer = table->textureBuffer;
        textures.isVertex = use.vertex;
        textures.isFragment = !use.vertex;
        info.bindlessTableBindings.push_back(textures);
        TranslatedDrawInfo::BindlessTableBinding samplers = textures;
        samplers.metalSlot = static_cast<std::uint32_t>(use.samplerSlot);
        samplers.metalBuffer = table->samplerBuffer;
        info.bindlessTableBindings.push_back(samplers);
        resident.insert(table->standInTexture);
        for (const auto& [entry, texture] : table->filled) {
            (void)entry;
            if (texture != nullptr) {
                resident.insert(texture);
            }
        }
    }
    // A texture both read and written is made resident once, for both.
    for (void* texture : writtenResident) {
        resident.erase(texture);
    }
    info.bindlessResidentTextures.assign(resident.begin(), resident.end());
    info.bindlessWrittenResidentTextures.assign(writtenResident.begin(), writtenResident.end());
}

// ---- Image tables (the lookups made through image values) ----
//
// An image table's entry names a texture view: a resident image handle's
// (section 3.9.X: the level, one layer or all layers, and the format the
// handle names, as GetImageHandleARB took them, with the access
// MakeImageHandleResidentARB gave), made and kept as BindImageTexture's view
// of a unit is (resolveImageMetalTextureImpl), and checked against section
// 8.26 as a unit is (imageBindingAccessValid). An access the section makes
// invalid, a handle no longer resident and every entry nothing fills name
// the table's stand-in (one texel of zero; the extension leaves such an
// access undefined without program termination). The textures a readable
// table names are read by the draw and the ones a write-capable table names
// written, as for the image units.
bool GLContext::Impl::fillBindlessImageTable(GLProgramObject& program,
                                             const std::vector<GLProgramObject::UniformLayoutEntry>& layout,
                                             const std::string& form,
                                             BindlessImageTableResult& out) {
    BindlessDescriptorTable* table = bindlessTableForForm(form);
    if (table == nullptr) {
        return false;
    }
    const BindlessForm f = decodeBindlessForm(form);
    const GLenum shaderTarget = bindlessImageFormTarget(f);
    const bool tableReads = f.access != 'w';
    const bool tableWrites = f.access != 'r';
    std::unordered_set<void*> readViews;
    std::unordered_set<void*> writtenViews;
    std::unordered_set<GLuint> readNames;
    std::unordered_set<GLuint> writtenNames;
    auto setEntry = [&](std::uint32_t entry, std::uint64_t textureId) {
        if (table->textureIds[entry] != textureId) {
            table->textureIds[entry] = textureId;
            table->dirty = true;
        }
    };
    // A texture an entry names: its writers drained before a read, its
    // deferred clears made real, and the marks of its access.
    auto noteTexture = [&](GLuint name, void* view, bool reads, bool writes) {
        materializePendingFboClearsForTextureAliases(name);
        if (reads && readNames.insert(name).second) {
            const GLTextureObject* texture = objects->textures().get(name);
            GpuResourceReadSet imageReads = {{GpuResourceAccess::Kind::Texture, name, kProducerAll}};
            if (texture != nullptr && texture->target == GL_TEXTURE_BUFFER && texture->desc.sourceBuffer != 0) {
                imageReads.push_back({GpuResourceAccess::Kind::Buffer, texture->desc.sourceBuffer, kProducerAll});
            }
            drainPendingGpuProducers(imageReads);
        }
        if (writes) {
            writtenNames.insert(name);
            writtenViews.insert(view);
        } else {
            readViews.insert(view);
        }
    };

    // The views of the handles that are no longer resident go.
    for (auto it = bindlessImageViews.begin(); it != bindlessImageViews.end();) {
        const BindlessTextureHandles::ImageHandle* h = bindlessHandles.findImage(it->first);
        if (h == nullptr || !h->resident) {
            it->second.invalidateMetalView();
            it = bindlessImageViews.erase(it);
        } else {
            ++it;
        }
    }

    // The resident image handles (section 3.9.X).
    std::unordered_set<std::uint32_t> visited;
    bindlessHandles.forEachResidentImage([&](GLuint64 value, const BindlessTextureHandles::ImageHandle& h) {
        const std::uint32_t entry = static_cast<std::uint32_t>(value & BindlessTextureHandles::kMaxEntries);
        if (entry < BindlessTextureHandles::kImageUnitEntries || entry >= kBindlessTableEntries) {
            return;
        }
        visited.insert(entry);
        table->handleEntries.insert(entry);
        ImageBinding& ib = bindlessImageViews[value];
        ib.texture = h.texture;
        ib.level = h.level;
        ib.layered = h.layered ? GL_TRUE : GL_FALSE;
        ib.layer = h.layer;
        ib.format = h.format;
        ib.access = h.access;
        GLTextureObject* texObj = objects->textures().get(h.texture);
        void* view = nullptr;
        if (texObj != nullptr && shaderTarget != 0) {
            (void)rebuildReleasedTextureStorage(*texObj, h.texture);
            const bool copied =
                std::find(bindlessAtomicTwinsInUse.begin(), bindlessAtomicTwinsInUse.end(), value) !=
                bindlessAtomicTwinsInUse.end();
            if (copied && texObj->metalTexture != nullptr && imageBindingAccessValid(ib, texObj)) {
                // The copy, as R32 unsigned for a table of unsigned images
                // (the atomic one) and as R32 floating point for the others.
                BindlessAtomicTwin& twin = bindlessAtomicTwins[value];
                ImageBinding& tb = f.sampledType == 'u' ? twin.uintBinding : twin.floatBinding;
                view = resolveImageMetalTextureImpl(texObj, h.texture, ib.level,
                                                    f.sampledType == 'u' ? GL_R32UI : GL_R32F,
                                                    ib.layered, ib.layer, shaderTarget,
                                                    tb.metalLevelView, tb.cachedViewTexture,
                                                    tb.cachedViewLevel, tb.cachedViewFormat,
                                                    tb.cachedViewLayered, tb.cachedViewLayer,
                                                    tb.cachedViewTarget, twin.storage);
            } else if (texObj->metalTexture != nullptr && imageBindingAccessValid(ib, texObj)) {
                if (texObj->viewSourceTexture == 0) {
                    (void)restoreR5PrimaryTextureIfNeeded(*texObj, h.texture);
                }
                view = resolveImageMetalTextureImpl(texObj, h.texture, ib.level, ib.format,
                                                    ib.layered, ib.layer, shaderTarget,
                                                    ib.metalLevelView, ib.cachedViewTexture,
                                                    ib.cachedViewLevel, ib.cachedViewFormat,
                                                    ib.cachedViewLayered, ib.cachedViewLayer,
                                                    ib.cachedViewTarget);
            }
        }
        if (view == nullptr || !bindlessTextureMatchesForm((__bridge id<MTLTexture>)view, f)) {
            setEntry(entry, table->standInTextureId);
            table->filled.erase(entry);
            return;
        }
        setEntry(entry, bindlessResourceId((__bridge id<MTLTexture>)view));
        table->filled[entry] = view;
        noteTexture(h.texture, view, tableReads, tableWrites);
    });
    // An entry of a handle made non-resident or deleted names the stand-in.
    for (auto it = table->handleEntries.begin(); it != table->handleEntries.end();) {
        if (visited.count(*it) == 0) {
            setEntry(*it, table->standInTextureId);
            table->filled.erase(*it);
            it = table->handleEntries.erase(it);
        } else {
            ++it;
        }
    }

    // The image units the program's image uniforms of this form reference
    // (a value below kImageUnitEntries, section 2.14.6 as the extension edits
    // it): the view the bound path makes for the unit (resolveImageBindings),
    // the unit's access, and section 8.26's rules for the unit. A unit entry
    // an earlier draw filled and this one does not reference names the
    // stand-in again.
    std::unordered_set<std::uint32_t> unitsNow;
    for (const auto& entryLayout : layout) {
        if (!entryLayout.handleValue || entryLayout.location < 0) {
            continue;
        }
        const GLProgramUniformInfo* uniform = bindlessUniformAtLocation(program, entryLayout.location);
        const std::string uniformForm =
            uniform != nullptr ? bindlessImageUniformFormPrefix(uniform->type) + "_" : std::string();
        if (uniformForm.size() < 2 || form.compare(0, uniformForm.size(), uniformForm) != 0) {
            continue;
        }
        const auto valueIt = program.uniformValues.find(entryLayout.location);
        if (valueIt == program.uniformValues.end()) {
            continue;
        }
        const GLProgramUniformValue& value = valueIt->second;
        const std::size_t elements = entryLayout.arrayCount > 0 ? entryLayout.arrayCount : 1u;
        for (std::size_t k = 0; k < elements; ++k) {
            const std::size_t source = entryLayout.sourceElementOffset + k;
            std::uint64_t v = 0;
            if (source < value.uint64s.size()) {
                v = value.uint64s[source];
            } else if (source < value.ints.size()) {
                v = static_cast<std::uint32_t>(value.ints[source]);
            }
            if (v >= BindlessTextureHandles::kImageUnitEntries || v >= kMaxImageUnits) {
                continue;  // a handle, or out of range
            }
            const std::uint32_t unit = static_cast<std::uint32_t>(v);
            unitsNow.insert(unit);
            ImageBinding& ib = imageBindings[unit];
            GLTextureObject* texObj = ib.texture != 0 ? objects->textures().get(ib.texture) : nullptr;
            void* view = nullptr;
            if (texObj != nullptr && shaderTarget != 0) {
                (void)rebuildReleasedTextureStorage(*texObj, ib.texture);
                if (texObj->metalTexture != nullptr && imageBindingAccessValid(ib, texObj)) {
                    view = resolveImageMetalTexture(ib, texObj, shaderTarget);
                }
            }
            if (view == nullptr || !bindlessTextureMatchesForm((__bridge id<MTLTexture>)view, f)) {
                setEntry(unit, table->standInTextureId);
                table->filled.erase(unit);
                continue;
            }
            setEntry(unit, bindlessResourceId((__bridge id<MTLTexture>)view));
            table->filled[unit] = view;
            noteTexture(ib.texture, view, tableReads && ib.access != GL_WRITE_ONLY,
                        tableWrites && ib.access != GL_READ_ONLY);
        }
    }
    for (const std::uint32_t unit : table->unitEntries) {
        if (unitsNow.count(unit) == 0) {
            setEntry(unit, table->standInTextureId);
            table->filled.erase(unit);
        }
    }
    table->unitEntries = std::move(unitsNow);

    if (table->dirty || table->textureBuffer == nullptr) {
        id<MTLBuffer> textures = [device newBufferWithBytes:table->textureIds.data()
                                                     length:table->textureIds.size() * sizeof(std::uint64_t)
                                                    options:MTLResourceStorageModeShared];
        if (textures == nil) {
            return false;
        }
        releaseRetainedMetalObject(table->textureBuffer);
        table->textureBuffer = transferRetainedMetalObject(textures);
        table->dirty = false;
    }
    out.tableBuffer = table->textureBuffer;
    // The stand-in takes the table's access too: a store through a value
    // that names no image lands there.
    (tableWrites ? writtenViews : readViews).insert(table->standInTexture);
    for (void* view : writtenViews) {
        readViews.erase(view);
    }
    out.readTextures.assign(readViews.begin(), readViews.end());
    out.writtenTextures.assign(writtenViews.begin(), writtenViews.end());
    out.readNames.assign(readNames.begin(), readNames.end());
    out.writtenNames.assign(writtenNames.begin(), writtenNames.end());
    (void)program;
    (void)layout;
    return true;
}

// The atomic copies of a draw or a dispatch whose tables take atomic
// operations on unsigned images (a floating-point atomic's table): every
// resident image handle of format R32F whose texture is R32F gets its copy,
// made current from the texture once the work that writes the texture has
// run. A draw without such a table uses none.
template <typename Uses>
void GLContext::Impl::prepareBindlessAtomicTwins(const Uses& uses) {
    bindlessAtomicTwinsInUse.clear();
    bool atomicTable = false;
    for (const auto& use : uses) {
        const BindlessForm f = decodeBindlessForm(use.form);
        atomicTable = atomicTable || (f.valid && f.image && f.access == 'a' && f.sampledType == 'u');
    }
    // The copies of handles that are no longer resident go.
    for (auto it = bindlessAtomicTwins.begin(); it != bindlessAtomicTwins.end();) {
        const BindlessTextureHandles::ImageHandle* h = bindlessHandles.findImage(it->first);
        if (h == nullptr || !h->resident) {
            releaseBindlessAtomicTwin(it->second);
            it = bindlessAtomicTwins.erase(it);
        } else {
            ++it;
        }
    }
    if (!atomicTable) {
        return;
    }
    bindlessHandles.forEachResidentImage([&](GLuint64 value, const BindlessTextureHandles::ImageHandle& h) {
        if (h.format != GL_R32F) {
            return;
        }
        GLTextureObject* texObj = objects->textures().get(h.texture);
        if (texObj == nullptr) {
            return;
        }
        (void)rebuildReleasedTextureStorage(*texObj, h.texture);
        if (texObj->metalTexture == nullptr || !ensureBindlessAtomicTwin(value, h.texture, *texObj)) {
            return;
        }
        materializePendingFboClearsForTextureAliases(h.texture);
        drainPendingGpuProducers({{GpuResourceAccess::Kind::Texture, h.texture, kProducerAll}});
        if (frameGraph != nullptr) {
            frameGraph->flushForReadback();
        }
        if (copyBindlessAtomicTwinTexels(texObj->metalTexture, bindlessAtomicTwins[value].floatView)) {
            bindlessAtomicTwinsInUse.push_back(value);
        }
    });
}

// Once the draw or the dispatch that used them has run: each texture takes
// its copy's texels back (every level and slice), so every reader of the
// texture finds what the atomic operations, stores and loads of the draw
// left there.
void GLContext::Impl::returnBindlessAtomicTwins() {
    if (bindlessAtomicTwinsInUse.empty()) {
        return;
    }
    if (frameGraph != nullptr) {
        frameGraph->flushForReadback();
    }
    for (GLuint64 value : bindlessAtomicTwinsInUse) {
        const auto it = bindlessAtomicTwins.find(value);
        if (it == bindlessAtomicTwins.end()) {
            continue;
        }
        GLTextureObject* texObj = objects->textures().get(it->second.texture);
        if (texObj == nullptr || texObj->metalTexture == nullptr ||
            texObj->metalTexture != it->second.sourceTexture) {
            continue;
        }
        (void)copyBindlessAtomicTwinTexels(it->second.floatView, texObj->metalTexture);
    }
    bindlessAtomicTwinsInUse.clear();
}

// The copy of a texture's Metal texture: the same type, size, levels and
// slices in R32 unsigned storage (shader reads, writes and atomic operations,
// and views of another format), with an R32 floating-point view of all of
// it. Made again when the texture's Metal texture is another one.
bool GLContext::Impl::ensureBindlessAtomicTwin(GLuint64 value, GLuint name, GLTextureObject& texObj) {
    id<MTLTexture> source = (__bridge id<MTLTexture>)texObj.metalTexture;
    if (source == nil || device == nil || source.pixelFormat != MTLPixelFormatR32Float ||
        source.sampleCount > 1) {
        return false;
    }
    BindlessAtomicTwin& twin = bindlessAtomicTwins[value];
    if (twin.storage != nullptr && twin.sourceTexture == texObj.metalTexture && twin.texture == name) {
        return true;
    }
    releaseBindlessAtomicTwin(twin);
    MTLTextureDescriptor* descriptor = [[MTLTextureDescriptor alloc] init];
    ScopedOwnedMetalObject descriptorRelease(descriptor);
    descriptor.textureType = source.textureType;
    descriptor.pixelFormat = MTLPixelFormatR32Uint;
    descriptor.width = source.width;
    descriptor.height = source.height;
    descriptor.depth = source.depth;
    descriptor.mipmapLevelCount = source.mipmapLevelCount;
    descriptor.arrayLength = source.arrayLength;
    descriptor.storageMode = MTLStorageModePrivate;
    descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite |
                       MTLTextureUsageShaderAtomic | MTLTextureUsagePixelFormatView;
    id<MTLTexture> storage = [device newTextureWithDescriptor:descriptor];
    id<MTLTexture> floatView = storage != nil ? [storage newTextureViewWithPixelFormat:MTLPixelFormatR32Float] : nil;
    if (storage == nil || floatView == nil) {
        releaseOwnedMetalObject(floatView);
        releaseOwnedMetalObject(storage);
        bindlessAtomicTwins.erase(value);
        return false;
    }
    twin.storage = transferRetainedMetalObject(storage);
    twin.floatView = transferRetainedMetalObject(floatView);
    twin.sourceTexture = texObj.metalTexture;
    twin.texture = name;
    return true;
}

void GLContext::Impl::releaseBindlessAtomicTwin(BindlessAtomicTwin& twin) {
    twin.uintBinding.invalidateMetalView();
    twin.floatBinding.invalidateMetalView();
    releaseRetainedMetalObject(twin.floatView);
    releaseRetainedMetalObject(twin.storage);
    twin.floatView = twin.storage = twin.sourceTexture = nullptr;
    twin.texture = 0;
}

// Every level and slice of one texture into another of the same type, size
// and pixel format, on the GPU; the copy has run when this returns.
bool GLContext::Impl::copyBindlessAtomicTwinTexels(void* from, void* to) {
    id<MTLTexture> source = (__bridge id<MTLTexture>)from;
    id<MTLTexture> destination = (__bridge id<MTLTexture>)to;
    if (source == nil || destination == nil) {
        return false;
    }
    auto lease = makeCommandBuffer(AppGLCommandReason::TextureUpload);
    id<MTLCommandBuffer> commandBuffer = lease.get();
    if (commandBuffer == nil) {
        return false;
    }
    id<MTLBlitCommandEncoder> blit = [commandBuffer blitCommandEncoder];
    if (blit == nil) {
        return false;
    }
    [blit copyFromTexture:source toTexture:destination];
    [blit endEncoding];
    return lease.commitAndWait(AppGLCommandReason::TextureUpload);
}

// A dispatch whose kernel takes image tables: each table's buffer at the slot
// the translator gave it, every view its entries name made resident for the
// kernel (for reading, or for reading and writing), and the textures they are
// views of in the dispatch's reads and writes, as for the image units.
void GLContext::Impl::resolveBindlessComputeTables(GLProgramObject& program,
                                                   ComputeDispatchInfo& info,
                                                   GpuResourceReadSet& reads,
                                                   GpuResourceWriteSet& writes) {
    info.bindlessTableBuffers.clear();
    info.bindlessResidentTextures.clear();
    info.bindlessWrittenResidentTextures.clear();
    if (!extensions::bindlessTextureRequested()) {
        return;
    }
    std::vector<BindlessTableUse> uses;
    parseBindlessTableUses(program.computeMSL, false, uses);
    prepareBindlessAtomicTwins(uses);
    std::unordered_set<void*> resident;
    std::unordered_set<void*> written;
    for (const BindlessTableUse& use : uses) {
        if (use.form.empty() || use.form[0] != 'i') {
            continue;
        }
        BindlessImageTableResult image;
        if (!fillBindlessImageTable(program, program.computeUniformLayout, use.form, image)) {
            continue;
        }
        ComputeDispatchInfo::BindlessTableBinding table;
        table.metalSlot = use.slot;
        table.metalBuffer = image.tableBuffer;
        info.bindlessTableBuffers.push_back(table);
        resident.insert(image.readTextures.begin(), image.readTextures.end());
        written.insert(image.writtenTextures.begin(), image.writtenTextures.end());
        for (GLuint name : image.readNames) {
            reads.push_back({GpuResourceAccess::Kind::Texture, name, kProducerAll});
        }
        for (GLuint name : image.writtenNames) {
            writes.push_back({GpuResourceAccess::Kind::Texture, name,
                              kProducerComputeWrite | kProducerStorageImageWrite});
            // The kernel's stores make the Metal texture the newer store.
            prepareLazyFboCanonicalClearForTextureGpuWrite(name, "compute-bindless-image-write");
        }
    }
    for (void* texture : written) {
        resident.erase(texture);
    }
    info.bindlessResidentTextures.assign(resident.begin(), resident.end());
    info.bindlessWrittenResidentTextures.assign(written.begin(), written.end());
}

// Whether a texture, a sampler object or a buffer bound to a buffer texture is
// referenced by a texture or image handle: such a texture's parameters and
// image specification, and such a sampler's parameters, may not change.
bool GLContext::bindlessHandleReferencesTexture(GLuint texture) const {
    return texture != 0 && !impl_->bindlessHandles.empty() && impl_->bindlessHandles.referencesTexture(texture);
}

bool GLContext::bindlessHandleReferencesSampler(GLuint sampler) const {
    return sampler != 0 && !impl_->bindlessHandles.empty() && impl_->bindlessHandles.referencesSampler(sampler);
}

bool GLContext::bindlessHandleReferencesBufferTexture(GLuint buffer) const {
    if (buffer == 0 || impl_->bindlessHandles.empty()) {
        return false;
    }
    bool referenced = false;
    impl_->bindlessHandles.forEachReferencedTexture([&](GLuint texture) {
        if (referenced) {
            return;
        }
        const GLTextureObject* object = impl_->objects->textures().get(texture);
        if (object != nullptr && object->desc.target == GL_TEXTURE_BUFFER && object->desc.sourceBuffer == buffer) {
            referenced = true;
        }
    });
    return referenced;
}
