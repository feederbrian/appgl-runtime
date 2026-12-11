#include "ExtensionAdvertising.h"

#include "../runtime/AppGLProfile.h"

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

// A name advertised by default: a flag that switches it off removes it
// from the extension string and from the shading language, where its
// directive is then refused and its macro undefined.
ExtensionAdvertisingState resolveDefaultOnAdvertisingFlag(const char* extensionName,
                                                          const char* canonicalFlagName,
                                                          const char* environmentVariable) {
    ExtensionAdvertisingState state = resolveAdvertisingFlag(
        extensionName, canonicalFlagName, environmentVariable, true);
    state.absentFromShadersWhileOff = true;
    return state;
}

}  // namespace

const ExtensionAdvertisingSnapshot& extensionAdvertisingSnapshot() {
    static const ExtensionAdvertisingSnapshot snapshot = {{
        // Default TRUE, the ten names below: each is implemented over core
        // state of GL 4.6 (viewport arrays, dual-source blending, texture
        // clears, sync objects, multisample textures, rectangle textures,
        // sRGB framebuffers, array textures, image copies and the RG
        // formats). Each flag set to false removes its name from the
        // extension string and from shaders.
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_viewport_array",
            "advertise-arb-viewport-array",
            "APPGL_ADVERTISE_ARB_VIEWPORT_ARRAY"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_blend_func_extended",
            "advertise-arb-blend-func-extended",
            "APPGL_ADVERTISE_ARB_BLEND_FUNC_EXTENDED"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_clear_texture",
            "advertise-arb-clear-texture",
            "APPGL_ADVERTISE_ARB_CLEAR_TEXTURE"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_sync",
            "advertise-arb-sync",
            "APPGL_ADVERTISE_ARB_SYNC"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_texture_multisample",
            "advertise-arb-texture-multisample",
            "APPGL_ADVERTISE_ARB_TEXTURE_MULTISAMPLE"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_texture_rectangle",
            "advertise-arb-texture-rectangle",
            "APPGL_ADVERTISE_ARB_TEXTURE_RECTANGLE"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_framebuffer_sRGB",
            "advertise-arb-framebuffer-srgb",
            "APPGL_ADVERTISE_ARB_FRAMEBUFFER_SRGB"),
        resolveDefaultOnAdvertisingFlag(
            "GL_EXT_texture_array",
            "advertise-ext-texture-array",
            "APPGL_ADVERTISE_EXT_TEXTURE_ARRAY"),
        resolveDefaultOnAdvertisingFlag(
            "GL_ARB_copy_image",
            "advertise-arb-copy-image",
            "APPGL_ADVERTISE_ARB_COPY_IMAGE"),
        resolveDefaultOnAdvertisingFlag(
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
        // Default TRUE since L04a: the DSA machinery ships and the flag had
        // never been turned on by any configuration.
        resolveAdvertisingFlag(
            "GL_ARB_direct_state_access",
            "advertise-arb-direct-state-access",
            "APPGL_ADVERTISE_ARB_DIRECT_STATE_ACCESS",
            true),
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
            true),
        // GL_ARB_compute_variable_group_size: a compute shader declares
        // local_size_variable (the shader front end), DispatchComputeGroupSizeARB
        // gives the workgroup size, which the kernel reads as its threadgroup
        // size, and DispatchCompute / DispatchComputeIndirect refuse such a
        // program. Default TRUE. While the gate is off the shading-language
        // directive stays honoured, as for every gated name. The flag keeps de-advertisement measurable on the
        // same binary.
        resolveAdvertisingFlag(
            "GL_ARB_compute_variable_group_size",
            "advertise-arb-compute-variable-group-size",
            "APPGL_ADVERTISE_ARB_COMPUTE_VARIABLE_GROUP_SIZE",
            true),
        // Default TRUE: image load/store (glBindImageTexture, glMemoryBarrier,
        // image atomics, the multisample storage-image sidecar) and imageSize()
        // are implemented and exercised by the conformance suite's image
        // groups; the flags keep de-advertisement measurable on the same
        // binary. The sidecar refuses a multisample array whose layer x sample
        // slice count exceeds Metal's array-length ceiling rather than clamp it.
        resolveAdvertisingFlag(
            "GL_ARB_shader_image_load_store",
            "advertise-arb-shader-image-load-store",
            "APPGL_ADVERTISE_ARB_SHADER_IMAGE_LOAD_STORE",
            true),
        resolveAdvertisingFlag(
            "GL_ARB_shader_image_size",
            "advertise-arb-shader-image-size",
            "APPGL_ADVERTISE_ARB_SHADER_IMAGE_SIZE",
            true),
        // Default TRUE: atomic counters are implemented end to end (the
        // ATOMIC_COUNTER_BUFFER binding point and its indexed queries,
        // glGetActiveAtomicCounterBufferiv, the program-interface buffer
        // resources, the compile- and link-time layout checks, and the
        // fragment, geometry and compute execution paths the conformance
        // suite's core-profile atomic-counter groups exercise). The shader
        // front end already injected both extension directives for every
        // atomic_uint user; advertising the names lets applications and
        // tests that gate on the strings reach that machinery. Sources
        // written against the extension below GLSL 4.20 are raised to the
        // 4.20 floor by the compat rewriter.
        resolveAdvertisingFlag(
            "GL_ARB_shader_atomic_counters",
            "advertise-arb-shader-atomic-counters",
            "APPGL_ADVERTISE_ARB_SHADER_ATOMIC_COUNTERS",
            true),
        // Default TRUE with the counters: the GLSL 4.60 forms of the
        // ARB_shader_atomic_counter_ops functions are lowered by the front
        // end; the ARB-suffixed forms are a known front-end gap recorded
        // against the piglit rows that use them.
        resolveAdvertisingFlag(
            "GL_ARB_shader_atomic_counter_ops",
            "advertise-arb-shader-atomic-counter-ops",
            "APPGL_ADVERTISE_ARB_SHADER_ATOMIC_COUNTER_OPS",
            true),
        // Default TRUE: the front end knows the extension's float16 types
        // and built-ins (its table registers them for desktop profiles from
        // GLSL 4.50), and the compat rewriter raises any source that enables
        // the extension below 4.50 to that floor, so the corpus written at
        // `#version 400` against the extension compiles. The flag keeps
        // de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_AMD_gpu_shader_half_float",
            "advertise-amd-gpu-shader-half-float",
            "APPGL_ADVERTISE_AMD_GPU_SHADER_HALF_FLOAT",
            true),
        // Default TRUE: pure advertisement. The extension only pins ULP
        // tolerances for the built-in functions, which this GPU meets; the
        // front end registers the name so `#extension` directives are
        // accepted and the macro is predefined. The flag keeps
        // de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_ARB_shader_precision",
            "advertise-arb-shader-precision",
            "APPGL_ADVERTISE_ARB_SHADER_PRECISION",
            true),
        // Default TRUE: min3/max3/mid3 are declared and lowered by the front
        // end (folded in constant expressions), evaluated by the CPU SPIR-V
        // interpreter for the emulated stages, and mirrored to the SPIR-V
        // extension list. The flag keeps de-advertisement measurable on the
        // same binary.
        resolveAdvertisingFlag(
            "GL_AMD_shader_trinary_minmax",
            "advertise-amd-shader-trinary-minmax",
            "APPGL_ADVERTISE_AMD_SHADER_TRINARY_MINMAX",
            true),
        // Default TRUE: the ARB-suffixed gradient entry points and the
        // shadow LOD forms are mapped onto the core texture family by the
        // compat rewriter under the extension's directive (shadow forms
        // through vec4-returning helpers); the front end already registers
        // the name. The flag keeps de-advertisement measurable on the same
        // binary.
        resolveAdvertisingFlag(
            "GL_ARB_shader_texture_lod",
            "advertise-arb-shader-texture-lod",
            "APPGL_ADVERTISE_ARB_SHADER_TEXTURE_LOD",
            true),
        // Default TRUE: the front end admits the GLSL 4.00 integer built-ins,
        // frexp/ldexp, the int->uint implicit conversion and the 4.00
        // overload rules at GLSL 1.30 under this name, and folds the pure
        // integer built-ins in constant expressions; the operations
        // themselves already translate for GLSL 4.00 sources. The flag keeps
        // de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_MESA_shader_integer_functions",
            "advertise-mesa-shader-integer-functions",
            "APPGL_ADVERTISE_MESA_SHADER_INTEGER_FUNCTIONS",
            true),
        // Default TRUE: the front end admits the conservative-depth layouts
        // and the gl_FragDepth redeclaration from GLSL 1.30 under this name,
        // exactly as under GL_ARB_conservative_depth; the depth layouts are
        // hints and need no runtime work. The flag keeps de-advertisement
        // measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_AMD_conservative_depth",
            "advertise-amd-conservative-depth",
            "APPGL_ADVERTISE_AMD_CONSERVATIVE_DEPTH",
            true),
        // Default TRUE: pure advertisement of the GLSL 1.10-era name for
        // multiple colour outputs (gl_FragData[], glDrawBuffers), which the
        // implementation has always provided; the front end lacks the name
        // and the preamble machinery defines its macro and accepts its
        // directives. The flag keeps de-advertisement measurable on the same
        // binary.
        resolveAdvertisingFlag(
            "GL_ARB_draw_buffers",
            "advertise-arb-draw-buffers",
            "APPGL_ADVERTISE_ARB_DRAW_BUFFERS",
            true),
        // Default TRUE: the front end declares the fragment-stage gl_Layer and
        // gl_ViewportIndex inputs from GLSL 1.50 under this name (core from
        // 4.30); the translator maps them to Metal's render-target and
        // viewport array indices. The flag keeps de-advertisement measurable
        // on the same binary.
        resolveAdvertisingFlag(
            "GL_ARB_fragment_layer_viewport",
            "advertise-arb-fragment-layer-viewport",
            "APPGL_ADVERTISE_ARB_FRAGMENT_LAYER_VIEWPORT",
            true),
        // Default TRUE: the front end registers the name and admits every
        // enhanced-layouts feature (component, block-member locations and
        // offsets, xfb qualifiers, compile-time-constant layout ids) at
        // GLSL 4.40 or under the extension; the linker and the translator
        // already consume the qualifiers for 4.40+ sources. The flag keeps
        // de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_ARB_enhanced_layouts",
            "advertise-arb-enhanced-layouts",
            "APPGL_ADVERTISE_ARB_ENHANCED_LAYOUTS",
            true),
        // Default TRUE: the six named-string entry points, the per-context
        // tree and the translator's includer implement the extension; the
        // front end already registers the name and handles #include. The
        // flag keeps de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_ARB_shading_language_include",
            "advertise-arb-shading-language-include",
            "APPGL_ADVERTISE_ARB_SHADING_LANGUAGE_INCLUDE",
            true),
        // Default TRUE: the bit-encoding functions are core from GLSL 3.30 and the
        // front end registers the name; the string alone was missing.
        resolveAdvertisingFlag(
            "GL_ARB_shader_bit_encoding",
            "advertise-arb-shader-bit-encoding",
            "APPGL_ADVERTISE_ARB_SHADER_BIT_ENCODING",
            true),
        // Default TRUE: gl_CullDistance is translated (the name sat on the honoured-
        // unadvertised list until now); advertising retires the refusal rows.
        resolveAdvertisingFlag(
            "GL_ARB_cull_distance",
            "advertise-arb-cull-distance",
            "APPGL_ADVERTISE_ARB_CULL_DISTANCE",
            true),
        // Default TRUE: the fragment-coordinate layout qualifiers are translated (the
        // name sat on the honoured-unadvertised list until now).
        resolveAdvertisingFlag(
            "GL_ARB_fragment_coord_conventions",
            "advertise-arb-fragment-coord-conventions",
            "APPGL_ADVERTISE_ARB_FRAGMENT_COORD_CONVENTIONS",
            true),
        // Default TRUE: the sRGB formats are core from GL 2.1; the legacy sLuminance
        // and compressed sRGB S3TC enums are known holes, declared by row.
        resolveAdvertisingFlag(
            "GL_EXT_texture_sRGB",
            "advertise-ext-texture-srgb",
            "APPGL_ADVERTISE_EXT_TEXTURE_SRGB",
            true),
        // Default TRUE: cube maps are core from GL 1.3; two per-face bookkeeping
        // defects are known and declared by row.
        resolveAdvertisingFlag(
            "GL_ARB_texture_cube_map",
            "advertise-arb-texture-cube-map",
            "APPGL_ADVERTISE_ARB_TEXTURE_CUBE_MAP",
            true),
        // Default TRUE: the fine/coarse derivative functions are core from GLSL 4.50
        // and the front end registers the name; Metal computes one derivative.
        resolveAdvertisingFlag(
            "GL_ARB_derivative_control",
            "advertise-arb-derivative-control",
            "APPGL_ADVERTISE_ARB_DERIVATIVE_CONTROL",
            true),
        // Default TRUE: the front end registers the name, makes `demote` a
        // fragment-stage statement while the extension is enabled and
        // declares helperInvocationEXT(); the translator lowers demote to
        // discard_fragment() and the query to a flag that every demote and
        // discard sets. The flag keeps de-advertisement measurable on the
        // same binary.
        resolveAdvertisingFlag(
            "GL_EXT_demote_to_helper_invocation",
            "advertise-ext-demote-to-helper-invocation",
            "APPGL_ADVERTISE_EXT_DEMOTE_TO_HELPER_INVOCATION",
            true),
        // Default TRUE: GetInternalformativ and its 64-bit form are implemented; the
        // per-pname answers are measured by the rows.
        resolveAdvertisingFlag(
            "GL_ARB_internalformat_query2",
            "advertise-arb-internalformat-query2",
            "APPGL_ADVERTISE_ARB_INTERNALFORMAT_QUERY2",
            true),
        // Default TRUE: the indexed query and stream draw entry points ship; multi-
        // stream geometry output is measured by the rows.
        resolveAdvertisingFlag(
            "GL_ARB_transform_feedback3",
            "advertise-arb-transform-feedback3",
            "APPGL_ADVERTISE_ARB_TRANSFORM_FEEDBACK3",
            true),
        // Default TRUE: the signed-normalised formats are core from GL 3.1.
        resolveAdvertisingFlag(
            "GL_EXT_texture_snorm",
            "advertise-ext-texture-snorm",
            "APPGL_ADVERTISE_EXT_TEXTURE_SNORM",
            true),
        // Default TRUE: DrawArraysIndirect / DrawElementsIndirect are core from 4.0.
        resolveAdvertisingFlag(
            "GL_ARB_draw_indirect",
            "advertise-arb-draw-indirect",
            "APPGL_ADVERTISE_ARB_DRAW_INDIRECT",
            true),
        // Default TRUE: ETC2/EAC formats, PRIMITIVE_RESTART_FIXED_INDEX and the
        // conservative occlusion query are core from 4.3.
        resolveAdvertisingFlag(
            "GL_ARB_ES3_compatibility",
            "advertise-arb-es3-compatibility",
            "APPGL_ADVERTISE_ARB_ES3_COMPATIBILITY",
            true),
        // Default TRUE: R11F_G11F_B10F is core from GL 3.0.
        resolveAdvertisingFlag(
            "GL_EXT_packed_float",
            "advertise-ext-packed-float",
            "APPGL_ADVERTISE_EXT_PACKED_FLOAT",
            true),
        // Default TRUE: buffer textures are core from GL 3.1.
        resolveAdvertisingFlag(
            "GL_ARB_texture_buffer_object",
            "advertise-arb-texture-buffer-object",
            "APPGL_ADVERTISE_ARB_TEXTURE_BUFFER_OBJECT",
            true),
        // Default TRUE: pixel pack/unpack buffers are core from GL 2.1.
        resolveAdvertisingFlag(
            "GL_ARB_pixel_buffer_object",
            "advertise-arb-pixel-buffer-object",
            "APPGL_ADVERTISE_ARB_PIXEL_BUFFER_OBJECT",
            true),
        // Default TRUE: ReleaseShaderCompiler, ShaderBinary, GetShaderPrecisionFormat
        // and RGB565 are core from 4.1.
        resolveAdvertisingFlag(
            "GL_ARB_ES2_compatibility",
            "advertise-arb-es2-compatibility",
            "APPGL_ADVERTISE_ARB_ES2_COMPATIBILITY",
            true),
        // Default TRUE: GetProgramBinary and ProgramBinary are core from 4.1
        // and one program binary format is published (section 7.5).
        resolveAdvertisingFlag(
            "GL_ARB_get_program_binary",
            "advertise-arb-get-program-binary",
            "APPGL_ADVERTISE_ARB_GET_PROGRAM_BINARY",
            true),
        // Default TRUE: ProvokingVertex is core from GL 3.2.
        resolveAdvertisingFlag(
            "GL_EXT_provoking_vertex",
            "advertise-ext-provoking-vertex",
            "APPGL_ADVERTISE_EXT_PROVOKING_VERTEX",
            true),
        // Default TRUE: DEPTH_STENCIL_TEXTURE_MODE is core from 4.3.
        resolveAdvertisingFlag(
            "GL_ARB_stencil_texturing",
            "advertise-arb-stencil-texturing",
            "APPGL_ADVERTISE_ARB_STENCIL_TEXTURING",
            true),
        // Default TRUE: ClearBufferData / ClearBufferSubData are core from 4.3.
        resolveAdvertisingFlag(
            "GL_ARB_clear_buffer_object",
            "advertise-arb-clear-buffer-object",
            "APPGL_ADVERTISE_ARB_CLEAR_BUFFER_OBJECT",
            true),
        // Default TRUE: MinSampleShading and SAMPLE_SHADING ship and the fragment
        // preamble already enables the name; the multisample rows measure the rest.
        resolveAdvertisingFlag(
            "GL_ARB_sample_shading",
            "advertise-arb-sample-shading",
            "APPGL_ADVERTISE_ARB_SAMPLE_SHADING",
            true),
        // Default TRUE: the front end registers the name and the group-vote
        // operations reach Metal's SIMD-group any/all.
        resolveAdvertisingFlag(
            "GL_ARB_shader_group_vote",
            "advertise-arb-shader-group-vote",
            "APPGL_ADVERTISE_ARB_SHADER_GROUP_VOTE",
            true),
        // Default TRUE: the front end declares the ballot built-ins from GLSL
        // 1.50 under the extension; the translated fragment and compute stages
        // lower them to Metal SIMD-group functions, and the interpreted stages
        // and vertex functions run each invocation as the one active
        // invocation of its sub-group (subgroupOperationsInEveryStage). With
        // APPGL_SUBGROUP_ALL_STAGES=0 a vertex function that reads
        // gl_SubGroupInvocationARB, gl_SubGroupSizeARB or a gl_SubGroup*MaskARB
        // does not translate: Metal vertex functions have no SIMD-group lane
        // attributes.
        resolveAdvertisingFlag(
            "GL_ARB_shader_ballot",
            "advertise-arb-shader-ballot",
            "APPGL_ADVERTISE_ARB_SHADER_BALLOT",
            true),
        // Default TRUE: the sub-group queries answer from the capability table
        // and the shading-language names of the supported features
        // (kSubgroupFeatures) are honoured while this name is advertised.
        resolveAdvertisingFlag(
            "GL_KHR_shader_subgroup",
            "advertise-khr-shader-subgroup",
            "APPGL_ADVERTISE_KHR_SHADER_SUBGROUP",
            true),
        // Default TRUE: the front end registers the name; the interlock reaches
        // Metal's raster order groups.
        resolveAdvertisingFlag(
            "GL_ARB_fragment_shader_interlock",
            "advertise-arb-fragment-shader-interlock",
            "APPGL_ADVERTISE_ARB_FRAGMENT_SHADER_INTERLOCK",
            true),
        // Default TRUE: the front end registers the name; the fragment stencil
        // reference reaches Metal's [[stencil]] output.
        resolveAdvertisingFlag(
            "GL_ARB_shader_stencil_export",
            "advertise-arb-shader-stencil-export",
            "APPGL_ADVERTISE_ARB_SHADER_STENCIL_EXPORT",
            true),
        // Default TRUE: the NV entry points alias the core conditional render.
        resolveAdvertisingFlag(
            "GL_NV_conditional_render",
            "advertise-nv-conditional-render",
            "APPGL_ADVERTISE_NV_CONDITIONAL_RENDER",
            true),
        // Default TRUE: ClampColor and CLAMP_READ_COLOR ship; float clamping
        // semantics are measured by the rows.
        resolveAdvertisingFlag(
            "GL_ARB_color_buffer_float",
            "advertise-arb-color-buffer-float",
            "APPGL_ADVERTISE_ARB_COLOR_BUFFER_FLOAT",
            true),
        // Default TRUE: TexStorage2DMultisample / 3D are core from 4.3.
        resolveAdvertisingFlag(
            "GL_ARB_texture_storage_multisample",
            "advertise-arb-texture-storage-multisample",
            "APPGL_ADVERTISE_ARB_TEXTURE_STORAGE_MULTISAMPLE",
            true),
        // Default TRUE: GetTextureSubImage and its compressed form are core from 4.5.
        resolveAdvertisingFlag(
            "GL_ARB_get_texture_sub_image",
            "advertise-arb-get-texture-sub-image",
            "APPGL_ADVERTISE_ARB_GET_TEXTURE_SUB_IMAGE",
            true),
        // Default TRUE: the overflow query targets are core from 4.6.
        resolveAdvertisingFlag(
            "GL_ARB_transform_feedback_overflow_query",
            "advertise-arb-transform-feedback-overflow-query",
            "APPGL_ADVERTISE_ARB_TRANSFORM_FEEDBACK_OVERFLOW_QUERY",
            true),
        // Default TRUE: the front end declares gl_Layer / gl_ViewportIndex for the
        // vertex and tessellation stages under this name; the translation is measured.
        resolveAdvertisingFlag(
            "GL_ARB_shader_viewport_layer_array",
            "advertise-arb-shader-viewport-layer-array",
            "APPGL_ADVERTISE_ARB_SHADER_VIEWPORT_LAYER_ARRAY",
            true),
        // Default TRUE: the front end binds the extension's built-ins under this
        // name; a program whose vertex shader writes gl_ViewportMask[] as its
        // last vertex processing stage is drawn into each viewport the mask
        // selects (vertexMslWithViewportBroadcast), and the forms no route
        // draws are refused at link by name (viewportArray2Use).
        resolveAdvertisingFlag(
            "GL_NV_viewport_array2",
            "advertise-nv-viewport-array2",
            "APPGL_ADVERTISE_NV_VIEWPORT_ARRAY2",
            true),
        // Default TRUE: the EXT entry point aliases the core buffer-texture path.
        resolveAdvertisingFlag(
            "GL_EXT_texture_buffer_object",
            "advertise-ext-texture-buffer-object",
            "APPGL_ADVERTISE_EXT_TEXTURE_BUFFER_OBJECT",
            true),
        // Default TRUE: STENCIL_INDEX8 textures are core from 4.4; the string
        // was withdrawn from the L04 batches until the stencil read-back
        // (glGetTexImage of a Stencil8 texture or of the stencil plane of a
        // packed depth-stencil texture) worked, which it does now.
        resolveAdvertisingFlag(
            "GL_ARB_texture_stencil8",
            "advertise-arb-texture-stencil8",
            "APPGL_ADVERTISE_ARB_TEXTURE_STENCIL8",
            true),
        resolveAdvertisingFlag(
            "GL_ARB_occlusion_query",
            "advertise-arb-occlusion-query",
            "APPGL_ADVERTISE_ARB_OCCLUSION_QUERY",
            true),
        resolveAdvertisingFlag(
            "GL_ARB_occlusion_query2",
            "advertise-arb-occlusion-query2",
            "APPGL_ADVERTISE_ARB_OCCLUSION_QUERY2",
            true),
        // Default TRUE: 64-bit integers compile from GLSL 1.40 on, the uniform
        // lane carries them (defaults and SPIR-V programs included), varyings
        // ride as 32-bit words where Metal refuses them, conversions to and
        // from emulated doubles are exact, and the emulated geometry and
        // tessellation stages interpret them in full.
        resolveAdvertisingFlag(
            "GL_ARB_gpu_shader_int64",
            "advertise-arb-gpu-shader-int64",
            "APPGL_ADVERTISE_ARB_GPU_SHADER_INT64",
            true),
        // Default TRUE: blending is enabled per draw buffer
        // (glEnableIndexedEXT / glDisableIndexedEXT / glIsEnabledIndexedEXT,
        // aliases of the indexed core commands) and colour write masks are
        // set per draw buffer (glColorMaskIndexedEXT); both reach the Metal
        // colour attachment of the same index, and glGetIntegerIndexedvEXT /
        // glGetBooleanIndexedvEXT return them; a framebuffer-object colour
        // clear takes the mask of the draw buffer it clears. Known holes:
        // fixed-function draws reach draw buffers 0 and 1 only, and a clear
        // of a cube-map face or of a legacy integer format (ALPHA,
        // LUMINANCE, LUMINANCE_ALPHA, INTENSITY) still writes every
        // component.
        resolveAdvertisingFlag(
            "GL_EXT_draw_buffers2",
            "advertise-ext-draw-buffers2",
            "APPGL_ADVERTISE_EXT_DRAW_BUFFERS2",
            true),
        // Default TRUE: blend functions and equations are set per draw buffer
        // (glBlendFunci / glBlendFuncSeparatei / glBlendEquationi /
        // glBlendEquationSeparatei, core from 4.0, and their ARB aliases) and
        // reach the Metal colour attachment of the same index; the indexed
        // getters return them. The same known holes apply.
        resolveAdvertisingFlag(
            "GL_ARB_draw_buffers_blend",
            "advertise-arb-draw-buffers-blend",
            "APPGL_ADVERTISE_ARB_DRAW_BUFFERS_BLEND",
            true),
        // Default TRUE: the MIN / MAX blend equations are core from GL 1.4 and
        // reach Metal's blend operations; glBlendEquationEXT is an exported
        // alias of glBlendEquation.
        resolveAdvertisingFlag(
            "GL_EXT_blend_minmax",
            "advertise-ext-blend-minmax",
            "APPGL_ADVERTISE_EXT_BLEND_MINMAX",
            true),
        // Default TRUE: 3D textures are core from GL 1.2; glTexImage3DEXT and
        // glTexSubImage3DEXT are exported aliases of the core commands.
        resolveAdvertisingFlag(
            "GL_EXT_texture3D",
            "advertise-ext-texture3d",
            "APPGL_ADVERTISE_EXT_TEXTURE3D",
            true),
        // Default TRUE: glPolygonOffsetClampEXT is an exported alias of the
        // core command (GL 4.6); the clamp reaches the depth-bias clamp.
        resolveAdvertisingFlag(
            "GL_EXT_polygon_offset_clamp",
            "advertise-ext-polygon-offset-clamp",
            "APPGL_ADVERTISE_EXT_POLYGON_OFFSET_CLAMP",
            true),
        // Default TRUE: the TIME_ELAPSED query and the 64-bit result getters
        // (glGetQueryObject[u]i64vEXT, exported aliases) are the ones
        // GL_ARB_timer_query advertises.
        resolveAdvertisingFlag(
            "GL_EXT_timer_query",
            "advertise-ext-timer-query",
            "APPGL_ADVERTISE_EXT_TIMER_QUERY",
            true),
        // Default FALSE: IMPLEMENTATION_COLOR_READ_FORMAT / _TYPE are answered
        // (core from GL 4.1 with the same tokens), but a desktop context does
        // not expose OES-suffixed names (the conformance suite rejects any
        // "OES" substring in GL_EXTENSIONS); the alias is offered on request.
        resolveAdvertisingFlag(
            "GL_OES_read_format",
            "advertise-oes-read-format",
            "APPGL_ADVERTISE_OES_READ_FORMAT",
            false),
        // Default: whatever the GL_ARB_copy_image flag above resolves to.
        // glCopyImageSubDataNV is the core image copy with the extension's
        // rule that the two internal formats be identical, so the NV name is
        // offered by default exactly where the ARB name is; setting this flag
        // still decides it alone.
        resolveAdvertisingFlag(
            "GL_NV_copy_image",
            "advertise-nv-copy-image",
            "APPGL_ADVERTISE_NV_COPY_IMAGE",
            feature_flags::isBooleanFlagEnabled(
                "advertise-arb-copy-image",
                {},
                {"APPGL_ADVERTISE_ARB_COPY_IMAGE"},
                true)),
        // Default TRUE: glTextureBarrierNV is an exported alias of the core
        // glTextureBarrier (GL 4.5).
        resolveAdvertisingFlag(
            "GL_NV_texture_barrier",
            "advertise-nv-texture-barrier",
            "APPGL_ADVERTISE_NV_TEXTURE_BARRIER",
            true),
        // Default TRUE: glLabelObjectEXT / glGetObjectLabelEXT label the
        // objects KHR_debug labels, with the EXT object-type tokens and the EXT
        // length and error rules.
        resolveAdvertisingFlag(
            "GL_EXT_debug_label",
            "advertise-ext-debug-label",
            "APPGL_ADVERTISE_EXT_DEBUG_LABEL",
            true),
        // Default TRUE: multiple colour outputs are core (GL 2.0);
        // glDrawBuffersATI is an exported alias of glDrawBuffers.
        resolveAdvertisingFlag(
            "GL_ATI_draw_buffers",
            "advertise-ati-draw-buffers",
            "APPGL_ADVERTISE_ATI_DRAW_BUFFERS",
            true),
        // Default TRUE: transform feedback objects (Gen/Bind/Is/Delete, the
        // bind-while-active and delete-while-active errors), Pause/Resume with
        // the PAUSED / ACTIVE queries, and DrawTransformFeedback are core from
        // 4.0 and implemented.
        resolveAdvertisingFlag(
            "GL_ARB_transform_feedback2",
            "advertise-arb-transform-feedback2",
            "APPGL_ADVERTISE_ARB_TRANSFORM_FEEDBACK2",
            true),
        // Default TRUE: DrawTransformFeedbackInstanced and its stream form are
        // core from 4.2.
        resolveAdvertisingFlag(
            "GL_ARB_transform_feedback_instanced",
            "advertise-arb-transform-feedback-instanced",
            "APPGL_ADVERTISE_ARB_TRANSFORM_FEEDBACK_INSTANCED",
            true),
        // Default TRUE: TexBufferRange and TextureBufferRange are core from
        // 4.3. The EXT_direct_state_access form, TextureBufferRangeEXT, is not
        // exported yet.
        resolveAdvertisingFlag(
            "GL_ARB_texture_buffer_range",
            "advertise-arb-texture-buffer-range",
            "APPGL_ADVERTISE_ARB_TEXTURE_BUFFER_RANGE",
            true),
        // Default TRUE: GetInternalformativ is core from 4.2; the query2
        // superset is already advertised above.
        resolveAdvertisingFlag(
            "GL_ARB_internalformat_query",
            "advertise-arb-internalformat-query",
            "APPGL_ADVERTISE_ARB_INTERNALFORMAT_QUERY",
            true),
        // Default TRUE: NUM_SPIR_V_EXTENSIONS and GetStringi(SPIR_V_EXTENSIONS)
        // are core from 4.6; the list follows the advertised GL names.
        resolveAdvertisingFlag(
            "GL_ARB_spirv_extensions",
            "advertise-arb-spirv-extensions",
            "APPGL_ADVERTISE_ARB_SPIRV_EXTENSIONS",
            true),
        // Default TRUE: packed 2_10_10_10 vertex arrays are core from 3.3.
        // VertexAttribP*ui[v] validate their type but do not yet set the
        // current attribute value, and the compatibility-profile packed
        // immediate forms (VertexP*, ColorP*, TexCoordP*, NormalP3ui, ...)
        // are no-ops; both are known holes, declared by row.
        resolveAdvertisingFlag(
            "GL_ARB_vertex_type_2_10_10_10_rev",
            "advertise-arb-vertex-type-2-10-10-10-rev",
            "APPGL_ADVERTISE_ARB_VERTEX_TYPE_2_10_10_10_REV",
            true),
        // Default TRUE: HALF_FLOAT vertex arrays are core from 3.0.
        resolveAdvertisingFlag(
            "GL_ARB_half_float_vertex",
            "advertise-arb-half-float-vertex",
            "APPGL_ADVERTISE_ARB_HALF_FLOAT_VERTEX",
            true),
        // GL_NV_half_float: the half-precision vertex, normal, colour,
        // texture coordinate, fog coordinate, secondary colour and generic
        // attribute commands convert and call the single-precision ones;
        // HALF_FLOAT_NV is HALF_FLOAT (core from 3.0) for vertex arrays and
        // pixel data. Default TRUE.
        // The flag keeps de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_NV_half_float",
            "advertise-nv-half-float",
            "APPGL_ADVERTISE_NV_HALF_FLOAT",
            true),
        // Default TRUE: MIN_MAP_BUFFER_ALIGNMENT (64) is core from 4.2 and the
        // pointers MapBuffer / MapBufferRange return honour it.
        resolveAdvertisingFlag(
            "GL_ARB_map_buffer_alignment",
            "advertise-arb-map-buffer-alignment",
            "APPGL_ADVERTISE_ARB_MAP_BUFFER_ALIGNMENT",
            true),
        // Default TRUE: query results, availability and NO_WAIT reads written
        // into the buffer bound to QUERY_BUFFER are core from 4.4.
        resolveAdvertisingFlag(
            "GL_ARB_query_buffer_object",
            "advertise-arb-query-buffer-object",
            "APPGL_ADVERTISE_ARB_QUERY_BUFFER_OBJECT",
            true),
        // Default TRUE: the compressed block pixel-storage parameters are core
        // from 4.2.
        resolveAdvertisingFlag(
            "GL_ARB_compressed_texture_pixel_storage",
            "advertise-arb-compressed-texture-pixel-storage",
            "APPGL_ADVERTISE_ARB_COMPRESSED_TEXTURE_PIXEL_STORAGE",
            true),
        // Default TRUE: the six Invalidate* entry points are core from 4.3 and
        // are accepted as hints.
        resolveAdvertisingFlag(
            "GL_ARB_invalidate_subdata",
            "advertise-arb-invalidate-subdata",
            "APPGL_ADVERTISE_ARB_INVALIDATE_SUBDATA",
            true),
        // Default TRUE: glObjectPurgeableAPPLE, glObjectUnpurgeableAPPLE and
        // glGetObjectParameterivAPPLE keep the PURGEABLE_APPLE state of
        // texture, buffer and renderbuffer objects; the storage is kept.
        resolveAdvertisingFlag(
            "GL_APPLE_object_purgeable",
            "advertise-apple-object-purgeable",
            "APPGL_ADVERTISE_APPLE_OBJECT_PURGEABLE",
            true),
        // GL_AMD_pinned_memory: BufferData with the
        // EXTERNAL_VIRTUAL_MEMORY_BUFFER_AMD target makes the application's
        // page-aligned memory the buffer's data store, which the GPU reads and
        // writes in place. Default TRUE.
        // The flag keeps de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_AMD_pinned_memory",
            "advertise-amd-pinned-memory",
            "APPGL_ADVERTISE_AMD_PINNED_MEMORY",
            true),
        // Default TRUE: ProvokingVertex is core from 3.2; the EXT name for the
        // same entry point is already advertised.
        resolveAdvertisingFlag(
            "GL_ARB_provoking_vertex",
            "advertise-arb-provoking-vertex",
            "APPGL_ADVERTISE_ARB_PROVOKING_VERTEX",
            true),
        // Default TRUE: a framebuffer object without attachments is complete
        // when its default width and height are both non-zero, and a draw
        // into it rasterizes at its default width, height, layer count and
        // sample count on every translated route (GL 4.3 core, 4.6 sections
        // 9.2.1 and 9.4.2); FramebufferParameteri, GetFramebufferParameteriv,
        // their named and EXT_direct_state_access forms and the
        // MAX_FRAMEBUFFER_* limits are implemented. Known holes: a
        // fixed-function draw of the compatibility profile, and the opt-in
        // Metal tessellation and mesh routes, still draw such a framebuffer
        // into the default framebuffer, as does a draw into an incomplete
        // one.
        resolveAdvertisingFlag(
            "GL_ARB_framebuffer_no_attachments",
            "advertise-arb-framebuffer-no-attachments",
            "APPGL_ADVERTISE_ARB_FRAMEBUFFER_NO_ATTACHMENTS",
            true),
        // Default TRUE: texture4() is declared by the front end under this
        // name and lowers to the component-0 gather textureGather already
        // uses: the four base-level texels of the bilinear footprint. The
        // flag keeps de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_AMD_texture_texture4",
            "advertise-amd-texture-texture4",
            "APPGL_ADVERTISE_AMD_TEXTURE_TEXTURE4",
            true),
        // Default TRUE: an image declared without a format qualifier is
        // loaded through the image unit's bound format, which is how every
        // storage image is bound; the front end registers the name and
        // admits such declarations under it. The flag keeps
        // de-advertisement measurable on the same binary.
        resolveAdvertisingFlag(
            "GL_EXT_shader_image_load_formatted",
            "advertise-ext-shader-image-load-formatted",
            "APPGL_ADVERTISE_EXT_SHADER_IMAGE_LOAD_FORMATTED",
            true),
        // Default TRUE: countLeadingZeros, countTrailingZeros,
        // absoluteDifference, addSaturate, subtractSaturate, average,
        // averageRounded and multiply32x16 are declared by the front end under
        // this name. They lower to the Metal integer functions clz, ctz,
        // absdiff, addsat, subsat, hadd and rhadd, for 32-bit and, with
        // GL_ARB_gpu_shader_int64, 64-bit operands, and multiply32x16 to the
        // first operand times the extended low 16 bits of the second, modulo
        // 2^32. The forms taking 16-bit types need a 16-bit integer extension,
        // which is not advertised. The flag keeps de-advertisement measurable
        // on the same binary.
        resolveAdvertisingFlag(
            "GL_INTEL_shader_integer_functions2",
            "advertise-intel-shader-integer-functions2",
            "APPGL_ADVERTISE_INTEL_SHADER_INTEGER_FUNCTIONS2",
            true),
        // GL_ARB_indirect_parameters: MultiDrawArraysIndirectCount and
        // MultiDrawElementsIndirectCount (core from 4.6; the ARB-suffixed
        // names resolve to them) take the draw count from the buffer bound
        // to PARAMETER_BUFFER, read after the GPU work queued before the
        // command that writes that buffer has completed, and draw at most
        // maxdrawcount records. Default TRUE. The flag keeps
        // de-advertisement measurable on the same binary: while it is
        // false the name is absent from the extension string, its
        // shading-language macro is undefined and a directive that
        // requires it fails.
        resolveAdvertisingFlag(
            "GL_ARB_indirect_parameters",
            "advertise-arb-indirect-parameters",
            "APPGL_ADVERTISE_ARB_INDIRECT_PARAMETERS",
            true),
    }};
    return snapshot;
}

bool subgroupOperationsInEveryStage() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "subgroup-all-stages", {}, {"APPGL_SUBGROUP_ALL_STAGES"}, true);
    return enabled;
}

bool extSeparateShaderObjectsRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-separate-shader-objects", {},
        {"APPGL_ADVERTISE_EXT_SEPARATE_SHADER_OBJECTS"}, true);
    return enabled;
}

bool subgroupPartitionedRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-shader-subgroup-partitioned", {},
        {"APPGL_ADVERTISE_NV_SHADER_SUBGROUP_PARTITIONED"}, true);
    return enabled;
}

bool bindlessTextureRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-bindless-texture", {}, {"APPGL_ADVERTISE_ARB_BINDLESS_TEXTURE"}, true);
    return enabled;
}

bool extFogCoordRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-fog-coord", {}, {"APPGL_ADVERTISE_EXT_FOG_COORD"}, true);
    return enabled;
}

bool nvShaderAtomicInt64Requested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-shader-atomic-int64", {},
        {"APPGL_ADVERTISE_NV_SHADER_ATOMIC_INT64"}, false);
    return enabled;
}

bool nvShaderAtomicFloatRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-shader-atomic-float", {},
        {"APPGL_ADVERTISE_NV_SHADER_ATOMIC_FLOAT"}, true);
    return enabled;
}

bool intelShaderAtomicFloatMinmaxRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-intel-shader-atomic-float-minmax", {},
        {"APPGL_ADVERTISE_INTEL_SHADER_ATOMIC_FLOAT_MINMAX"}, true);
    return enabled;
}

bool extShaderFramebufferFetchRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-shader-framebuffer-fetch", {},
        {"APPGL_ADVERTISE_EXT_SHADER_FRAMEBUFFER_FETCH"}, true);
    return enabled;
}

bool extShaderFramebufferFetchNonCoherentRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-shader-framebuffer-fetch-non-coherent", {},
        {"APPGL_ADVERTISE_EXT_SHADER_FRAMEBUFFER_FETCH_NON_COHERENT"}, true);
    return enabled;
}

bool armShaderFramebufferFetchDepthStencilRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arm-shader-framebuffer-fetch-depth-stencil", {},
        {"APPGL_ADVERTISE_ARM_SHADER_FRAMEBUFFER_FETCH_DEPTH_STENCIL"}, true);
    return enabled;
}

bool extShaderImageLoadStoreRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-shader-image-load-store", {},
        {"APPGL_ADVERTISE_EXT_SHADER_IMAGE_LOAD_STORE"}, true);
    return enabled;
}

bool arbSampleLocationsRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-sample-locations", {},
        {"APPGL_ADVERTISE_ARB_SAMPLE_LOCATIONS"}, true);
    return enabled;
}

bool arbPostDepthCoverageRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-post-depth-coverage", {},
        {"APPGL_ADVERTISE_ARB_POST_DEPTH_COVERAGE"}, true);
    return enabled;
}

bool extWindowRectanglesRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-window-rectangles", {},
        {"APPGL_ADVERTISE_EXT_WINDOW_RECTANGLES"}, true);
    return enabled;
}

bool nvViewportSwizzleRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-viewport-swizzle", {},
        {"APPGL_ADVERTISE_NV_VIEWPORT_SWIZZLE"}, true);
    return enabled;
}

bool nvFillRectangleRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-fill-rectangle", {},
        {"APPGL_ADVERTISE_NV_FILL_RECTANGLE"}, true);
    return enabled;
}

bool nvFogDistanceRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-fog-distance", {}, {"APPGL_ADVERTISE_NV_FOG_DISTANCE"}, true);
    return enabled;
}

// GL_NV_copy_depth_to_color requires GL_NV_packed_depth_stencil (below).
bool nvCopyDepthToColorRequested() {
    static const bool enabled = nvPackedDepthStencilRequested() &&
        feature_flags::isBooleanFlagEnabled(
            "advertise-nv-copy-depth-to-color", {},
            {"APPGL_ADVERTISE_NV_COPY_DEPTH_TO_COLOR"}, true);
    return enabled;
}

bool nvCopyDepthToColorAvailable() {
    return nvCopyDepthToColorRequested() && appglCompatProfileEnabled();
}

bool nvPackedDepthStencilRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-packed-depth-stencil", {},
        {"APPGL_ADVERTISE_NV_PACKED_DEPTH_STENCIL"}, true);
    return enabled;
}

bool arbPipelineStatisticsQueryRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-pipeline-statistics-query", {},
        {"APPGL_ADVERTISE_ARB_PIPELINE_STATISTICS_QUERY"}, true);
    return enabled;
}

bool arbPointSpriteRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-point-sprite", {},
        {"APPGL_ADVERTISE_ARB_POINT_SPRITE"}, true);
    return enabled;
}

bool arbPointParametersRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-point-parameters", {},
        {"APPGL_ADVERTISE_ARB_POINT_PARAMETERS"}, true);
    return enabled;
}

bool nvTextureEnvCombine4Requested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-texture-env-combine4", {},
        {"APPGL_ADVERTISE_NV_TEXTURE_ENV_COMBINE4"}, true);
    return enabled;
}

bool extTextureSRGBDecodeRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-texture-srgb-decode", {},
        {"APPGL_ADVERTISE_EXT_TEXTURE_SRGB_DECODE"}, true);
    return enabled;
}

bool extTextureLodBiasRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-texture-lod-bias", {},
        {"APPGL_ADVERTISE_EXT_TEXTURE_LOD_BIAS"}, true);
    return enabled;
}

bool atiEnvmapBumpmapRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ati-envmap-bumpmap", {},
        {"APPGL_ADVERTISE_ATI_ENVMAP_BUMPMAP"}, true);
    return enabled;
}

bool atiEnvmapBumpmapAvailable() {
    return atiEnvmapBumpmapRequested() && appglCompatProfileEnabled();
}

bool atiFragmentShaderRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ati-fragment-shader", {},
        {"APPGL_ADVERTISE_ATI_FRAGMENT_SHADER"}, true);
    return enabled;
}

bool atiFragmentShaderAvailable() {
    return atiFragmentShaderRequested() && appglCompatProfileEnabled();
}

bool amdSeamlessCubemapPerTextureRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-amd-seamless-cubemap-per-texture", {},
        {"APPGL_ADVERTISE_AMD_SEAMLESS_CUBEMAP_PER_TEXTURE"}, true);
    return enabled;
}

bool arbVertexArrayBgraRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-vertex-array-bgra", {},
        {"APPGL_ADVERTISE_ARB_VERTEX_ARRAY_BGRA"}, true);
    return enabled;
}

bool extVertexArrayBgraRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-vertex-array-bgra", {},
        {"APPGL_ADVERTISE_EXT_VERTEX_ARRAY_BGRA"}, true);
    return enabled;
}

bool extBgraRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-bgra", {},
        {"APPGL_ADVERTISE_EXT_BGRA"}, true);
    return enabled;
}

bool nvComputeShaderDerivativesRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-compute-shader-derivatives", {},
        {"APPGL_ADVERTISE_NV_COMPUTE_SHADER_DERIVATIVES"}, true);
    return enabled;
}

bool extMemoryObjectRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-memory-object", {},
        {"APPGL_ADVERTISE_EXT_MEMORY_OBJECT"}, true);
    return enabled;
}

bool extSemaphoreRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-semaphore", {},
        {"APPGL_ADVERTISE_EXT_SEMAPHORE"}, true);
    return enabled;
}

bool extExternalObjectsRequested() {
    return extMemoryObjectRequested() || extSemaphoreRequested();
}

bool meshShaderStagesRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "ext-mesh-shader", {}, {"APPGL_EXT_MESH_SHADER"}, true);
    return enabled;
}

bool arbDepthClampRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-depth-clamp", {}, {"APPGL_ADVERTISE_ARB_DEPTH_CLAMP"}, true);
    return enabled;
}

bool amdDepthClampSeparateRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-amd-depth-clamp-separate", {},
        {"APPGL_ADVERTISE_AMD_DEPTH_CLAMP_SEPARATE"}, true);
    return enabled;
}

bool extDepthBoundsTestRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-depth-bounds-test", {},
        {"APPGL_ADVERTISE_EXT_DEPTH_BOUNDS_TEST"}, true);
    return enabled;
}

bool khrTextureCompressionAstcSliced3dRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-khr-texture-compression-astc-sliced-3d", {},
        {"APPGL_ADVERTISE_KHR_TEXTURE_COMPRESSION_ASTC_SLICED_3D"}, true);
    return enabled;
}

bool oesTextureCompressionAstcRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-oes-texture-compression-astc", {},
        {"APPGL_ADVERTISE_OES_TEXTURE_COMPRESSION_ASTC"}, false);
    return enabled;
}

bool tdfxTextureCompressionFxt1Requested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-3dfx-texture-compression-fxt1", {},
        {"APPGL_ADVERTISE_3DFX_TEXTURE_COMPRESSION_FXT1"}, true);
    return enabled;
}

bool extTextureSrgbR8Requested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-texture-srgb-r8", {},
        {"APPGL_ADVERTISE_EXT_TEXTURE_SRGB_R8"}, true);
    return enabled;
}

bool extTextureSrgbRG8Requested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-texture-srgb-rg8", {},
        {"APPGL_ADVERTISE_EXT_TEXTURE_SRGB_RG8"}, true);
    return enabled;
}

bool arbVertexType10f11f11fRevRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-vertex-type-10f-11f-11f-rev", {},
        {"APPGL_ADVERTISE_ARB_VERTEX_TYPE_10F_11F_11F_REV"}, true);
    return enabled;
}

bool intelBlackholeRenderRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-intel-blackhole-render", {},
        {"APPGL_ADVERTISE_INTEL_BLACKHOLE_RENDER"}, true);
    return enabled;
}

bool intelConservativeRasterizationRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-intel-conservative-rasterization", {},
        {"APPGL_ADVERTISE_INTEL_CONSERVATIVE_RASTERIZATION"}, false);
    return enabled;
}

bool arbRobustnessRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-robustness", {},
        {"APPGL_ADVERTISE_ARB_ROBUSTNESS"}, true);
    return enabled;
}

bool arbShadowRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-shadow", {},
        {"APPGL_ADVERTISE_ARB_SHADOW"}, true);
    return enabled;
}

bool extShadowFuncsRequested() {
    static const bool enabled = arbShadowRequested() &&
        feature_flags::isBooleanFlagEnabled(
            "advertise-ext-shadow-funcs", {},
            {"APPGL_ADVERTISE_EXT_SHADOW_FUNCS"}, true);
    return enabled;
}

bool nvPrimitiveRestartRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-primitive-restart", {},
        {"APPGL_ADVERTISE_NV_PRIMITIVE_RESTART"}, true);
    return enabled;
}

bool nvPrimitiveRestartAvailable() {
    return nvPrimitiveRestartRequested() && appglCompatProfileEnabled();
}

bool extVertexArrayRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-vertex-array", {},
        {"APPGL_ADVERTISE_EXT_VERTEX_ARRAY"}, true);
    return enabled;
}

bool extVertexArrayAvailable() {
    return extVertexArrayRequested() && appglCompatProfileEnabled();
}

bool mesaPackInvertRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-mesa-pack-invert", {},
        {"APPGL_ADVERTISE_MESA_PACK_INVERT"}, true);
    return enabled;
}

bool nvAlphaToCoverageDitherControlRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-nv-alpha-to-coverage-dither-control", {},
        {"APPGL_ADVERTISE_NV_ALPHA_TO_COVERAGE_DITHER_CONTROL"}, true);
    return enabled;
}

bool extFramebufferMultisampleBlitScaledRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-ext-framebuffer-multisample-blit-scaled", {},
        {"APPGL_ADVERTISE_EXT_FRAMEBUFFER_MULTISAMPLE_BLIT_SCALED"}, true);
    return enabled;
}

bool amdFramebufferMultisampleAdvancedRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-amd-framebuffer-multisample-advanced", {},
        {"APPGL_ADVERTISE_AMD_FRAMEBUFFER_MULTISAMPLE_ADVANCED"}, true);
    return enabled;
}

bool amdPerformanceMonitorRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-amd-performance-monitor", {},
        {"APPGL_ADVERTISE_AMD_PERFORMANCE_MONITOR"}, true);
    return enabled;
}

bool arbVertexProgramRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-vertex-program", {},
        {"APPGL_ADVERTISE_ARB_VERTEX_PROGRAM"}, true);
    return enabled;
}

bool arbFragmentProgramRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-fragment-program", {},
        {"APPGL_ADVERTISE_ARB_FRAGMENT_PROGRAM"}, true);
    return enabled;
}

bool arbFragmentProgramShadowRequested() {
    static const bool enabled = arbFragmentProgramRequested() &&
        feature_flags::isBooleanFlagEnabled(
            "advertise-arb-fragment-program-shadow", {},
            {"APPGL_ADVERTISE_ARB_FRAGMENT_PROGRAM_SHADOW"}, true);
    return enabled;
}

bool nvVertexProgram2OptionRequested() {
    static const bool enabled = arbVertexProgramRequested() &&
        feature_flags::isBooleanFlagEnabled(
            "advertise-nv-vertex-program2-option", {},
            {"APPGL_ADVERTISE_NV_VERTEX_PROGRAM2_OPTION"}, true);
    return enabled;
}

bool nvFragmentProgramOptionRequested() {
    static const bool enabled = arbFragmentProgramRequested() &&
        feature_flags::isBooleanFlagEnabled(
            "advertise-nv-fragment-program-option", {},
            {"APPGL_ADVERTISE_NV_FRAGMENT_PROGRAM_OPTION"}, true);
    return enabled;
}

bool nvVertexProgram3Requested() {
    static const bool enabled = nvVertexProgram2OptionRequested() &&
        feature_flags::isBooleanFlagEnabled(
            "advertise-nv-vertex-program3", {},
            {"APPGL_ADVERTISE_NV_VERTEX_PROGRAM3"}, true);
    return enabled;
}

bool assemblyProgramCommandsRequested() {
    return arbVertexProgramRequested() || arbFragmentProgramRequested();
}

bool arbShaderObjectsRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-arb-shader-objects", {},
        {"APPGL_ADVERTISE_ARB_SHADER_OBJECTS"}, true);
    return enabled;
}

}  // namespace appgl::extensions
