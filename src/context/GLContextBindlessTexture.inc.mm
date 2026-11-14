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
        if (recordDisplayListCallback([index, captured](GLContext& replayContext) {
                (void)replayContext.vertexAttribL1ui64(index, &captured);
            })) {
            return true;
        }
    }
    impl_->immediateUint64Attribs[index] = *value;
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
