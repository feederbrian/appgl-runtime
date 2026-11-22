// GL_AMD_framebuffer_multisample_advanced with the standard modes only:
// RenderbufferStorageMultisampleAdvancedAMD and
// NamedRenderbufferStorageMultisampleAdvancedAMD, and the extension's
// implementation-dependent values for the Get commands.
//
// The extension separates a colour renderbuffer's samples from its storage
// samples and lets colour and depth-stencil sample counts differ, but
// requires no combination: "An implementation may only support a subset of
// the possible combinations of sample counts" (its additions to section
// 9.2.3.1). The supported modes here are the standard ones, {n, n, n} for
// every sample count n from 2 to MAX_SAMPLES; the device stores every power
// of two in that range (GLCapabilities finds MAX_SAMPLES as the last of the
// powers of two from 2 that it stores). So:
//  - NUM_SUPPORTED_MULTISAMPLE_MODES_AMD is the number of those counts and
//    SUPPORTED_MULTISAMPLE_MODES_AMD lists them in ascending order;
//    MAX_COLOR_FRAMEBUFFER_SAMPLES_AMD, MAX_COLOR_FRAMEBUFFER_STORAGE_-
//    SAMPLES_AMD and MAX_DEPTH_STENCIL_FRAMEBUFFER_SAMPLES_AMD are
//    MAX_SAMPLES, the largest mode's counts;
//  - a renderbuffer gets as many samples as a request of RenderbufferStorage-
//    Multisample would give, and as many storage samples as samples: a count
//    the text allows, as it requires at least the storage samples asked for
//    and no more than the samples, and for the sample count allocated the
//    only storage count supported is that count. So a request of fewer
//    storage samples than samples is not an error: it is served by a standard
//    renderbuffer, which a framebuffer takes as core does;
//  - the errors are the extension's: INVALID_ENUM for a target other than
//    RENDERBUFFER, INVALID_OPERATION for a name that is not a renderbuffer,
//    INVALID_VALUE for a negative argument, INVALID_OPERATION for more storage
//    samples than samples, for a colour format with more samples or storage
//    samples than its limits, and for a depth or stencil format with more
//    samples than the format takes or with storage samples other than its
//    samples; and the errors of section 9.2.4 the extension keeps (an
//    internal format that is not renderable, INVALID_ENUM; a size over
//    MAX_RENDERBUFFER_SIZE, INVALID_VALUE).
// RenderbufferStorageMultisample and RenderbufferStorage are, by the
// extension, these commands with storage samples equal to samples; their
// behaviour is unchanged, as every renderable format takes MAX_SAMPLES here
// (MAX_INTEGER_SAMPLES is MAX_SAMPLES).
//
// While extensions::amdFramebufferMultisampleAdvancedRequested() is false
// appglGetProcAddress resolves neither command, each returns at once if
// called through its exported symbol, and multisampleAdvancedValues answers
// no name.

#include "AppGLRuntime.h"

#include "../context/GLContext.h"
#include "../context/GLContextTextureHelpers.h"
#include "../extensions/ExtensionAdvertising.h"
#include "../objects/GLObjectStore.h"

namespace appgl::impl {
namespace {

GLContext* multisampleAdvancedContext() {
    if (!extensions::amdFramebufferMultisampleAdvancedRequested()) {
        return nullptr;
    }
    return Runtime::shared().currentContext();
}

GLint64 maxSamplesOf(GLContext* context) {
    GLint maxSamples = 0;
    (void)context->queryInteger(GL_MAX_SAMPLES, &maxSamples);
    return maxSamples;
}

// The checks the extension gives both commands, after the target or the
// name (its Errors section, the order of section 2.3.1 leaving the choice of
// one applicable error to the implementation).
bool acceptsAdvancedStorage(GLContext* context,
                            const char* command,
                            GLsizei samples,
                            GLsizei storageSamples,
                            GLenum internalformat,
                            GLsizei width,
                            GLsizei height) {
    if (samples < 0 || storageSamples < 0 || width < 0 || height < 0) {
        context->pushError(GL_INVALID_VALUE, command,
                           "samples, storageSamples, width and height must be non-negative");
        return false;
    }
    if (!GLContext::acceptsRenderbufferFormat(internalformat)) {
        context->pushError(GL_INVALID_ENUM, command,
                           "internal format is not color-, depth- or stencil-renderable");
        return false;
    }
    if (storageSamples > samples) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "storageSamples is greater than samples");
        return false;
    }
    const GLint64 maxSamples = maxSamplesOf(context);
    const bool depthOrStencil = isDepthFormat(internalformat) || isStencilFormat(internalformat);
    if (!depthOrStencil) {
        // MAX_COLOR_FRAMEBUFFER_SAMPLES_AMD and its storage twin are both
        // MAX_SAMPLES.
        if (samples > maxSamples || storageSamples > maxSamples) {
            context->pushError(GL_INVALID_OPERATION, command,
                               "samples or storageSamples is greater than the colour limits");
            return false;
        }
        return true;
    }
    // A depth or stencil format takes MAX_SAMPLES samples here, the value
    // GetInternalformativ gives every renderable format.
    if (samples > maxSamples) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "samples is greater than the format takes");
        return false;
    }
    if (storageSamples != samples) {
        context->pushError(GL_INVALID_OPERATION, command,
                           "a depth or stencil format has storageSamples equal to samples");
        return false;
    }
    return true;
}

}  // namespace

void APIENTRY glRenderbufferStorageMultisampleAdvancedAMD(GLenum target,
                                                          GLsizei samples,
                                                          GLsizei storageSamples,
                                                          GLenum internalformat,
                                                          GLsizei width,
                                                          GLsizei height) {
    GLContext* context = multisampleAdvancedContext();
    if (context == nullptr) {
        return;
    }
    constexpr const char* kCommand = "glRenderbufferStorageMultisampleAdvancedAMD";
    if (target != GL_RENDERBUFFER) {
        context->pushError(GL_INVALID_ENUM, kCommand, "target must be GL_RENDERBUFFER");
        return;
    }
    if (!acceptsAdvancedStorage(context, kCommand, samples, storageSamples, internalformat,
                                width, height)) {
        return;
    }
    // The storage is RenderbufferStorageMultisample's for the same samples,
    // its storage samples being its samples.
    (void)context->renderbufferStorage(target, internalformat, width, height, samples);
}

void APIENTRY glNamedRenderbufferStorageMultisampleAdvancedAMD(GLuint renderbuffer,
                                                               GLsizei samples,
                                                               GLsizei storageSamples,
                                                               GLenum internalformat,
                                                               GLsizei width,
                                                               GLsizei height) {
    GLContext* context = multisampleAdvancedContext();
    if (context == nullptr) {
        return;
    }
    constexpr const char* kCommand = "glNamedRenderbufferStorageMultisampleAdvancedAMD";
    if (context->objects().renderbuffers().get(renderbuffer) == nullptr) {
        context->pushError(GL_INVALID_OPERATION, kCommand,
                           "renderbuffer is not the name of an existing renderbuffer object");
        return;
    }
    if (!acceptsAdvancedStorage(context, kCommand, samples, storageSamples, internalformat,
                                width, height)) {
        return;
    }
    (void)context->namedRenderbufferStorageMultisample(renderbuffer, samples, internalformat,
                                                       width, height);
}

int multisampleAdvancedValues(GLContext* context,
                              GLenum pname,
                              GLint64 values[kMultisampleAdvancedMaxValues]) {
    switch (pname) {
        case GL_MAX_COLOR_FRAMEBUFFER_SAMPLES_AMD:
        case GL_MAX_COLOR_FRAMEBUFFER_STORAGE_SAMPLES_AMD:
        case GL_MAX_DEPTH_STENCIL_FRAMEBUFFER_SAMPLES_AMD:
        case GL_NUM_SUPPORTED_MULTISAMPLE_MODES_AMD:
        case GL_SUPPORTED_MULTISAMPLE_MODES_AMD:
            break;
        default:
            return 0;
    }
    if (context == nullptr || !extensions::amdFramebufferMultisampleAdvancedRequested()) {
        return 0;
    }
    const GLint64 maxSamples = maxSamplesOf(context);
    int modes = 0;
    GLint64 counts[kMultisampleAdvancedMaxValues / 3] = {};
    for (GLint64 n = 2; n <= maxSamples && modes < kMultisampleAdvancedMaxValues / 3; n *= 2) {
        counts[modes++] = n;
    }
    switch (pname) {
        case GL_MAX_COLOR_FRAMEBUFFER_SAMPLES_AMD:
        case GL_MAX_COLOR_FRAMEBUFFER_STORAGE_SAMPLES_AMD:
        case GL_MAX_DEPTH_STENCIL_FRAMEBUFFER_SAMPLES_AMD:
            values[0] = modes > 0 ? counts[modes - 1] : 0;
            return 1;
        case GL_NUM_SUPPORTED_MULTISAMPLE_MODES_AMD:
            values[0] = modes;
            return 1;
        default:
            break;
    }
    // SUPPORTED_MULTISAMPLE_MODES_AMD: {color samples, color storage
    // samples, depth and stencil samples} for each mode. A query of it with
    // no mode writes nothing, as the array has no element; the name is
    // still known, so it is answered and not refused.
    for (int i = 0; i < modes; ++i) {
        values[3 * i + 0] = counts[i];
        values[3 * i + 1] = counts[i];
        values[3 * i + 2] = counts[i];
    }
    return modes > 0 ? 3 * modes : -1;
}

}  // namespace appgl::impl
