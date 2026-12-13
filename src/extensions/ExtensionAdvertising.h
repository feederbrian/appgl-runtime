#pragma once

#include "../runtime/AppGLFeatureFlags.h"

#include <array>
#include <cstddef>

namespace appgl::extensions {

inline constexpr std::size_t kExtensionAdvertisingFlagCount = 98;

struct ExtensionAdvertisingState {
    const char* extensionName = nullptr;
    const char* canonicalFlagName = nullptr;
    const char* environmentVariable = nullptr;
    feature_flags::BooleanFlagResolution resolution;
    // While its flag is off a name is not advertised. A name whose flag is
    // off is still honoured in shaders (its directive accepted, its macro
    // defined) as an implemented name the runtime does not advertise,
    // unless this is true: then it is absent from the shading language too,
    // its directive refused and its macro undefined, as for a name the
    // implementation does not have.
    bool absentFromShadersWhileOff = false;
};

using ExtensionAdvertisingSnapshot =
    std::array<ExtensionAdvertisingState, kExtensionAdvertisingFlagCount>;

// GL_KHR_shader_subgroup: each supported operation family, the bit it sets in
// GL_SUBGROUP_SUPPORTED_FEATURES_KHR and the shading-language extension that
// carries it into shaders. The translated fragment and compute stages lower
// these to Metal SIMD-group functions; the scans Metal has no function for
// (min, max and the bitwise and logical operations) and the arithmetic on
// emulated doubles are translator helpers that combine the active
// invocations' values in invocation order.
struct SubgroupFeature {
    unsigned int bit;
    const char* shadingLanguageExtension;
};
inline constexpr SubgroupFeature kSubgroupFeatures[] = {
    {0x01u, "GL_KHR_shader_subgroup_basic"},
    {0x02u, "GL_KHR_shader_subgroup_vote"},
    {0x04u, "GL_KHR_shader_subgroup_arithmetic"},
    {0x08u, "GL_KHR_shader_subgroup_ballot"},
    {0x10u, "GL_KHR_shader_subgroup_shuffle"},
    {0x20u, "GL_KHR_shader_subgroup_shuffle_relative"},
    {0x40u, "GL_KHR_shader_subgroup_clustered"},
    {0x80u, "GL_KHR_shader_subgroup_quad"},
};

// Invocations per sub-group on the translated stages: Metal's SIMD-group
// width on the Apple GPUs the runtime requires. The interpreted stages report
// the same size.
inline constexpr int kSubgroupSize = 32;

// Sub-group operations in the vertex, tessellation and geometry stages. A
// sub-group there has one active invocation, invocation 0 of a group of
// kSubgroupSize: the interpreter runs those stages one invocation at a time,
// and a Metal vertex function has no SIMD-group lanes, so the translator
// lowers its sub-group operations for that one invocation. True unless
// APPGL_SUBGROUP_ALL_STAGES=0, which keeps the SIMD-group lowering in vertex
// functions.
bool subgroupOperationsInEveryStage();

// GL_EXT_separate_shader_objects: UseShaderProgramEXT, ActiveProgramEXT and
// CreateShaderProgramEXT, the program current for each of the vertex,
// geometry and fragment stages beside the program UseProgram makes current,
// the active program the Uniform commands update (ACTIVE_PROGRAM_EXT, which
// is CURRENT_PROGRAM), the queries of the three stages and the name in the
// extension string, in a context of the compatibility profile. True unless
// APPGL_ADVERTISE_EXT_SEPARATE_SHADER_OBJECTS=0: while it is false
// appglGetProcAddress resolves the commands to null, each command returns at
// once if called through its exported symbol, VERTEX_SHADER, GEOMETRY_SHADER
// and FRAGMENT_SHADER are not state queries and the name is not advertised.
bool extSeparateShaderObjectsRequested();

// GL_NV_shader_subgroup_partitioned: subgroupPartitionNV and the partitioned
// reductions and scans, in every stage GL_KHR_shader_subgroup lists. The
// translated fragment and compute stages walk the executing invocations of
// the SIMD-group in invocation order; a stage with one invocation per
// sub-group answers for that invocation. It adds one bit to
// GL_SUBGROUP_SUPPORTED_FEATURES_KHR, its name to the extension string and
// SPV_NV_shader_subgroup_partitioned to the SPIR-V extension list, all three
// exactly while GL_KHR_shader_subgroup is advertised and this is true. It
// is false with APPGL_ADVERTISE_NV_SHADER_SUBGROUP_PARTITIONED=0. While it
// is false the front end refuses the extension directive and its macro is
// undefined.
inline constexpr unsigned int kSubgroupPartitionedFeatureBit = 0x100u;
bool subgroupPartitionedRequested();

// GL_EXT_memory_object and GL_EXT_semaphore (EXT_external_objects): memory
// objects and semaphores, their parameters and queries, the storage commands
// that take a memory object, the wait and signal commands, and the device and
// driver identifiers, in either profile. The extensions import nothing
// themselves, and no import command is implemented (neither
// GL_EXT_memory_object_fd nor GL_EXT_semaphore_fd is advertised): a memory
// object never has memory, so every storage command that names one generates
// INVALID_OPERATION, and a semaphore name never becomes a semaphore, so the
// wait and signal commands generate INVALID_VALUE. The texture parameter
// TEXTURE_TILING_EXT and the tiling queries of GetInternalformativ are not
// accepted yet (INVALID_ENUM); a tiling would take effect only on storage
// from a memory object. While a function is false its name is not
// advertised, its shading-language macro is undefined, appglGetProcAddress
// resolves its commands to null and each returns at once if called through
// its exported symbol; the two unsigned byte queries and NUM_DEVICE_UUIDS_EXT
// follow extExternalObjectsRequested, which is true while either is.
// True unless APPGL_ADVERTISE_EXT_MEMORY_OBJECT=0.
bool extMemoryObjectRequested();
// True unless APPGL_ADVERTISE_EXT_SEMAPHORE=0.
bool extSemaphoreRequested();
bool extExternalObjectsRequested();

// GL_EXT_mesh_shader: its task and mesh stages, limits, program queries and
// drawing commands, and its name in the extension string on a device with
// Metal object and mesh functions (GLCapabilities::meshShaderStagesAvailable).
// True unless APPGL_EXT_MESH_SHADER=0. While it is false, shaders of either
// type cannot be created, none of the extension's limits is answered,
// appglGetProcAddress resolves the drawing commands to null and the name is
// not advertised.
bool meshShaderStagesRequested();

// GL_ARB_depth_clamp: the name of depth clamping, core from GL 3.2 (GL 4.6
// section 13.7; compatibility section 14.7 for the raster position), in
// either profile. True unless APPGL_ADVERTISE_ARB_DEPTH_CLAMP=0; while it
// is false the name is not advertised and its shading-language macro is
// undefined. DEPTH_CLAMP is core state and is accepted either way.
bool arbDepthClampRequested();

// GL_AMD_depth_clamp_separate: depth clamping enabled at the near and at the
// far plane separately, DEPTH_CLAMP_NEAR_AMD and DEPTH_CLAMP_FAR_AMD, in
// either profile. Enable and Disable of DEPTH_CLAMP set both, and DEPTH_CLAMP
// reads TRUE while either is enabled. True unless
// APPGL_ADVERTISE_AMD_DEPTH_CLAMP_SEPARATE=0: while it is false the name is
// not advertised, its shading-language macro is undefined and its directive
// unknown, and Enable, Disable, IsEnabled and the Get commands refuse the two
// tokens with INVALID_ENUM.
bool amdDepthClampSeparateRequested();

// GL_EXT_depth_bounds_test: the depth bounds test, in either profile:
// while DEPTH_BOUNDS_TEST_EXT is enabled a fragment is discarded where the
// depth the framebuffer holds at the fragment's position lies outside the
// bounds DepthBoundsEXT sets (DEPTH_BOUNDS_EXT). True unless
// APPGL_ADVERTISE_EXT_DEPTH_BOUNDS_TEST=0: while it is false the name is not
// advertised, its shading-language macro is undefined and its directive
// unknown, Enable, Disable, IsEnabled and the Get commands refuse the two
// tokens with INVALID_ENUM, and appglGetProcAddress returns null for
// DepthBoundsEXT, which returns at once through its exported symbol.
bool extDepthBoundsTestRequested();

// GL_KHR_texture_compression_astc_sliced_3d: three-dimensional images of the
// LDR profile's ASTC formats, each image of a level a slice of
// two-dimensional blocks (CompressedTexImage3D with target TEXTURE_3D), on a
// device with compressed volume textures. True unless
// APPGL_ADVERTISE_KHR_TEXTURE_COMPRESSION_ASTC_SLICED_3D=0; while it is
// false the name is not advertised, its shading-language macro is undefined
// and an ASTC image of TEXTURE_3D is refused with INVALID_OPERATION.
bool khrTextureCompressionAstcSliced3dRequested();

// GL_OES_texture_compression_astc: the ASTC formats of three-dimensional
// blocks (3x3x3 to 6x6x6), decoded on the GPU when an image is specified,
// beside the LDR profile, for TEXTURE_3D. False unless
// APPGL_ADVERTISE_OES_TEXTURE_COMPRESSION_ASTC=1: a desktop context does
// not list OES names. While it is false the name is not advertised and the
// twenty formats are unknown to every entry point; the extension has no
// shading-language part.
bool oesTextureCompressionAstcRequested();

// GL_3DFX_texture_compression_FXT1: COMPRESSED_RGB_FXT1_3DFX and
// COMPRESSED_RGBA_FXT1_3DFX, blocks of 8x4 texels, decoded on the GPU when
// an image is specified and compressed from the image TexImage* and
// TexSubImage* give, for TEXTURE_2D, the faces of a cube map and the layers
// of the array targets, in both profiles. While it is false the name is not
// advertised, its shading-language macro is undefined and its directive
// unknown, and the two formats are unknown to every entry point and missing
// from COMPRESSED_TEXTURE_FORMATS; the extension has no commands.
// True unless APPGL_ADVERTISE_3DFX_TEXTURE_COMPRESSION_FXT1=0.
bool tdfxTextureCompressionFxt1Requested();

// GL_EXT_texture_sRGB_R8 and GL_EXT_texture_sRGB_RG8: the internal formats
// SR8_EXT and SRG8_EXT, 8-bit red and red-green components encoded in the
// sRGB color space and decoded when sampled (GL 4.6 section 8.24), for
// TexImage* and TexStorage*, in either profile. They are not
// color-renderable. While a function is false its name is not advertised
// and its internal format is refused as one the implementation does not
// have.
// True unless APPGL_ADVERTISE_EXT_TEXTURE_SRGB_R8=0.
bool extTextureSrgbR8Requested();
// True unless APPGL_ADVERTISE_EXT_TEXTURE_SRGB_RG8=0.
bool extTextureSrgbRG8Requested();

// GL_ARB_vertex_type_10f_11f_11f_rev: the packed vertex attribute type
// UNSIGNED_INT_10F_11F_11F_REV (two 11-bit and one 10-bit unsigned float
// in one word), under the extension's name, in either profile. While it
// is false the name is not advertised and its shading-language macro is
// undefined; the type is core from GL 4.4 and is accepted either way.
// True unless APPGL_ADVERTISE_ARB_VERTEX_TYPE_10F_11F_11F_REV=0.
bool arbVertexType10f11f11fRevRequested();

// GL_INTEL_blackhole_render: while BLACKHOLE_RENDER_INTEL is enabled the
// rendering commands (GL 4.6 section 2.4: the drawing commands,
// BlitFramebuffer, Clear, ClearBuffer* and DispatchCompute*) have no
// effect; the state they set is kept. True unless
// APPGL_ADVERTISE_INTEL_BLACKHOLE_RENDER=0; while it is false the name is
// not advertised, its shading-language macro is undefined and
// Enable / Disable / IsEnabled refuse BLACKHOLE_RENDER_INTEL with
// INVALID_ENUM.
bool intelBlackholeRenderRequested();

// GL_INTEL_conservative_rasterization: CONSERVATIVE_RASTERIZATION_INTEL, a
// capability of Enable / Disable / IsEnabled (initially disabled) and of the
// simple queries, and the draw-time rule of the extension's section 14.6.4:
// while it is enabled a drawing command whose mode is not a triangle mode,
// or that draws while a polygon mode is not FILL, generates
// INVALID_OPERATION. True unless
// APPGL_ADVERTISE_INTEL_CONSERVATIVE_RASTERIZATION=0; while it is false the
// name is not advertised, its shading-language macro is undefined and its
// directive refused, and every entry point refuses the capability with
// INVALID_ENUM.
bool intelConservativeRasterizationRequested();

// GL_ARB_robustness: the reset status and the bounded queries of GL 4.5
// under their ARB names (GetGraphicsResetStatusARB, ReadnPixelsARB,
// GetnTexImageARB, GetnCompressedTexImageARB, the GetnUniform*ARB forms,
// and in a context of the compatibility profile GetnMap*ARB,
// GetnPixelMap*ARB and GetnPolygonStippleARB), with
// RESET_NOTIFICATION_STRATEGY_ARB, in either profile. The extension's
// imaging-subset commands are not supported, as ARB_imaging is not. True
// unless APPGL_ADVERTISE_ARB_ROBUSTNESS=0: while it is false the name is not
// advertised, its shading-language macro is undefined and
// appglGetProcAddress resolves the ARB names to null (ReadnPixelsARB, an
// alias in the registry, excepted); the core commands are there either way.
bool arbRobustnessRequested();

// GL_ARB_shadow and GL_EXT_shadow_funcs: the depth texture comparison of
// fixed-function texture lookups (GL 4.6 compatibility section 8.23.1),
// TEXTURE_COMPARE_MODE with COMPARE_R_TO_TEXTURE and the eight functions
// of TEXTURE_COMPARE_FUNC, in a context of the compatibility profile;
// GL_EXT_shadow_funcs requires GL_ARB_shadow. The extensions add nothing
// to the shading language. True unless APPGL_ADVERTISE_ARB_SHADOW=0 (and
// APPGL_ADVERTISE_EXT_SHADOW_FUNCS=0 for the second): while one is false
// its name is not advertised and its shading-language macro is undefined;
// the state is core and is accepted either way.
bool arbShadowRequested();
bool extShadowFuncsRequested();

// GL_NV_primitive_restart: PrimitiveRestartNV between Begin and End,
// PrimitiveRestartIndexNV, and PRIMITIVE_RESTART_NV as client state
// (Enable / DisableClientState, IsEnabled, the Get commands), all over
// the primitive restart enable and index of section 10.3.6, in a context
// of the compatibility profile (the extension's state and Begin / End
// are not in the core profile). True unless
// APPGL_ADVERTISE_NV_PRIMITIVE_RESTART=0. nvPrimitiveRestartAvailable()
// is true while the flag is on in a context of the compatibility profile:
// while it is false the name is not advertised and its shading-language
// macro is undefined, appglGetProcAddress resolves the two commands to
// null and each returns at once if called through its exported symbol,
// the client state and the Get commands refuse PRIMITIVE_RESTART_NV and
// PRIMITIVE_RESTART_INDEX_NV with INVALID_ENUM, and ArrayElement does
// not restart a primitive.
bool nvPrimitiveRestartRequested();
bool nvPrimitiveRestartAvailable();

// GL_EXT_vertex_array: VertexPointerEXT, NormalPointerEXT, ColorPointerEXT,
// IndexPointerEXT, TexCoordPointerEXT and EdgeFlagPointerEXT, which set the
// compatibility profile's fixed-function arrays (GL 4.6 compatibility section
// 10.3.3) under the extension's own sizes, types and errors, with a count
// kept as VERTEX_ARRAY_COUNT_EXT and its five siblings; ArrayElementEXT;
// DrawArraysEXT, the ten primitive types of GL 1.0 only; and GetPointervEXT,
// the six array pointers only. The enables, pointers, sizes, types and
// strides are the core state of the same numbers. The count is the number of
// elements, counting from the first, that the application promises not to
// change: nothing is cached, so every draw reads each array as it is when the
// draw is issued, the elements past the count too. extVertexArrayAvailable()
// is true while the flag is on in a context of the compatibility profile;
// while it is false the name is not advertised and its shading-language macro
// is undefined, appglGetProcAddress resolves the nine commands to null, each
// returns at once if called through its exported symbol, and the six count
// names are unknown to the Get commands.
// True unless APPGL_ADVERTISE_EXT_VERTEX_ARRAY=0.
bool extVertexArrayRequested();
bool extVertexArrayAvailable();

// GL_MESA_pack_invert: the pixel-storage parameter PACK_INVERT_MESA, with
// which an image is packed in top-to-bottom order (ReadPixels, the
// texture image queries and GetPolygonStipple), in either profile. True
// unless APPGL_ADVERTISE_MESA_PACK_INVERT=0: while it is false the name is
// not advertised and its shading-language macro is undefined, PixelStore
// and the Get commands refuse PACK_INVERT_MESA with INVALID_ENUM, and every
// image is packed bottom to top.
bool mesaPackInvertRequested();

// GL_NV_alpha_to_coverage_dither_control: AlphaToCoverageDitherControlNV and
// ALPHA_TO_COVERAGE_DITHER_MODE_NV, the kind of conversion alpha to coverage
// makes of a fragment's alpha (the extension's change to section 17.3.1 of
// GL 4.6 core), with the Get commands, in either profile. While it is false
// the name is not advertised, the state name is unknown to every entry point,
// appglGetProcAddress resolves the command to null and the command returns at
// once if called through its exported symbol. The extension adds nothing to
// the shading language.
// True unless APPGL_ADVERTISE_NV_ALPHA_TO_COVERAGE_DITHER_CONTROL=0.
bool nvAlphaToCoverageDitherControlRequested();

// GL_EXT_framebuffer_multisample_blit_scaled: SCALED_RESOLVE_FASTEST_EXT
// and SCALED_RESOLVE_NICEST_EXT, the BlitFramebuffer filters that resolve
// the samples of a multisample read framebuffer into a single-sample draw
// framebuffer and scale the image in one blit, in either profile. True
// unless APPGL_ADVERTISE_EXT_FRAMEBUFFER_MULTISAMPLE_BLIT_SCALED=0: while it
// is false the name is not advertised, its shading-language macro is
// undefined and BlitFramebuffer refuses the two filters with INVALID_ENUM.
bool extFramebufferMultisampleBlitScaledRequested();

// GL_AMD_framebuffer_multisample_advanced with the standard modes only, in
// either profile: RenderbufferStorageMultisampleAdvancedAMD and its named
// form take a number of samples and a number of storage samples, with the
// extension's errors; a renderbuffer's storage samples equal its samples
// (RENDERBUFFER_STORAGE_SAMPLES_AMD), and the supported modes
// (SUPPORTED_MULTISAMPLE_MODES_AMD) are {n, n, n} for every sample count n
// from 2 to MAX_SAMPLES that the device stores, which are also the three
// MAX_*_FRAMEBUFFER_*SAMPLES_AMD limits. Framebuffer completeness keeps the
// rule of GL 4.6 section 9.4.2, which the extension's rule equals for every
// framebuffer whose attachments have as many storage samples as samples,
// but one: the extension takes a count of 0 as 1, so that a single-sample
// image beside a renderbuffer of one sample would be complete; it stays
// FRAMEBUFFER_INCOMPLETE_MULTISAMPLE here, as in core. While the function is
// false the name is not advertised, its shading-language macro is
// undefined, appglGetProcAddress resolves the two commands to null, each
// returns at once if called through its exported symbol, and the six token
// names are unknown to the Get commands and to GetRenderbufferParameteriv.
// True unless APPGL_ADVERTISE_AMD_FRAMEBUFFER_MULTISAMPLE_ADVANCED=0.
bool amdFramebufferMultisampleAdvancedRequested();

// GL_AMD_performance_monitor, in either profile: one group of counters, the
// pipeline statistics the runtime counts for the query targets of GL 4.6
// section 4.2, each counter the count its query would make over a monitor's
// session; the monitors, their sessions and their results (the runtime's
// AppGLPerformanceMonitor.mm). The extension adds nothing to the shading
// language. While the function is false the name is not advertised, its
// shading-language macro is undefined, appglGetProcAddress resolves the
// eleven commands to null and each returns at once if called through its
// exported symbol.
// True unless APPGL_ADVERTISE_AMD_PERFORMANCE_MONITOR=0.
bool amdPerformanceMonitorRequested();

// GL_ARB_vertex_program and GL_ARB_fragment_program: the assembly program
// objects, their strings, parameters and queries, the two program modes and
// the draw route that runs the bound programs. In a context of the
// compatibility profile each name is advertised, and its target, enable and
// queries are accepted, exactly while its function here is true. True
// unless APPGL_ADVERTISE_ARB_VERTEX_PROGRAM=0 or
// APPGL_ADVERTISE_ARB_FRAGMENT_PROGRAM=0 turns that extension off.
bool arbVertexProgramRequested();
bool arbFragmentProgramRequested();
// The option profiles over the program languages, each with the language
// it extends: GL_ARB_fragment_program_shadow (the shadow texture targets of
// fragment programs), GL_NV_vertex_program2_option and
// GL_NV_fragment_program_option. With its function false an option line
// is an unknown option and the name is not advertised. True while the
// language it extends is on, unless
// APPGL_ADVERTISE_ARB_FRAGMENT_PROGRAM_SHADOW=0,
// APPGL_ADVERTISE_NV_VERTEX_PROGRAM2_OPTION=0 or
// APPGL_ADVERTISE_NV_FRAGMENT_PROGRAM_OPTION=0 turns it off.
bool arbFragmentProgramShadowRequested();
bool nvVertexProgram2OptionRequested();
bool nvFragmentProgramOptionRequested();
// GL_NV_vertex_program3: the option profile over the vertex program language
// that adds texture lookups (TEX, TXB, TXL, TXP), the address register stack
// (PUSHA, POPA) and, with GL_ARB_fragment_program_shadow, its shadow targets
// to vertex programs. It requires GL_NV_vertex_program2_option. With its
// function false the option line is an unknown option and the name is not
// advertised. True while GL_NV_vertex_program2_option is on, unless
// APPGL_ADVERTISE_NV_VERTEX_PROGRAM3=0 turns it off.
bool nvVertexProgram3Requested();
// The commands both program extensions share: appglGetProcAddress
// resolves them while either extension is requested.
bool assemblyProgramCommandsRequested();

// GL_ARB_shader_objects: the generic object commands (DeleteObjectARB,
// GetHandleARB, GetObjectParameter{fi}vARB, GetInfoLogARB,
// GetAttachedObjectsARB), whose handles carry the 32-bit name of a shader
// or program object, and the name, advertised in a context of the
// compatibility profile. True unless APPGL_ADVERTISE_ARB_SHADER_OBJECTS=0;
// while it is false appglGetProcAddress resolves the six commands to null,
// each returns at once if called through its exported symbol, and the
// name is not advertised. The extension's other commands are aliases of
// the core shader and program commands and resolve either way.
bool arbShaderObjectsRequested();

// GL_ARB_bindless_texture: texture and image handles, their residency, the
// handle uniform commands and the 64-bit vertex attribute commands, and the
// name in the extension string. True unless
// APPGL_ADVERTISE_ARB_BINDLESS_TEXTURE=0: while it is false appglGetProcAddress
// resolves the commands to null, each command returns at once if called
// through its exported symbol, and the front end refuses the extension's
// directive and leaves its macro undefined, as for a name the implementation
// does not have.
bool bindlessTextureRequested();

// GL_EXT_fog_coord: the fog coordinate of the compatibility profile (GL 4.6
// compatibility sections 10.2.2 and 16.4) under the extension's name, in a
// context of the compatibility profile. True unless
// APPGL_ADVERTISE_EXT_FOG_COORD=0; while it is false the name is not
// advertised and its shading-language macro is undefined. The commands and
// tokens are the compatibility profile's own and stay as they are.
bool extFogCoordRequested();

// GL_NV_compute_shader_derivatives: derivatives and implicit level-of-detail
// lookups in compute shaders over 2x2 invocation groups
// (derivative_group_quadsNV, derivative_group_linearNV), in either profile.
// True unless APPGL_ADVERTISE_NV_COMPUTE_SHADER_DERIVATIVES=0; while it is
// false the name is not advertised, its shading-language macro is undefined,
// its directive is refused and DispatchComputeGroupSizeARB checks no
// derivative group.
bool nvComputeShaderDerivativesRequested();

// GL_NV_fog_distance: FOG_DISTANCE_MODE_NV selects how the fixed-function
// fog distance is computed (eye radial, eye plane, eye plane absolute), in a
// context of the compatibility profile. True unless
// APPGL_ADVERTISE_NV_FOG_DISTANCE=0; while it is false the name is not
// advertised, Fog and the Get commands refuse FOG_DISTANCE_MODE_NV with
// INVALID_ENUM, and the distance is the eye plane absolute one.
bool nvFogDistanceRequested();

// GL_NV_packed_depth_stencil: the pixel format DEPTH_STENCIL_NV and the packed
// type UNSIGNED_INT_24_8_NV, whose values are those of the core DEPTH_STENCIL
// and UNSIGNED_INT_24_8 (DrawPixels, ReadPixels and CopyPixels of depth and
// stencil pairs and the texture image commands: GL 4.6 compatibility sections
// 8.4.4, 18.1.4, 18.2 and 18.3.1), under the extension's name in a context of
// the compatibility profile. The extension adds nothing to the shading
// language.
// True unless APPGL_ADVERTISE_NV_PACKED_DEPTH_STENCIL=0: while it is false
// the name is not advertised and its shading-language macro is undefined;
// the format and type are core and are accepted either way.
bool nvPackedDepthStencilRequested();

// GL_NV_copy_depth_to_color: the CopyPixels types DEPTH_STENCIL_TO_RGBA_NV and
// DEPTH_STENCIL_TO_BGRA_NV, with which CopyPixels takes the depth and stencil
// values of the read framebuffer as a ReadPixels of DEPTH_STENCIL groups takes
// them, packs each pair as UNSIGNED_INT_24_8, unpacks it as
// UNSIGNED_INT_8_8_8_8 of format RGBA or BGRA, and writes the colours to the
// draw framebuffer as a colour CopyPixels writes them (the extension's change
// to section 4.3.3 of OpenGL 1.2.1), in a context of the compatibility
// profile. It requires GL_NV_packed_depth_stencil and is false while that is.
// nvCopyDepthToColorAvailable() is true while it is true in a context of the
// compatibility profile: while that is false the name is not advertised, its
// shading-language macro is undefined and CopyPixels refuses the two types
// with INVALID_ENUM.
// True unless APPGL_ADVERTISE_NV_COPY_DEPTH_TO_COLOR=0.
bool nvCopyDepthToColorRequested();
bool nvCopyDepthToColorAvailable();

// GL_ARB_pipeline_statistics_query: the eleven pipeline statistics query
// targets (VERTICES_SUBMITTED to CLIPPING_OUTPUT_PRIMITIVES, GL 4.6
// section 4.2) under the extension's name, in either profile. The targets
// are core and are accepted either way, and the extension adds nothing to
// the shading language. FRAGMENT_SHADER_INVOCATIONS counts the fragment
// functions' invocations on the GPU. TESS_EVALUATION_SHADER_INVOCATIONS
// counts one for each patch, not one for each invocation, and a draw
// with a geometry stage adds only to the two geometry counts. While it is
// false the name is not advertised, its shading-language macro is
// undefined and a directive that requires it fails.
// True unless APPGL_ADVERTISE_ARB_PIPELINE_STATISTICS_QUERY=0.
bool arbPipelineStatisticsQueryRequested();

// GL_ARB_point_sprite: point sprites (GL 4.6 compatibility section
// 14.4.1), the POINT_SPRITE enable, the COORD_REPLACE texture
// environment of each unit and POINT_SPRITE_COORD_ORIGIN, under the
// extension's name in a context of the compatibility profile. While it
// is false the name is not advertised and its shading-language macro is
// undefined; the state is the compatibility profile's own and is
// accepted either way.
// True unless APPGL_ADVERTISE_ARB_POINT_SPRITE=0.
bool arbPointSpriteRequested();

// GL_ARB_point_parameters: the distance attenuation, the size bounds and
// the fade threshold of points (GL 4.6 compatibility section 14.4), under
// the extension's name in a context of the compatibility profile. While
// it is false the name is not advertised and its shading-language macro
// is undefined; PointParameter is core and is accepted either way.
// True unless APPGL_ADVERTISE_ARB_POINT_PARAMETERS=0.
bool arbPointParametersRequested();

// GL_NV_texture_env_combine4: the COMBINE4_NV texture function of a
// texture environment, Arg0 * Arg1 + Arg2 * Arg3 for ADD and the same less
// 0.5 for ADD_SIGNED, its fourth argument's source and operand
// (SOURCE3_RGB_NV, SOURCE3_ALPHA_NV, OPERAND3_RGB_NV, OPERAND3_ALPHA_NV), and
// ZERO as a source of every argument of COMBINE and COMBINE4_NV, in a
// context of the compatibility profile. While it is false the name is not
// advertised, its shading-language macro is undefined and its directive
// unknown, and the texture environment commands refuse COMBINE4_NV, the
// four names and the ZERO source with INVALID_ENUM.
// True unless APPGL_ADVERTISE_NV_TEXTURE_ENV_COMBINE4=0.
bool nvTextureEnvCombine4Requested();

// GL_EXT_texture_lod_bias: the level-of-detail bias of a texture unit
// (TEXTURE_FILTER_CONTROL, GL 4.6 compatibility sections 8.14.1 and
// 16.1) and MAX_TEXTURE_LOD_BIAS, under the extension's name in a
// context of the compatibility profile. While it is false the name is
// not advertised and its shading-language macro is undefined; the state
// is accepted either way.
// True unless APPGL_ADVERTISE_EXT_TEXTURE_LOD_BIAS=0.
bool extTextureLodBiasRequested();

// GL_ATI_envmap_bumpmap: environment-mapped bump mapping in the texture
// environment. A unit whose COMBINE_RGB is BUMP_ENVMAP_ATI holds a bump map
// of (du, dv) texels; each texel, fetched at the unit's own coordinates and
// rotated by the unit's BUMP_ROT_MATRIX_ATI, offsets the (s, t) of the
// lookup of the unit BUMP_TARGET_ATI names, and the bump unit passes the
// previous result on. TexBumpParameter{i,f}vATI set the rotation and
// GetTexBumpParameter{i,f}vATI return it, its size (4), the number of bump
// units and the units (TEXTURE0 and TEXTURE1, the fixed-function units);
// TexImage2D takes the DUDV_ATI and DU8DV8_ATI internal formats, stored as
// RG8_SNORM, and the DUDV_ATI format, and GetTexImage the DUDV_ATI format.
// atiEnvmapBumpmapAvailable() is true while the flag is on in a context of
// the compatibility profile; while it is false the name is not advertised,
// its shading-language macro is undefined and its directive unknown,
// appglGetProcAddress resolves the four commands to null, each returns at
// once if called through its exported symbol, and TexEnv, TexImage2D and
// GetTexImage refuse the extension's tokens with INVALID_ENUM.
// True unless APPGL_ADVERTISE_ATI_ENVMAP_BUMPMAP=0.
bool atiEnvmapBumpmapRequested();
bool atiEnvmapBumpmapAvailable();

// GL_ATI_fragment_shader: fragment shaders of a register machine of one or
// two passes (the extension's section 3.8.11). GenFragmentShadersATI,
// BindFragmentShaderATI and DeleteFragmentShaderATI manage the shader
// objects; BeginFragmentShaderATI and EndFragmentShaderATI enclose a
// definition of PassTexCoordATI, SampleMapATI, ColorFragmentOp[1..3]ATI and
// AlphaFragmentOp[1..3]ATI instructions with every error of the text;
// SetFragmentShaderConstantATI sets a constant of the context or, inside a
// definition, of the shader; FRAGMENT_SHADER_ATI is an enable and a state
// value, and the queries the text keeps for compatibility (six registers,
// eight constants, two passes, eight instructions a pass, sixteen in all,
// three interpolator and loopback components, colour and alpha paired)
// answer the Get commands. atiFragmentShaderAvailable() is true while the
// flag is on in a context of the compatibility profile; while it is false
// the name is not advertised, its shading-language macro is undefined and
// its directive unknown, appglGetProcAddress resolves the fourteen commands
// to null, each returns at once if called through its exported symbol, and
// Enable, Disable, IsEnabled and the Get commands refuse the extension's
// state values with INVALID_ENUM.
// True unless APPGL_ADVERTISE_ATI_FRAGMENT_SHADER=0.
bool atiFragmentShaderRequested();
bool atiFragmentShaderAvailable();

// GL_AMD_seamless_cubemap_per_texture: TEXTURE_CUBE_MAP_SEAMLESS as a
// parameter of cube map textures and of sampler objects, with which the
// lookups of a cube map are seamless while the global enable of the same
// name is off (GL 4.6 section 8.13.1), in either profile. True unless
// APPGL_ADVERTISE_AMD_SEAMLESS_CUBEMAP_PER_TEXTURE=0: while it is false the
// name is not advertised, its shading-language macro is undefined and the
// texture and sampler commands refuse the parameter with INVALID_ENUM.
bool amdSeamlessCubemapPerTextureRequested();

// GL_ARB_vertex_array_bgra: BGRA as the size of a generic vertex array and of
// the colour and secondary colour arrays (four values per element, read in
// memory as blue, green, red and alpha: GL 4.6 core section 10.3.2,
// compatibility section 10.3.3), core from GL 3.2, under the extension's
// name in either profile. While it is false the name is not advertised and
// its shading-language macro is undefined; the size is accepted either way.
// True unless APPGL_ADVERTISE_ARB_VERTEX_ARRAY_BGRA=0.
bool arbVertexArrayBgraRequested();

// GL_EXT_vertex_array_bgra: the same component ordering under the EXT name,
// in either profile. While it is false the name is not advertised and its
// shading-language macro is undefined; the size is accepted either way.
// True unless APPGL_ADVERTISE_EXT_VERTEX_ARRAY_BGRA=0.
bool extVertexArrayBgraRequested();

// GL_EXT_bgra: the pixel formats BGR and BGRA, whose groups hold blue, green
// and red, and blue, green, red and alpha. The extension's text adds them to
// DrawPixels, ReadPixels, TexImage1D, TexImage2D and GetTexImage; they are
// core from GL 1.2, and GL 4.6 takes them in every command with a colour
// format (core table 8.3, compatibility table 8.8). The name is listed in
// either profile; DrawPixels is a command of the compatibility profile
// only. The extension adds nothing to the shading language. While it is
// false the name is not advertised and its shading-language macro is
// undefined; the formats are accepted either way.
// True unless APPGL_ADVERTISE_EXT_BGRA=0.
bool extBgraRequested();

// GL_NV_shader_atomic_int64: the atomic memory functions on 64-bit signed and
// unsigned integers in buffer and shared variables, made under a lock word (a
// shared variable's under its workgroup's lock, buffer memory's under a lock
// of the process's lock table, chosen by the address) by a compute program; a
// program of another kind with such a function fails to link. False unless
// APPGL_ADVERTISE_NV_SHADER_ATOMIC_INT64=1: while it is false the name is not
// advertised, and the front end refuses the extension's directive and leaves
// its macro undefined, as for a name the implementation does not have.
bool nvShaderAtomicInt64Requested();

// GL_NV_shader_atomic_float: atomicAdd and atomicExchange on single-precision
// floats in buffer and shared variables, and imageAtomicAdd and
// imageAtomicExchange on float images. In threadgroup memory the translated
// stages make both of the 32-bit unsigned atomics on the value's bits. In
// device memory (a buffer, or the buffer behind an emulated image atomic) the
// exchange is the 32-bit unsigned exchange of the value's bits and the add is
// Metal's float add. A fragment shader's add on one buffer word, by constant
// indices at the top level of main, in a draw into a target of one sample, is
// made once for each SIMD group of the group's sum, each invocation returning
// the value before that add plus the values of the invocations before it;
// where a partial sum rounds, the group's values round together. On a target
// of more than one sample each invocation makes its own add. True unless
// APPGL_ADVERTISE_NV_SHADER_ATOMIC_FLOAT=0:
// while it is false the name is not advertised, and the front end refuses the
// extension's directive and leaves its macro undefined.
bool nvShaderAtomicFloatRequested();

// GL_INTEL_shader_atomic_float_minmax: atomicMin, atomicMax, atomicExchange
// and atomicCompSwap on single-precision floats in buffer and shared
// variables. The minimum and maximum keep a signaling NaN operand (the stored
// one first) and give the other operand for a quiet NaN; the compare-exchange
// compares as floating-point values (no NaN is equal, the two zeros are).
// True unless APPGL_ADVERTISE_INTEL_SHADER_ATOMIC_FLOAT_MINMAX=0: while it is
// false the name is not advertised, and the front end refuses the extension's
// directive and leaves its macro undefined.
bool intelShaderAtomicFloatMinmaxRequested();

// GL_EXT_shader_framebuffer_fetch: a fragment output declared inout holds,
// on entry to the fragment shader, the value last written to its colour
// attachment at the fragment's sample, coherently with every earlier
// fragment (the extension's changes to the OpenGL ES 3.0 shader outputs,
// which apply from GL 3.0), in either profile. True unless
// APPGL_ADVERTISE_EXT_SHADER_FRAMEBUFFER_FETCH=0: while it is false the
// name is not advertised and the front end refuses its directive, in an
// ES-profile source too, and leaves its macro undefined. The extension's
// gl_LastFragData (GLSL 1.10 / 1.20, ESSL 1.00) is not provided by either
// name: a shader that names it is refused as for an undeclared name.
bool extShaderFramebufferFetchRequested();

// GL_EXT_shader_framebuffer_fetch_non_coherent: the same read for an output
// declared layout(noncoherent) inout, and FramebufferFetchBarrierEXT, in
// either profile. Every read is coherent here (the extension's issue 9), so
// the command has nothing to do. True unless
// APPGL_ADVERTISE_EXT_SHADER_FRAMEBUFFER_FETCH_NON_COHERENT=0: while it is
// false the name is not advertised, the front end refuses its directive and
// leaves its macro undefined, appglGetProcAddress resolves the command to
// null and the command returns at once if called through its exported
// symbol. FRAGMENT_SHADER_DISCARDS_SAMPLES_EXT is a state value while
// either name is advertised.
bool extShaderFramebufferFetchNonCoherentRequested();

// GL_ARM_shader_framebuffer_fetch_depth_stencil: gl_LastFragDepthARM and
// gl_LastFragStencilARM hold, on entry to the fragment shader, the values
// the depth and stencil buffers hold at the fragment's sample, in either
// profile. True unless
// APPGL_ADVERTISE_ARM_SHADER_FRAMEBUFFER_FETCH_DEPTH_STENCIL=0: while it is
// false the name is not advertised and the front end refuses its directive,
// in an ES-profile source too, and leaves its macro undefined, so no
// fragment function reads the depth or stencil buffer.
bool armShaderFramebufferFetchDepthStencilRequested();

// GL_EXT_shader_image_load_store: image units and the shading-language image
// functions under the extension's names, over the image load and store of GL
// 4.6 (section 8.26; GLSL 4.60 section 8.12), in either profile.
// BindImageTextureEXT is BindImageTexture with an int format, MemoryBarrierEXT
// is MemoryBarrier, and the extension's tokens are the core values of the same
// numbers. A shader that enables the name has the image types, the size
// layouts size1x8 to size4x32 on image uniforms (each the format of that size
// for the image's data type), coherent, volatile and restrict,
// memoryBarrier(), early_fragment_tests, and imageAtomicIncWrap and
// imageAtomicDecWrap on unsigned integer images. While it is false the name is
// not advertised, the front end refuses the extension's directive and leaves
// its macro undefined, appglGetProcAddress resolves the two commands to null
// and each returns at once if called through its exported symbol.
// True unless APPGL_ADVERTISE_EXT_SHADER_IMAGE_LOAD_STORE=0.
bool extShaderImageLoadStoreRequested();

// GL_ARB_sample_locations: the programmable sample locations of every
// framebuffer (FramebufferSampleLocationsfvARB and its named form, the
// FRAMEBUFFER_PROGRAMMABLE_SAMPLE_LOCATIONS_ARB and
// FRAMEBUFFER_SAMPLE_LOCATION_PIXEL_GRID_ARB parameters, which the default
// framebuffer takes too), the queries of the grid, the table and the
// subpixel precision, the programmable locations of GetMultisamplefv, and
// EvaluateDepthValuesARB, in either profile. Metal rasterizes a render pass
// at positions on a grid of sixteenths, so the precision is 4 bits and the
// grid is one pixel. While it is false the name is not advertised, the
// parameter and query names are unknown to every entry point,
// appglGetProcAddress resolves the three commands to null and each returns
// at once if called through its exported symbol. The extension adds
// nothing to the shading language.
// True unless APPGL_ADVERTISE_ARB_SAMPLE_LOCATIONS=0.
bool arbSampleLocationsRequested();

// GL_ARB_post_depth_coverage: layout(post_depth_coverage) in, under which
// gl_SampleMaskIn holds the samples that pass the early depth and stencil
// tests (it turns the early fragment tests on), and the SPIR-V extension
// SPV_KHR_post_depth_coverage of GL_SPIR_V_EXTENSIONS, in either profile.
// The extension adds no command and no token. While it is false the name
// is not advertised, its shading-language macro is undefined, its
// directive unknown and the layout qualifier refused, and the SPIR-V
// extension is not listed.
// True unless APPGL_ADVERTISE_ARB_POST_DEPTH_COVERAGE=0.
bool arbPostDepthCoverageRequested();

// GL_EXT_window_rectangles: WindowRectanglesEXT and the window rectangles
// it sets, state of the scissor group (the extension's section 17.3.X and
// New State), with the three state values and the indexed box of the Get
// commands, in either profile. While it is false the name is not
// advertised, the state names are unknown to every entry point,
// appglGetProcAddress resolves the command to null and the command returns
// at once if called through its exported symbol. The extension adds
// nothing to the shading language.
// True unless APPGL_ADVERTISE_EXT_WINDOW_RECTANGLES=0.
bool extWindowRectanglesRequested();

// GL_NV_fill_rectangle: the polygon mode FILL_RECTANGLE_NV, under which a
// triangle is rasterized as its window-aligned bounding box after the last
// vertex processing stage (the extension's changes to section 14.6.4), and
// the error of Begin and of every drawing command when only one of the
// front and back modes is FILL_RECTANGLE_NV, in either profile. While it is
// false the name is not advertised and PolygonMode refuses the mode as an
// unknown name (INVALID_ENUM). The extension adds no command and nothing to
// the shading language.
// True unless APPGL_ADVERTISE_NV_FILL_RECTANGLE=0.
bool nvFillRectangleRequested();

// GL_NV_viewport_swizzle: ViewportSwizzleNV and the swizzle of each viewport
// it sets, state of the viewport group (the extension's section 13.X and New
// State), with its four components by the indexed Get commands, in either
// profile. While it is false the name is not advertised, the state names are
// unknown to every entry point, appglGetProcAddress resolves the command to
// null and the command returns at once if called through its exported
// symbol, so every viewport keeps the swizzle that changes nothing. The
// extension adds nothing to the shading language.
// True unless APPGL_ADVERTISE_NV_VIEWPORT_SWIZZLE=0.
bool nvViewportSwizzleRequested();

// GL_EXT_texture_sRGB_decode: TEXTURE_SRGB_DECODE_EXT, a parameter of
// texture and sampler objects, in either profile: with SKIP_DECODE_EXT a
// lookup returns the stored components of a texture of an sRGB format
// (the view of its storage in the format without the decode). While it
// is false the name is not advertised, the parameter is an unknown name to
// every entry point, and SRGB_DECODE_ARB answers NONE.
// True unless APPGL_ADVERTISE_EXT_TEXTURE_SRGB_DECODE=0.
bool extTextureSRGBDecodeRequested();

// Resolve the launch-time advertising controls once per process. The snapshot
// is also the audit surface used by the focused probe and conformance preflight.
const ExtensionAdvertisingSnapshot& extensionAdvertisingSnapshot();

}  // namespace appgl::extensions
