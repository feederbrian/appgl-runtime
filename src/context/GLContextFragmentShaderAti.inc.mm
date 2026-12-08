// This file is textually included by GLContext.mm. Do not compile it directly.
// GL_ATI_fragment_shader: the commands of the fragment shader objects and the
// extension's state values (its section 3.8.11 and New State). The objects,
// the recording of a definition and the errors are the context's
// atifs::ContextState (shader/FragmentShaderAti.h); these members raise its
// errors and answer the queries. The commands are reached only while
// extensions::atiFragmentShaderAvailable() is true (the runtime's entry
// points return at once otherwise).

namespace {

// The registers whose texture units the implementation has (the texture
// image units a fragment shader samples) and the texture coordinate sets a
// fragment shader receives, each at most what the extension names.
atifs::Limits atiFragmentShaderLimits(const GLCapabilities* capabilities) {
    atifs::Limits limits;
    GLint value = 0;
    if (capabilities != nullptr && capabilities->queryInteger(GL_MAX_TEXTURE_IMAGE_UNITS, &value) && value > 0) {
        limits.registers = std::min<int>(value, atifs::kRegisters);
    }
    if (capabilities != nullptr && capabilities->queryInteger(0x8871 /* MAX_TEXTURE_COORDS */, &value) &&
        value > 0) {
        limits.coordinateSets = std::min<int>(value, atifs::kCoordinateSets);
    }
    return limits;
}

}  // namespace

GLuint GLContext::genFragmentShadersAti(GLuint range) {
    GLenum error = GL_NO_ERROR;
    const GLuint first = impl_->atiFragmentShader.generate(range, error);
    if (error != GL_NO_ERROR) {
        pushError(error, "glGenFragmentShadersATI", impl_->atiFragmentShader.reason());
    }
    return first;
}

void GLContext::bindFragmentShaderAti(GLuint id) {
    const GLenum error = impl_->atiFragmentShader.bind(id);
    if (error != GL_NO_ERROR) {
        pushError(error, "glBindFragmentShaderATI", impl_->atiFragmentShader.reason());
    }
}

void GLContext::deleteFragmentShaderAti(GLuint id) {
    const GLenum error = impl_->atiFragmentShader.erase(id);
    if (error != GL_NO_ERROR) {
        pushError(error, "glDeleteFragmentShaderATI", impl_->atiFragmentShader.reason());
    }
}

void GLContext::beginFragmentShaderAti() {
    const GLenum error = impl_->atiFragmentShader.begin();
    if (error != GL_NO_ERROR) {
        pushError(error, "glBeginFragmentShaderATI", impl_->atiFragmentShader.reason());
    }
}

void GLContext::endFragmentShaderAti() {
    const GLenum error = impl_->atiFragmentShader.end();
    if (error != GL_NO_ERROR) {
        pushError(error, "glEndFragmentShaderATI", impl_->atiFragmentShader.reason());
    }
}

void GLContext::passTexCoordAti(GLuint dst, GLuint coord, GLenum swizzle) {
    const GLenum error = impl_->atiFragmentShader.passTexCoord(
        dst, coord, swizzle, atiFragmentShaderLimits(impl_->capabilities.get()));
    if (error != GL_NO_ERROR) {
        pushError(error, "glPassTexCoordATI", impl_->atiFragmentShader.reason());
    }
}

void GLContext::sampleMapAti(GLuint dst, GLuint interp, GLenum swizzle) {
    const GLenum error = impl_->atiFragmentShader.sampleMap(
        dst, interp, swizzle, atiFragmentShaderLimits(impl_->capabilities.get()));
    if (error != GL_NO_ERROR) {
        pushError(error, "glSampleMapATI", impl_->atiFragmentShader.reason());
    }
}

void GLContext::fragmentOperationAti(bool alpha, int count, GLenum op, GLuint dst, GLuint dstMask,
                                     GLuint dstMod, const GLuint* arguments) {
    atifs::Argument args[3];
    for (int i = 0; i < count && i < 3; ++i) {
        args[i].source = arguments[i * 3];
        args[i].replicate = arguments[i * 3 + 1];
        args[i].modifiers = arguments[i * 3 + 2];
    }
    const GLenum error = alpha
        ? impl_->atiFragmentShader.alphaOperation(count, op, dst, dstMod, args)
        : impl_->atiFragmentShader.colorOperation(count, op, dst, dstMask, dstMod, args);
    if (error != GL_NO_ERROR) {
        pushError(error, alpha ? "glAlphaFragmentOpATI" : "glColorFragmentOpATI",
                  impl_->atiFragmentShader.reason());
    }
}

void GLContext::setFragmentShaderConstantAti(GLuint dst, const GLfloat* value) {
    const GLenum error = impl_->atiFragmentShader.setConstant(dst, value);
    if (error != GL_NO_ERROR) {
        pushError(error, "glSetFragmentShaderConstantATI", impl_->atiFragmentShader.reason());
    }
}

// FRAGMENT_SHADER_ATI (New State: the enable, initially false) and the
// queries the text keeps for compatibility with their fixed values (its
// Deprecated Functionality section), for the Get commands. False for any
// other pname and while the extension is not available.
bool GLContext::queryAtiFragmentShaderState(GLenum pname, GLdouble* values, int& count) {
    if (!extensions::atiFragmentShaderAvailable()) {
        return false;
    }
    count = 1;
    switch (pname) {
        case GL_FRAGMENT_SHADER_ATI:
            values[0] = impl_->state->isEnabled(GL_FRAGMENT_SHADER_ATI) ? 1.0 : 0.0;
            return true;
        case GL_NUM_FRAGMENT_REGISTERS_ATI:
            values[0] = atifs::kRegisters;
            return true;
        case GL_NUM_FRAGMENT_CONSTANTS_ATI:
            values[0] = atifs::kConstants;
            return true;
        case GL_NUM_PASSES_ATI:
            values[0] = atifs::kPasses;
            return true;
        case GL_NUM_INSTRUCTIONS_PER_PASS_ATI:
            values[0] = atifs::kPairsPerPass;
            return true;
        case GL_NUM_INSTRUCTIONS_TOTAL_ATI:
            values[0] = atifs::kPairsPerPass * atifs::kPasses;
            return true;
        case GL_NUM_INPUT_INTERPOLATOR_COMPONENTS_ATI:
        case GL_NUM_LOOPBACK_COMPONENTS_ATI:
            values[0] = 3.0;
            return true;
        case GL_COLOR_ALPHA_PAIRING_ATI:
            values[0] = 1.0;
            return true;
        default:
            return false;
    }
}
