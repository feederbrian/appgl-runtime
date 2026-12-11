#include "ExtensionRegistry.h"

#include <cstring>

#include "ExtensionAdvertising.h"
#include "ExtensionContext.h"

#include "../caps/GLCapabilities.h"
#include "../runtime/AppGLProfile.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <vector>

#import <Metal/Metal.h>

namespace appgl::extensions {

namespace {

constexpr std::array<const char*, 72> kBaseExtensions = {
    "GL_KHR_debug",
    "GL_ARB_debug_output",
    "GL_ARB_multitexture",
    "GL_ARB_texture_env_combine",
    "GL_ARB_texture_compression",
    "GL_ARB_texture_float",
    "GL_EXT_texture_integer",
    "GL_EXT_texture_shared_exponent",
    "GL_ARB_texture_non_power_of_two",
    "GL_ARB_texture_query_lod",
    "GL_ARB_texture_query_levels",
    "GL_ARB_texture_filter_minmax",
    "GL_ARB_texture_barrier",
    "GL_ARB_depth_texture",
    "GL_ARB_texture_rgb10_a2ui",
    "GL_ARB_shader_texture_image_samples",
    "GL_ARB_shader_viewport_layer_array",
    "GL_EXT_texture_shadow_lod",
    "GL_ARB_framebuffer_object",
    "GL_EXT_framebuffer_object",
    "GL_EXT_framebuffer_multisample",
    "GL_EXT_texture_filter_anisotropic",
    "GL_ARB_vertex_shader",
    "GL_ARB_fragment_shader",
    "GL_ARB_geometry_shader4",
    "GL_ARB_uniform_buffer_object",
    "GL_ARB_map_buffer_range",
    "GL_ARB_vertex_buffer_object",
    "GL_EXT_transform_feedback",
    "GL_ARB_copy_buffer",
    "GL_ARB_draw_elements_base_vertex",
    "GL_EXT_pixel_buffer_object",
    "GL_ARB_shader_storage_buffer_object",
    "GL_ARB_explicit_attrib_location",
    "GL_ARB_explicit_uniform_location",
    "GL_ARB_shader_subroutine",
    "GL_ARB_buffer_storage",
    "GL_ARB_multi_draw_indirect",
    "GL_ARB_shader_draw_parameters",
    "GL_ARB_clip_control",
    "GL_ARB_seamless_cube_map",
    "GL_ARB_conservative_depth",
    "GL_ARB_timer_query",
    "GL_ARB_multisample",
    "GL_ARB_texture_cube_map_array",
    "GL_ARB_texture_gather",
    "GL_ARB_vertex_array_object",
    "GL_ARB_instanced_arrays",
    "GL_ARB_draw_instanced",
    "GL_ARB_base_instance",
    "GL_ARB_sampler_objects",
    "GL_ARB_texture_storage",
    "GL_ARB_sparse_buffer",
    "GL_ARB_sparse_texture",
    "GL_ARB_sparse_texture2",
    "GL_ARB_sparse_texture_clamp",
    "GL_EXT_texture_swizzle",
    "GL_ARB_texture_swizzle",
    "GL_ARB_separate_shader_objects",
    "GL_ARB_program_interface_query",
    "GL_ARB_arrays_of_arrays",
    "GL_ARB_shading_language_420pack",
    "GL_ARB_shading_language_packing",
    "GL_EXT_fragment_shading_rate",
    "GL_ARB_texture_view",
    "GL_ARB_gpu_shader5",
    "GL_ARB_tessellation_shader",
    "GL_EXT_shader_integer_mix",
    "GL_ARB_parallel_shader_compile",
    "GL_KHR_parallel_shader_compile",
    "GL_KHR_blend_equation_advanced",
    "GL_KHR_blend_equation_advanced_coherent",
};

const char* s3tcExtensionString() {
    return "GL_EXT_texture_compression_s3tc";
}

bool isS3TCAvailable(ExtensionContext& ctx) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)ctx.metalDevice();
    if (device == nil) {
        return false;
    }
    bool supportsBC = [device supportsFamily:MTLGPUFamilyMac2];
    if ([device respondsToSelector:@selector(supportsBCTextureCompression)]) {
        supportsBC = supportsBC || [device supportsBCTextureCompression];
    }
    return supportsBC;
}

const char* astcLdrExtensionString() {
    return "GL_KHR_texture_compression_astc_ldr";
}

bool isASTCLDRAvailable(ExtensionContext& ctx) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)ctx.metalDevice();
    return device != nil && [device supportsFamily:MTLGPUFamilyApple1];
}

// GL_KHR_texture_compression_astc_sliced_3d checks the "3D Tex." column of
// the compressed formats table (8.14 in GL 4.6) for every ASTC format of
// the LDR profile: a TEXTURE_3D image is made of slices of two-dimensional
// blocks. Offered beside the LDR profile on a device with compressed volume
// textures, while its flag is on.
const char* astcSliced3dExtensionString() {
    return "GL_KHR_texture_compression_astc_sliced_3d";
}

bool isASTCSliced3dAvailable(ExtensionContext& ctx) {
    if (!khrTextureCompressionAstcSliced3dRequested() || !isASTCLDRAvailable(ctx)) {
        return false;
    }
    id<MTLDevice> device = (__bridge id<MTLDevice>)ctx.metalDevice();
    return [device supportsFamily:MTLGPUFamilyApple3];
}

// GL_OES_texture_compression_astc: the ASTC formats of three-dimensional
// blocks. Metal has no pixel format for them: an image is decoded on the
// GPU when it is specified (AstcVolumeDecode.h). Offered beside the LDR
// profile while its flag is on; off by default.
const char* astcVolumeExtensionString() {
    return "GL_OES_texture_compression_astc";
}

bool isASTCVolumeAvailable(ExtensionContext& ctx) {
    return oesTextureCompressionAstcRequested() && isASTCLDRAvailable(ctx);
}

// GL_3DFX_texture_compression_FXT1: Metal has no pixel format for its
// blocks, which are decoded on the GPU when an image is specified
// (Fxt1Decode.h). Offered in both profiles while its flag is on.
const char* fxt1ExtensionString() {
    return "GL_3DFX_texture_compression_FXT1";
}

bool isFXT1Available(ExtensionContext& ctx) {
    return tdfxTextureCompressionFxt1Requested() && ctx.metalDevice() != nullptr;
}

struct CompressionExtensionRegistrar {
    CompressionExtensionRegistrar() {
        ExtensionRegistry::registerModule({
            "texture_compression_s3tc",
            s3tcExtensionString,
            isS3TCAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_astc_ldr",
            astcLdrExtensionString,
            isASTCLDRAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_astc_sliced_3d",
            astcSliced3dExtensionString,
            isASTCSliced3dAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_astc_volume",
            astcVolumeExtensionString,
            isASTCVolumeAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_fxt1",
            fxt1ExtensionString,
            isFXT1Available,
            nullptr,
            nullptr,
            {},
            {},
        });
    }
};

const CompressionExtensionRegistrar kCompressionExtensionRegistrar;

// The BC block-format family: RGTC (BC4, BC5) and BPTC (BC6H, BC7), and in
// the compatibility profile the compressed luminance formats with RGTC's
// blocks, LATC and the LUMINANCE_ALPHA 3DC format. Each format is sampled
// through the device's BC pixel formats, which exist where the S3TC
// formats' do; glTexImage* with one of them keeps the uncompressed image and
// attaches encoded blocks. True unless APPGL_ADVERTISE_BC_FAMILY=0.
bool bcFamilyNamesRequested() {
    static const bool enabled = feature_flags::isBooleanFlagEnabled(
        "advertise-bc-family", {}, {"APPGL_ADVERTISE_BC_FAMILY"}, true);
    return enabled;
}

bool isBCFamilyAvailable(ExtensionContext& ctx) {
    return bcFamilyNamesRequested() && isS3TCAvailable(ctx);
}

bool isCompressedLuminanceFamilyAvailable(ExtensionContext& ctx) {
    return appglCompatProfileEnabled() && isBCFamilyAvailable(ctx);
}

const char* arbRgtcExtensionString() {
    return "GL_ARB_texture_compression_rgtc";
}

const char* extRgtcExtensionString() {
    return "GL_EXT_texture_compression_rgtc";
}

const char* bptcExtensionString() {
    return "GL_ARB_texture_compression_bptc";
}

const char* latcExtensionString() {
    return "GL_EXT_texture_compression_latc";
}

const char* threeDcExtensionString() {
    return "GL_ATI_texture_compression_3dc";
}

struct BCFamilyExtensionRegistrar {
    BCFamilyExtensionRegistrar() {
        ExtensionRegistry::registerModule({
            "texture_compression_rgtc",
            arbRgtcExtensionString,
            isBCFamilyAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_rgtc_ext",
            extRgtcExtensionString,
            isBCFamilyAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_bptc",
            bptcExtensionString,
            isBCFamilyAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_latc",
            latcExtensionString,
            isCompressedLuminanceFamilyAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
        ExtensionRegistry::registerModule({
            "texture_compression_3dc",
            threeDcExtensionString,
            isCompressedLuminanceFamilyAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
    }
};

const BCFamilyExtensionRegistrar kBCFamilyExtensionRegistrar;

// GL_EXT_mesh_shader is advertised where its task and mesh stages are
// available: on a device with Metal object and mesh functions, unless the
// stages are switched off at launch (APPGL_EXT_MESH_SHADER=0).
const char* meshShaderExtensionString() {
    return "GL_EXT_mesh_shader";
}

bool isMeshShaderAvailable(ExtensionContext& ctx) {
    return ctx.capabilities().meshShaderStagesAvailable();
}

struct MeshShaderExtensionRegistrar {
    MeshShaderExtensionRegistrar() {
        ExtensionRegistry::registerModule({
            "mesh_shader",
            meshShaderExtensionString,
            isMeshShaderAvailable,
            nullptr,
            nullptr,
            {},
            {},
        });
    }
};

const MeshShaderExtensionRegistrar kMeshShaderExtensionRegistrar;

struct RegistryState {
    bool initialized = false;
    std::vector<ExtensionModuleDescriptor> modules;
    std::vector<const char*> activeExtensions;
    std::string extensionBlob;
    SparseTextureHooks sparseTextureHooks;
    FragmentShadingRateHooks fragmentShadingRateHooks;
};

std::mutex& registryMutex() {
    static std::mutex mutex;
    return mutex;
}

RegistryState& registryState() {
    static RegistryState state;
    return state;
}

void appendExtensionIfMissing(RegistryState& state, const char* extension);
bool hasExtension(const RegistryState& state, std::string_view extensionName);

void rebuildExtensionBlob(RegistryState& state) {
    state.extensionBlob.clear();
    for (std::size_t i = 0; i < state.activeExtensions.size(); ++i) {
        if (i > 0) {
            state.extensionBlob.push_back(' ');
        }
        state.extensionBlob.append(state.activeExtensions[i]);
    }
}

void seedBaseExtensions(RegistryState& state) {
    state.activeExtensions.assign(kBaseExtensions.begin(), kBaseExtensions.end());
    for (const ExtensionAdvertisingState& advertising : extensionAdvertisingSnapshot()) {
        if (advertising.resolution.enabled) {
            appendExtensionIfMissing(state, advertising.extensionName);
        }
    }
    // The EXT name of sRGB framebuffers: the same FRAMEBUFFER_SRGB enable and
    // FRAMEBUFFER_SRGB_CAPABLE query as the ARB extension, advertised exactly
    // when that one is.
    if (hasExtension(state, "GL_ARB_framebuffer_sRGB")) {
        appendExtensionIfMissing(state, "GL_EXT_framebuffer_sRGB");
    }
    // GL_NV_shader_subgroup_partitioned requires GL_KHR_shader_subgroup: its
    // name is advertised only beside that one. The shading-language
    // directive is honoured exactly while the name is in this list.
    if (hasExtension(state, "GL_KHR_shader_subgroup") && subgroupPartitionedRequested()) {
        appendExtensionIfMissing(state, "GL_NV_shader_subgroup_partitioned");
    }
    // GL_ARB_bindless_texture is advertised exactly while it is requested at
    // launch; the shading-language directive is honoured exactly while the
    // name is in this list.
    if (bindlessTextureRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_bindless_texture");
    }
    // GL_INTEL_blackhole_render, in either profile, while its flag is on;
    // the shading-language macro follows the name.
    if (intelBlackholeRenderRequested()) {
        appendExtensionIfMissing(state, "GL_INTEL_blackhole_render");
    }
    // GL_INTEL_conservative_rasterization, in either profile, while its flag
    // is on; the shading-language macro and directive follow the name.
    if (intelConservativeRasterizationRequested()) {
        appendExtensionIfMissing(state, "GL_INTEL_conservative_rasterization");
    }
    // GL_ARB_pipeline_statistics_query, in either profile, while its flag is
    // on: the name of the pipeline statistics query targets, which are core.
    if (arbPipelineStatisticsQueryRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_pipeline_statistics_query");
    }
    // GL_ARB_robustness, in either profile, while its flag is on: the
    // reset status and the bounded queries under their ARB names.
    if (arbRobustnessRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_robustness");
    }
    // GL_MESA_pack_invert, in either profile, while its flag is on: the
    // pixel-storage parameter applies to every pack of an image.
    if (mesaPackInvertRequested()) {
        appendExtensionIfMissing(state, "GL_MESA_pack_invert");
    }
    // GL_EXT_memory_object and GL_EXT_semaphore, in either profile, each
    // while its own flag is on: the objects, their queries and errors, with
    // no import command (the fd and win32 names are not advertised).
    if (extMemoryObjectRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_memory_object");
    }
    if (extSemaphoreRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_semaphore");
    }
    // GL_EXT_framebuffer_multisample_blit_scaled, in either profile, while
    // its flag is on: the scaled resolve filters of BlitFramebuffer.
    if (extFramebufferMultisampleBlitScaledRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_framebuffer_multisample_blit_scaled");
    }
    // GL_AMD_framebuffer_multisample_advanced, in either profile, while its
    // flag is on: renderbuffer storage with storage samples, in the
    // standard modes only.
    if (amdFramebufferMultisampleAdvancedRequested()) {
        appendExtensionIfMissing(state, "GL_AMD_framebuffer_multisample_advanced");
    }
    // GL_AMD_performance_monitor, in either profile, while its flag is on:
    // a group of counters of the pipeline statistics and the monitors.
    if (amdPerformanceMonitorRequested()) {
        appendExtensionIfMissing(state, "GL_AMD_performance_monitor");
    }
    // GL_ARB_depth_clamp, in either profile, while its flag is on: depth
    // clamping is core from GL 3.2.
    if (arbDepthClampRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_depth_clamp");
    }
    // GL_AMD_depth_clamp_separate, in either profile, while its flag is on:
    // depth clamping at the near and the far plane separately. The
    // shading-language macro and directive follow the name.
    if (amdDepthClampSeparateRequested()) {
        appendExtensionIfMissing(state, "GL_AMD_depth_clamp_separate");
    }
    // GL_EXT_depth_bounds_test, in either profile, while its flag is on: a
    // fragment's discard by the depth the framebuffer holds at its position.
    // The shading-language macro and directive follow the name.
    if (extDepthBoundsTestRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_depth_bounds_test");
    }
    // GL_ARB_vertex_array_bgra and GL_EXT_vertex_array_bgra, in either
    // profile, each while its own flag is on: BGRA as the size of the
    // generic and colour arrays is core from GL 3.2.
    if (arbVertexArrayBgraRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_vertex_array_bgra");
    }
    if (extVertexArrayBgraRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_vertex_array_bgra");
    }
    // GL_EXT_bgra, in either profile, while its flag is on: the BGR and
    // BGRA pixel formats are core from GL 1.2.
    if (extBgraRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_bgra");
    }
    // GL_AMD_seamless_cubemap_per_texture, in either profile, while its
    // flag is on: the seamless parameter of cube maps and samplers.
    if (amdSeamlessCubemapPerTextureRequested()) {
        appendExtensionIfMissing(state, "GL_AMD_seamless_cubemap_per_texture");
    }
    // GL_NV_alpha_to_coverage_dither_control, in either profile, while its
    // flag is on: the dither mode of alpha to coverage.
    if (nvAlphaToCoverageDitherControlRequested()) {
        appendExtensionIfMissing(state, "GL_NV_alpha_to_coverage_dither_control");
    }
    // GL_NV_compute_shader_derivatives, in either profile, while its flag is
    // on: the front end honours the directive and keeps the macro exactly
    // while the name is in this list.
    if (nvComputeShaderDerivativesRequested()) {
        appendExtensionIfMissing(state, "GL_NV_compute_shader_derivatives");
    }
    // The sRGB R8 and RG8 internal formats and the packed float vertex
    // type, in either profile, each name while its own flag is on.
    if (extTextureSrgbR8Requested()) {
        appendExtensionIfMissing(state, "GL_EXT_texture_sRGB_R8");
    }
    if (extTextureSrgbRG8Requested()) {
        appendExtensionIfMissing(state, "GL_EXT_texture_sRGB_RG8");
    }
    if (arbVertexType10f11f11fRevRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_vertex_type_10f_11f_11f_rev");
    }
    // The atomic memory functions on 64-bit integers and on single-precision
    // floats, in either profile, each name while its own switch is on; the
    // shading-language directive and macro follow the name.
    if (nvShaderAtomicInt64Requested()) {
        appendExtensionIfMissing(state, "GL_NV_shader_atomic_int64");
    }
    if (nvShaderAtomicFloatRequested()) {
        appendExtensionIfMissing(state, "GL_NV_shader_atomic_float");
    }
    if (intelShaderAtomicFloatMinmaxRequested()) {
        appendExtensionIfMissing(state, "GL_INTEL_shader_atomic_float_minmax");
    }
    // Reading the colour, depth and stencil attachments in a fragment
    // shader, in either profile, each name while its own flag is on; the
    // shading-language directive and macro follow the name.
    if (extShaderFramebufferFetchRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_shader_framebuffer_fetch");
    }
    if (extShaderFramebufferFetchNonCoherentRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_shader_framebuffer_fetch_non_coherent");
    }
    if (armShaderFramebufferFetchDepthStencilRequested()) {
        appendExtensionIfMissing(state, "GL_ARM_shader_framebuffer_fetch_depth_stencil");
    }
    // Image units and image functions under GL_EXT_shader_image_load_store's
    // names, in either profile, while its flag is on; the shading-language
    // directive and macro follow the name.
    if (extShaderImageLoadStoreRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_shader_image_load_store");
    }
    // The programmable sample locations of every framebuffer, in either
    // profile, while the flag is on.
    if (arbSampleLocationsRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_sample_locations");
    }
    // The coverage after the early depth and stencil tests in fragment
    // shaders, in either profile, while the flag is on. The shading-language
    // macro and directive and the SPIR-V extension follow the name.
    if (arbPostDepthCoverageRequested()) {
        appendExtensionIfMissing(state, "GL_ARB_post_depth_coverage");
    }
    // The window rectangles of the scissor group, in either profile, while
    // the flag is on.
    if (extWindowRectanglesRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_window_rectangles");
    }
    // The viewport swizzles of the viewport group, in either profile, while
    // the flag is on.
    if (nvViewportSwizzleRequested()) {
        appendExtensionIfMissing(state, "GL_NV_viewport_swizzle");
    }
    // The fill rectangle polygon mode, in either profile, while the flag is
    // on.
    if (nvFillRectangleRequested()) {
        appendExtensionIfMissing(state, "GL_NV_fill_rectangle");
    }
    // The sRGB decode parameter of texture and sampler objects, in either
    // profile, while its flag is on.
    if (extTextureSRGBDecodeRequested()) {
        appendExtensionIfMissing(state, "GL_EXT_texture_sRGB_decode");
    }
    if (appglAdvertiseCompatProfile()) {
        state.activeExtensions.push_back("GL_ARB_compatibility");
    }
    if (appglCompatProfileEnabled()) {
        state.activeExtensions.push_back("GL_EXT_framebuffer_blit");
        state.activeExtensions.push_back("GL_EXT_packed_depth_stencil");
        // The same packed depth and stencil format and type under the NV
        // name, while its flag is on.
        if (nvPackedDepthStencilRequested()) {
            state.activeExtensions.push_back("GL_NV_packed_depth_stencil");
        }
        // CopyPixels of the depth and stencil buffers into the colour
        // buffers, while its flag is on; it requires the name above.
        if (nvCopyDepthToColorRequested()) {
            state.activeExtensions.push_back("GL_NV_copy_depth_to_color");
        }
        // Compatibility-profile features under their EXT / SGIS names: the
        // texture-environment combiner (the ARB_texture_env_combine tokens)
        // and automatic mipmap generation (the GENERATE_MIPMAP parameter).
        state.activeExtensions.push_back("GL_EXT_texture_env_combine");
        state.activeExtensions.push_back("GL_SGIS_generate_mipmap");
        // The COMBINE4_NV texture function of a texture environment, while
        // its flag is on.
        if (nvTextureEnvCombine4Requested()) {
            state.activeExtensions.push_back("GL_NV_texture_env_combine4");
        }
        // The stencil operations INCR_WRAP and DECR_WRAP under their EXT
        // name: core from GL 1.4 (GL 4.6 compatibility section 17.3.3)
        // and implemented wherever the stencil test is.
        state.activeExtensions.push_back("GL_EXT_stencil_wrap");
        state.activeExtensions.push_back("GL_ARB_depth_buffer_float");
        // The generic object commands over the shader and program objects,
        // while their flag is on.
        if (arbShaderObjectsRequested()) {
            state.activeExtensions.push_back("GL_ARB_shader_objects");
        }
        state.activeExtensions.push_back("GL_ARB_window_pos");
        // The fog coordinate (GL 4.6 compatibility sections 10.2.2 and
        // 16.4) under its EXT name, while its flag is on.
        if (extFogCoordRequested()) {
            state.activeExtensions.push_back("GL_EXT_fog_coord");
        }
        // The fog distance modes, while their flag is on.
        if (nvFogDistanceRequested()) {
            state.activeExtensions.push_back("GL_NV_fog_distance");
        }
        // Named vertex array objects over the compatibility client arrays:
        // glBindVertexArrayAPPLE creates an object for any unused name, and
        // Gen, Delete and Is share the core vertex array name space. The
        // extension describes fixed-function array state, so it is offered
        // only where that state exists.
        state.activeExtensions.push_back("GL_APPLE_vertex_array_object");
        // GL_EXT_vertex_array, while its flag is on: the first form of the
        // vertex arrays, over the fixed-function arrays of this profile.
        if (extVertexArrayRequested()) {
            state.activeExtensions.push_back("GL_EXT_vertex_array");
        }
        // GL_EXT_separate_shader_objects: a program for each of the vertex,
        // geometry and fragment stages, the fixed-function stage taking a
        // stage that has none. The extension is written against the
        // fixed-function stages, so it is offered in the compatibility
        // profile only, while its own flag is on.
        if (extSeparateShaderObjectsRequested()) {
            state.activeExtensions.push_back("GL_EXT_separate_shader_objects");
        }
        // The assembly program languages and their option profiles: program
        // objects and the fixed-function stages they replace exist only in
        // the compatibility profile. Each name follows its own flag.
        if (arbVertexProgramRequested()) {
            state.activeExtensions.push_back("GL_ARB_vertex_program");
        }
        if (arbFragmentProgramRequested()) {
            state.activeExtensions.push_back("GL_ARB_fragment_program");
        }
        if (arbFragmentProgramShadowRequested()) {
            state.activeExtensions.push_back("GL_ARB_fragment_program_shadow");
        }
        if (nvVertexProgram2OptionRequested()) {
            state.activeExtensions.push_back("GL_NV_vertex_program2_option");
        }
        if (nvFragmentProgramOptionRequested()) {
            state.activeExtensions.push_back("GL_NV_fragment_program_option");
        }
        if (nvVertexProgram3Requested()) {
            state.activeExtensions.push_back("GL_NV_vertex_program3");
        }
        // Point sprites (GL 4.6 compatibility section 14.4.1), the
        // distance attenuation and size bounds of points (section 14.4)
        // and the level-of-detail bias of a texture unit (section 16.1)
        // under their extension names, each while its own flag is on:
        // their state belongs to the compatibility profile.
        if (arbPointSpriteRequested()) {
            state.activeExtensions.push_back("GL_ARB_point_sprite");
        }
        if (arbPointParametersRequested()) {
            state.activeExtensions.push_back("GL_ARB_point_parameters");
        }
        if (extTextureLodBiasRequested()) {
            state.activeExtensions.push_back("GL_EXT_texture_lod_bias");
        }
        // Environment-mapped bump mapping in the texture environment, while
        // its flag is on.
        if (atiEnvmapBumpmapRequested()) {
            state.activeExtensions.push_back("GL_ATI_envmap_bumpmap");
        }
        // The fragment shaders of the ATI register machine, while their flag
        // is on: they replace the texture environment of fixed-function
        // fragment processing.
        if (atiFragmentShaderRequested()) {
            state.activeExtensions.push_back("GL_ATI_fragment_shader");
        }
        // GL_ARB_shadow and GL_EXT_shadow_funcs, each while its flag is on:
        // the depth texture comparison of the fixed-function texture
        // lookups (compatibility section 8.23.1).
        if (arbShadowRequested()) {
            state.activeExtensions.push_back("GL_ARB_shadow");
        }
        if (extShadowFuncsRequested()) {
            state.activeExtensions.push_back("GL_EXT_shadow_funcs");
        }
        // GL_NV_primitive_restart, while its flag is on: its enable is
        // client vertex-array state and its restart command works between
        // Begin and End, both of the compatibility profile.
        if (nvPrimitiveRestartRequested()) {
            state.activeExtensions.push_back("GL_NV_primitive_restart");
        }
    }
    if (appglCompatFeatureEnabled(AppGLCompatFeature::GpuShader4)) {
        state.activeExtensions.push_back("GL_EXT_gpu_shader4");
    }
    state.sparseTextureHooks = {};
    state.fragmentShadingRateHooks = {};
}

bool hasExtension(const RegistryState& state, std::string_view extensionName) {
    return std::any_of(state.activeExtensions.begin(),
                       state.activeExtensions.end(),
                       [&](const char* extension) {
                           return extensionName == extension;
                       });
}

void appendExtensionIfMissing(RegistryState& state, const char* extension) {
    if (extension == nullptr || extension[0] == '\0' || hasExtension(state, extension)) {
        return;
    }
    state.activeExtensions.push_back(extension);
}

void ensureInitializedLocked(RegistryState& state) {
    if (!state.initialized) {
        seedBaseExtensions(state);
        rebuildExtensionBlob(state);
        state.initialized = true;
    }
}

void mergeSparseHooks(SparseTextureHooks& destination, const SparseTextureHooks& source) {
    if (source.handleTextureParameter != nullptr) destination.handleTextureParameter = source.handleTextureParameter;
    if (source.handleTextureParameterQuery != nullptr) destination.handleTextureParameterQuery = source.handleTextureParameterQuery;
    if (source.handleTextureStorage != nullptr) destination.handleTextureStorage = source.handleTextureStorage;
    if (source.handleTextureUpload != nullptr) destination.handleTextureUpload = source.handleTextureUpload;
    if (source.handleTextureReadback != nullptr) destination.handleTextureReadback = source.handleTextureReadback;
    if (source.handleInternalFormatQuery != nullptr) destination.handleInternalFormatQuery = source.handleInternalFormatQuery;
}

void mergeFragmentShadingRateHooks(FragmentShadingRateHooks& destination,
                                   const FragmentShadingRateHooks& source) {
    if (source.currentDrawRate != nullptr) destination.currentDrawRate = source.currentDrawRate;
    if (source.getFragmentShadingRates != nullptr) destination.getFragmentShadingRates = source.getFragmentShadingRates;
    if (source.shadingRate != nullptr) destination.shadingRate = source.shadingRate;
    if (source.shadingRateCombinerOps != nullptr) destination.shadingRateCombinerOps = source.shadingRateCombinerOps;
    if (source.framebufferShadingRate != nullptr) destination.framebufferShadingRate = source.framebufferShadingRate;
    if (source.queryBoolean != nullptr) destination.queryBoolean = source.queryBoolean;
    if (source.queryInteger != nullptr) destination.queryInteger = source.queryInteger;
    if (source.queryInteger64 != nullptr) destination.queryInteger64 = source.queryInteger64;
    if (source.queryFloat != nullptr) destination.queryFloat = source.queryFloat;
    if (source.queryDouble != nullptr) destination.queryDouble = source.queryDouble;
    if (source.attachRenderPass != nullptr) destination.attachRenderPass = source.attachRenderPass;
}

}  // namespace

void ExtensionRegistry::registerModule(const ExtensionModuleDescriptor& descriptor) {
    std::lock_guard<std::mutex> lock(registryMutex());
    registryState().modules.push_back(descriptor);
}

void ExtensionRegistry::initializeAll(ExtensionContext& ctx) {
    std::vector<ExtensionModuleDescriptor> modules;
    {
        std::lock_guard<std::mutex> lock(registryMutex());
        modules = registryState().modules;
    }

    std::vector<ExtensionModuleDescriptor> activeModules;
    std::vector<const char*> activeModuleExtensions;
    for (const ExtensionModuleDescriptor& module : modules) {
        const bool available = module.isAvailable == nullptr || module.isAvailable(ctx);
        if (!available) {
            continue;
        }
        if (module.initialize != nullptr) {
            module.initialize(ctx);
        }
        activeModules.push_back(module);
        activeModuleExtensions.push_back(module.extensionString != nullptr ? module.extensionString() : nullptr);
    }

    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    seedBaseExtensions(state);
    for (std::size_t i = 0; i < activeModules.size(); ++i) {
        appendExtensionIfMissing(state, activeModuleExtensions[i]);
        mergeSparseHooks(state.sparseTextureHooks, activeModules[i].sparseTextureHooks);
        mergeFragmentShadingRateHooks(state.fragmentShadingRateHooks,
                                      activeModules[i].fragmentShadingRateHooks);
    }
    rebuildExtensionBlob(state);
    state.initialized = true;
}

void ExtensionRegistry::shutdownAll() {
    std::vector<ExtensionModuleDescriptor> modules;
    {
        std::lock_guard<std::mutex> lock(registryMutex());
        modules = registryState().modules;
    }
    for (const ExtensionModuleDescriptor& module : modules) {
        if (module.shutdown != nullptr) {
            module.shutdown();
        }
    }
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    state.initialized = false;
    seedBaseExtensions(state);
    rebuildExtensionBlob(state);
}

std::size_t ExtensionRegistry::extensionCount() {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    return state.activeExtensions.size();
}

const char* ExtensionRegistry::extensionAt(std::size_t index) {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    if (index >= state.activeExtensions.size()) {
        return nullptr;
    }
    return state.activeExtensions[index];
}

namespace {
// A SPIR-V module may use a SPIR-V extension exactly when the GL extension that
// carries it is advertised; the two lists therefore derive from one source.
struct SpirvExtensionMapping {
    const char* glName;
    const char* spvName;
};
constexpr SpirvExtensionMapping kSpirvExtensionMappings[] = {
    {"GL_AMD_shader_trinary_minmax", "SPV_AMD_shader_trinary_minmax"},
    // The PostDepthCoverage execution mode of a SPIR-V module reaches the
    // fragment function's coverage input as the GLSL layout qualifier of
    // the same extension does.
    {"GL_ARB_post_depth_coverage", "SPV_KHR_post_depth_coverage"},
    // DrawIndex / BaseVertex / BaseInstance in a SPIR-V module are recognised
    // at link like the GLSL draw-parameter built-ins.
    {"GL_ARB_shader_draw_parameters", "SPV_KHR_shader_draw_parameters"},
    // The IntegerFunctions2INTEL operations of a SPIR-V module lower like the
    // GLSL built-ins of the same extension.
    {"GL_INTEL_shader_integer_functions2", "SPV_INTEL_shader_integer_functions2"},
    // OpGroupNonUniformPartitionNV and the partitioned group operations of a
    // SPIR-V module lower like the GLSL built-ins of the same extension.
    {"GL_NV_shader_subgroup_partitioned", "SPV_NV_shader_subgroup_partitioned"},
};
bool activeExtensionPresentLocked(const RegistryState& state, const char* name) {
    for (const char* ext : state.activeExtensions) {
        if (std::strcmp(ext, name) == 0) {
            return true;
        }
    }
    return false;
}
}  // namespace

std::size_t ExtensionRegistry::spirvExtensionCount() {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    std::size_t count = 0;
    for (const auto& mapping : kSpirvExtensionMappings) {
        if (activeExtensionPresentLocked(state, mapping.glName)) {
            ++count;
        }
    }
    return count;
}

const char* ExtensionRegistry::spirvExtensionAt(std::size_t index) {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    std::size_t seen = 0;
    for (const auto& mapping : kSpirvExtensionMappings) {
        if (!activeExtensionPresentLocked(state, mapping.glName)) {
            continue;
        }
        if (seen == index) {
            return mapping.spvName;
        }
        ++seen;
    }
    return nullptr;
}

const std::string& ExtensionRegistry::extensionString() {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    return state.extensionBlob;
}

bool ExtensionRegistry::isExtensionActive(std::string_view extensionName) {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    return hasExtension(state, extensionName);
}

const SparseTextureHooks& ExtensionRegistry::sparseTextureHooks() {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    return state.sparseTextureHooks;
}

const FragmentShadingRateHooks& ExtensionRegistry::fragmentShadingRateHooks() {
    std::lock_guard<std::mutex> lock(registryMutex());
    RegistryState& state = registryState();
    ensureInitializedLocked(state);
    return state.fragmentShadingRateHooks;
}

}  // namespace appgl::extensions
