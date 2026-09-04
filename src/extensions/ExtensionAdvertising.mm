#include "ExtensionAdvertising.h"

namespace appgl::extensions {
namespace {

ExtensionAdvertisingState resolveAdvertisingFlag(const char* extensionName,
                                                  const char* canonicalFlagName,
                                                  const char* environmentVariable,
                                                  bool buildDefault = false) {
    return {
        extensionName,
        canonicalFlagName,
        environmentVariable,
        feature_flags::resolveBooleanFlag(
            canonicalFlagName,
            {},
            {environmentVariable},
            buildDefault),
    };
}

}  // namespace

const ExtensionAdvertisingSnapshot& extensionAdvertisingSnapshot() {
    static const ExtensionAdvertisingSnapshot snapshot = {{
        resolveAdvertisingFlag(
            "GL_ARB_viewport_array",
            "advertise-arb-viewport-array",
            "APPGL_ADVERTISE_ARB_VIEWPORT_ARRAY"),
        resolveAdvertisingFlag(
            "GL_ARB_blend_func_extended",
            "advertise-arb-blend-func-extended",
            "APPGL_ADVERTISE_ARB_BLEND_FUNC_EXTENDED"),
        resolveAdvertisingFlag(
            "GL_ARB_clear_texture",
            "advertise-arb-clear-texture",
            "APPGL_ADVERTISE_ARB_CLEAR_TEXTURE"),
        resolveAdvertisingFlag(
            "GL_ARB_sync",
            "advertise-arb-sync",
            "APPGL_ADVERTISE_ARB_SYNC"),
        resolveAdvertisingFlag(
            "GL_ARB_texture_multisample",
            "advertise-arb-texture-multisample",
            "APPGL_ADVERTISE_ARB_TEXTURE_MULTISAMPLE"),
        resolveAdvertisingFlag(
            "GL_ARB_texture_rectangle",
            "advertise-arb-texture-rectangle",
            "APPGL_ADVERTISE_ARB_TEXTURE_RECTANGLE"),
        resolveAdvertisingFlag(
            "GL_ARB_framebuffer_sRGB",
            "advertise-arb-framebuffer-srgb",
            "APPGL_ADVERTISE_ARB_FRAMEBUFFER_SRGB"),
        resolveAdvertisingFlag(
            "GL_EXT_texture_array",
            "advertise-ext-texture-array",
            "APPGL_ADVERTISE_EXT_TEXTURE_ARRAY"),
        resolveAdvertisingFlag(
            "GL_ARB_copy_image",
            "advertise-arb-copy-image",
            "APPGL_ADVERTISE_ARB_COPY_IMAGE"),
        resolveAdvertisingFlag(
            "GL_ARB_texture_rg",
            "advertise-arb-texture-rg",
            "APPGL_ADVERTISE_ARB_TEXTURE_RG"),
        // Default TRUE: the SPIR-V intake (glShaderBinary +
        // glSpecializeShader + the default-block repack at link) is
        // implemented; the flag keeps de-advertisement measurable.
        resolveAdvertisingFlag(
            "GL_ARB_gl_spirv",
            "advertise-arb-gl-spirv",
            "APPGL_ADVERTISE_ARB_GL_SPIRV",
            true),
        resolveAdvertisingFlag(
            "GL_ARB_direct_state_access",
            "advertise-arb-direct-state-access",
            "APPGL_ADVERTISE_ARB_DIRECT_STATE_ACCESS"),
        // Default TRUE: GL_EXT_direct_state_access used to live in
        // kBaseExtensions unconditionally. Moving it here keeps the default
        // advertisement byte-identical while making de-advertisement
        // measurable from a launch flag.
        resolveAdvertisingFlag(
            "GL_EXT_direct_state_access",
            "advertise-ext-direct-state-access",
            "APPGL_ADVERTISE_EXT_DIRECT_STATE_ACCESS",
            true),
        // Default TRUE: compute dispatch (direct and indirect), shared
        // memory, barriers and the GL_COMPUTE_WORK_GROUP_SIZE query are
        // implemented and exercised by the conformance suite's core-profile
        // compute groups; the flag keeps de-advertisement measurable on the
        // same binary. Advertising the name lets the suite's ARB-style
        // kernels (`#version 420 core` + `#extension GL_ARB_compute_shader`)
        // run where they used to skip, and admits the sub-4.20 compute
        // shaders the compat rewriter now raises to the 4.20 floor.
        resolveAdvertisingFlag(
            "GL_ARB_compute_shader",
            "advertise-arb-compute-shader",
            "APPGL_ADVERTISE_ARB_COMPUTE_SHADER",
            false),
        // Image load/store (glBindImageTexture, glMemoryBarrier, image
        // atomics, the multisample storage-image sidecar) and imageSize()
        // are implemented and exercised by the conformance suite through
        // `#extension ... : require`. Default FALSE here so this commit
        // advertises byte-for-byte what it did before; the flags exist now
        // so the sidecar's array-length refusal can be reached end-to-end
        // by a focused run with the variable set. The advertisement commit
        // flips the defaults.
        resolveAdvertisingFlag(
            "GL_ARB_shader_image_load_store",
            "advertise-arb-shader-image-load-store",
            "APPGL_ADVERTISE_ARB_SHADER_IMAGE_LOAD_STORE",
            false),
        resolveAdvertisingFlag(
            "GL_ARB_shader_image_size",
            "advertise-arb-shader-image-size",
            "APPGL_ADVERTISE_ARB_SHADER_IMAGE_SIZE",
            false),
    }};
    return snapshot;
}

}  // namespace appgl::extensions
