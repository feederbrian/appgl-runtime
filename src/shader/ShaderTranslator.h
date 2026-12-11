#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../../include/AppGL/glcorearb.h"

namespace appgl {

inline constexpr std::uint32_t kTextureReductionModeSampleYFlipBit = 0x80000000u;
// GL_TEXTURE_RECTANGLE colour attachments are sampled with UNNORMALIZED
// texel coordinates (GLContext.mm sets normalizedCoordinates = NO), so the
// normalized `1.0 - y` reflection cannot express their flip. They need a
// reflection in absolute texel space, `H - y`, which is what this second
// bit selects. See kMsFetchFlipYHelper for the multisample analogue.
inline constexpr std::uint32_t kTextureReductionModeSampleYFlipRectBit = 0x40000000u;
// With either reflection above, a lookup that filters NEAREST at every
// level of detail (its minification and magnification filters both
// NEAREST, no mipmaps) takes the texel floor(t) of the half-open interval
// [k, k + 1) (GL 4.6 core section 8.14.2). The reflected coordinate h - t
// turns that interval over, so at an exact texel boundary t = k it would
// select the row below. This bit asks for the centre of the mirrored texel
// instead, h - 1 - floor(t) + 1/2; a LINEAR lookup keeps the reflected
// coordinate, whose footprint and weights are already GL's.
inline constexpr std::uint32_t kTextureReductionModeSampleNearestBit = 0x20000000u;
// A texel fetch (texelFetch: the MSL read of a sampled texture) addresses
// integer rows of one level, which neither reflection above expresses, and
// names that level itself (GL 4.6 core section 11.1.3.2: the level is the
// lod argument added to the base level). The row order is recorded per
// level, and the levels of one texture can differ: a draw into one level
// of a texture whose other levels were uploaded stores that level alone in
// the render orientation. So the fetches carry one bit per level: bit
// kTextureReductionModeFetchLevelShift + i makes a fetch of the level i
// above the first sampled one read row h - 1 - y, h being that level's
// height. Levels past the last bit share it (at the largest texture size,
// levels of at most four rows). The mode itself is the low sixteen bits
// of the word.
inline constexpr std::uint32_t kTextureReductionModeFetchLevelShift = 16u;
inline constexpr std::uint32_t kTextureReductionModeFetchLevelCount = 13u;
inline constexpr std::uint32_t kTextureReductionModeFetchLevelMask = 0x1fff0000u;
inline constexpr std::uint32_t kTextureReductionModeMask = 0x0000ffffu;

// GL_MAX_FRAGMENT_UNIFORM_COMPONENTS: the space for the fragment stage's
// default-block uniforms (GL 4.6 core section 7.6, table 7.4; table 23.61
// sets the minimum at 1,024), and a quarter of it
// GL_MAX_FRAGMENT_UNIFORM_VECTORS. Both places that publish it read this
// one value: the glGet table (GLCapabilities.mm) and the front end's
// resource table (ShaderTranslator.cpp), from which the front end declares
// gl_MaxFragmentUniformComponents and gl_MaxFragmentUniformVectors (GLSL
// 4.60 section 7.3). A fragment function reads the default block from
// Metal's constant address space: up to 4 KB the draw passes it inline,
// above that from a buffer, whose size only the device's buffer length
// bounds. A fragment default block of 8,192 components, a vec4 array
// filling it, reads back every element. With the vertex stage's 4,096
// components, a program filling both stages with vec4 arrays takes 3,072
// of the 4,095 uniform locations.
inline constexpr int kMaxFragmentUniformComponents = 8192;

// GL_MAX_GEOMETRY_INPUT_COMPONENTS: the number of components of input
// variables a geometry shader can read (GL 4.6 core section 11.3.4.4;
// table 23.60 sets the minimum at 64). Both places that publish it read
// this one value: the glGet table (GLCapabilities.mm) and the front end's
// resource table (ShaderTranslator.cpp), from which the front end declares
// the built-in constant gl_MaxGeometryInputComponents that reports this
// limit to a shader (GLSL 4.60 section 7.3) and bounds the explicit input
// locations of the geometry stage by a quarter of it (GLSL 4.60 section
// 4.4.1). The runtime emulates the geometry stage: the stage before it
// hands it each vertex's outputs as a record in memory, so its inputs
// meet no limit of the raster interface. 128 is the output limit of the
// vertex and tessellation evaluation stages, so every component they may
// write can reach the geometry stage.
inline constexpr int kMaxGeometryInputComponents = 128;

// POINT_SIZE_RANGE and ALIASED_POINT_SIZE_RANGE: the point sizes the
// implementation draws (GL 4.6 core section 14.4.1; Metal draws up to
// 511). In program point size mode the size of a point is the
// gl_PointSize the last vertex processing stage writes, clamped to this
// range (section 14.4). The glGet table (GLCapabilities.mm) answers it, and
// the functions that hand a written size to the rasterizer clamp to it: the
// translator's vertex and mesh functions (spirvToMSL) and the vertex
// function that replays emulated geometry or tessellation output
// (synthesisePassThroughVertexMSL).
inline constexpr float kPointSizeRangeMin = 1.0f;
inline constexpr float kPointSizeRangeMax = 256.0f;

// GL_EXT_shader_framebuffer_fetch: the front end reads the value a fragment
// output declared inout holds on entry from an input attachment named this
// prefix and the output's name, and the translator makes it a [[color(n)]]
// input of the fragment function (spirvToMSL). A function that holds one
// reads its colour attachments: its draws take the routes that place each
// read at its output's colour attachment (the frame graph's
// placeFramebufferFetchReads).
inline constexpr std::string_view kFramebufferFetchReadPrefix = "appgl_LastFragColor_";
inline bool fragmentMslReadsColorAttachments(const std::string& fragmentMsl) {
    return fragmentMsl.find(kFramebufferFetchReadPrefix) != std::string::npos;
}

// GL_ARM_shader_framebuffer_fetch_depth_stencil: the front end reads the
// values gl_LastFragDepthARM and gl_LastFragStencilARM hold on entry from
// input attachments of these names, which the translator makes [[color(n)]]
// inputs of the fragment function at indices no colour attachment has. A
// function that holds one reads the depth or the stencil buffer: its draws
// take the route that gives each read a colour attachment holding the
// buffer's values (the frame graph's depth and stencil mirrors).
inline constexpr std::string_view kFramebufferFetchDepthRead = "appgl_LastFragDepthARM";
inline constexpr std::string_view kFramebufferFetchStencilRead = "appgl_LastFragStencilARM";
inline bool fragmentMslReadsDepthOrStencilAttachment(const std::string& fragmentMsl) {
    return fragmentMsl.find(kFramebufferFetchDepthRead) != std::string::npos ||
           fragmentMsl.find(kFramebufferFetchStencilRead) != std::string::npos;
}
// A function that reads a colour, depth or stencil attachment: every read's
// name begins with this stem.
inline constexpr std::string_view kFramebufferFetchReadStem = "appgl_LastFrag";
inline bool fragmentMslReadsAttachments(const std::string& fragmentMsl) {
    return fragmentMsl.find(kFramebufferFetchReadStem) != std::string::npos;
}

// Metal exposes 31 buffer slots per shader stage (indices 0..30). Vertex
// buffers must live in the low half so they fit MTLVertexDescriptor's
// bufferIndex range, with uniform/storage buffers stacked above them. This
// must stay in lockstep with kVertexBufferBase in MetalVertexDescriptorBuilder.mm.
struct BindingMap {
    std::uint32_t vertexBufferBase = 0;    // [ 0..16) — VBOs
    std::uint32_t uniformBufferBase = 16;  // [16..28) — UBOs
    std::uint32_t storageBufferBase = 28;  // [28..30) — SSBOs (GL 4.3+, deferred)
    // Direct Metal buffer slot for GL atomic counter binding 0. Graphics
    // keeps the legacy range, while compute repacks it around SSBO/UBO use.
    std::uint32_t atomicCounterBufferBase = 22;
    std::uint32_t multisampleStorageImageSampleBuffer = 30;
    // SPIRV-Cross emulates image atomics on pre-MSL-3.1 storage images
    // with a secondary `device atomic_* [[buffer(N)]]` argument. Keep the
    // small direct-binding CTS path out of vertex-buffer slot 0 and away
    // from the SSBO tail; active image-atomic users are packed densely.
    std::uint32_t storageImageAtomicBufferBase = 24;
    std::uint32_t textureBase = 0;         // [ 0..48) — sampled textures (GL_MAX_TEXTURE_IMAGE_UNITS)
    std::uint32_t samplerBase = 0;         // sampler state slots track textureBase 1:1
    // Storage images (imageLoad/imageStore) must live in a Metal
    // texture-slot range DISJOINT from sampled textures, otherwise a
    // shader with both `sampler2D s` at glBinding 0 and `image2D i` at
    // glBinding 0 (the GL binding namespaces are independent) lands
    // both at MSL `texture2d<T>[[texture(0)]]`. Metal only exposes one
    // texture slot pool per stage, so we partition it: slots 0..47 for
    // sampled, 48..63 for storage images (GL_MAX_IMAGE_UNITS = 16,
    // advertised in GLCapabilities.mm). Apple7+ supports 128 texture
    // arguments per stage, so 48+16=64 sits well inside the budget.
    // Fixes `shading_language_420pack.binding_samplers_texture_type_*`
    // and `layout_location.image_*` variants that declared colliding
    // glBindings.
    std::uint32_t storageImageBase = 48;
};

// Compute pipelines have no vertex inputs, so the low Metal buffer slots
// (normally reserved for VBOs on graphics pipelines) are free. SSBOs still
// allocate sequentially from slot 0; the CTS max-resource path pairs the GL
// minimum of 8 SSBOs with 8 atomic counter buffers, so compute reserves
// atomics at [8..16), the default-uniform push constant at 16, and UBOs
// above it at [17..30).
inline BindingMap makeComputeBindingMap() {
    BindingMap m;
    m.storageBufferBase = 0;   // SSBOs start at the low compute slots
    m.atomicCounterBufferBase = 8;  // [ 8..16) — atomic counter buffers
    m.uniformBufferBase = 16;  // [16..31) — default uniform (16) + UBOs (17..30)
    m.vertexBufferBase = 0;    // unused for compute
    m.multisampleStorageImageSampleBuffer = 30;
    return m;
}

// GL_EXT_mesh_shader: the object (task) and mesh functions of a mesh pipeline
// have no vertex inputs either, so they take the compute stage's buffer
// slots: storage blocks from slot 0, the default uniform block at 16 and the
// uniform blocks after it. The fragment function of a mesh pipeline keeps the
// graphics map, as in every other program.
inline BindingMap makeMeshStageBindingMap() {
    return makeComputeBindingMap();
}

// F74: Metal accepts [[attribute(N)]] for N in 0..30 while GL advertises 32
// vertex attributes. finalizeVertexAttributeBudget() gives an input its own
// Metal attribute index when its (lowered) location cannot be used directly,
// or pulls it from its vertex buffer in the shader when more than 31 Metal
// attributes are needed. `location` stays the lowered-location layout key.
inline constexpr std::uint32_t kVertexAttributeIndexSameAsLocation = 0xFFFFFFFFu;
inline constexpr std::uint32_t kVertexAttributeIndexPulled = 0xFFFFFFFEu;
// An inactive reflected input at a location Metal cannot address; the vertex
// descriptor skips it.
inline constexpr std::uint32_t kVertexAttributeIndexInactive = 0xFFFFFFFDu;
inline constexpr std::uint32_t kMaxVertexPulls = 8u;

// The GL name of one instance of a block array by its row-major linear
// index: `b[i][j]` for the dimensions {N, M} (the last subscript varies
// fastest, as the translated access chains index the flattened array),
// `b[k]` when the dimensions are unknown or there is only one.
inline std::string blockArrayInstanceName(const std::string& baseName,
                                          const std::vector<std::uint32_t>& dimensions,
                                          std::uint32_t linearIndex) {
    if (dimensions.size() < 2) {
        return baseName + "[" + std::to_string(linearIndex) + "]";
    }
    std::vector<std::uint32_t> indices(dimensions.size(), 0u);
    std::uint32_t remain = linearIndex;
    for (std::size_t rev = dimensions.size(); rev > 0; --rev) {
        const std::uint32_t dim = dimensions[rev - 1] > 0 ? dimensions[rev - 1] : 1u;
        indices[rev - 1] = remain % dim;
        remain /= dim;
    }
    std::string out = baseName;
    for (std::uint32_t index : indices) {
        out += "[" + std::to_string(index) + "]";
    }
    return out;
}

struct ShaderReflection {
    struct VertexInput {
        GLuint location = 0;
        GLuint sourceLocation = 0;
        GLenum type = 0;
        std::string name;
        bool containsFp64 = false;
        // Metal [[attribute(N)]] index, or one of the sentinels above.
        std::uint32_t attributeIndex = kVertexAttributeIndexSameAsLocation;
        // Row of this input in the per-draw pull table (pulled inputs only).
        std::uint8_t pullOrdinal = 0;
    };

    // Describes one member inside a UBO / push-constant block.  The offset
    // and size follow the GPU-side std140 / Metal buffer layout, which may
    // differ from the tightly packed GL uniform values (e.g. mat3 = 48
    // bytes on the GPU vs. 36 bytes in GL, vec3 columns padded to 16).
    struct UniformMember {
        std::string name;
        std::size_t offset = 0;   // byte offset within the struct
        std::size_t size = 0;     // byte size (includes column padding)
        GLenum type = 0;          // GL type (GL_FLOAT_MAT4, GL_FLOAT_VEC3…)
        bool isRowMajor = false;  // SPIR-V DecorationRowMajor for matrices
        std::uint32_t arraySize = 0; // >0 if the member is an array (element count)
        // True if the GLSL declaration was an array — including
        // unbounded-array SSBO members (`vec4 data[];`) where
        // `arraySize` stays 0. GL 4.6 §7.3.1 says such members
        // report their resource name with the "[0]" suffix, so
        // we need this flag to distinguish them from non-array
        // members. Sized arrays have arraySize > 0 AND isArray.
        bool isArray = false;
        // Byte stride between consecutive array elements
        // (`GL_ARRAY_STRIDE`). For non-array members, 0. SPIR-V's
        // DecorationArrayStride on the member slot maps 1:1.
        GLint arrayStride = 0;
        // Byte stride between matrix columns (row_major) or rows
        // (column_major) (`GL_MATRIX_STRIDE`). For non-matrix
        // members, 0.
        GLint matrixStride = 0;
        // GL 4.6 §7.3.1 `GL_TOP_LEVEL_ARRAY_SIZE`: for an SSBO
        // buffer variable, the array size of the top-level block
        // member that contains it. `buffer B { UU a[3]; }` has
        // every leaf of `a[i].…` reporting top_level=3;
        // `buffer B { mat4 b; }` has b reporting 1.
        // Default 1 (non-array / scalar top).
        GLint topLevelArraySize = 1;
        // GL 4.6 §7.3.1 `GL_TOP_LEVEL_ARRAY_STRIDE`: byte stride
        // between consecutive top-level array elements. Non-zero
        // only when the member is inside a top-level array. CTS
        // `top-level-array` asserts > 0 for a multi-dim SSBO leaf.
        GLint topLevelArrayStride = 0;
        bool containsFp64 = false;
    };

    struct ResourceBinding {
        GLuint glBinding = 0;
        GLint uniformLocation = -1;
        GLenum glType = 0;
        std::uint32_t arraySize = 1;
        std::uint32_t metalBinding = 0;
        std::size_t byteSize = 0;
        std::string name;               // block type name (always)
        bool hasInstanceName = false;    // true if GLSL had an instance name
        std::uint32_t blockArraySize = 0; // >0 for `uniform B { ... } b[N]` arrays
        // Every dimension of a block array, outermost first (empty for a
        // non-array). blockArrayInstanceName() names one instance from them.
        std::vector<std::uint32_t> blockArrayDimensions;
        // Sprint 8 B Cluster F F1 Day 2 (CKPT74): tracks whether the
        // GLSL source had an explicit `layout(binding=N)` qualifier on
        // this block (true) vs glslang auto-assigned the binding
        // value (false). Required for correct block-array binding
        // semantics — explicit bindings consume consecutive slots
        // (b[0]=N, b[1]=N+1, ...), implicit bindings default to 0
        // for ALL instances. Pre-CKPT74: all instances of a block
        // array got the same binding value. CTS layout_binding.
        // block_layout_binding_block.binding_array_size hits this.
        bool hasExplicitBinding = false;
        // True when SPIRV-Cross's `get_active_interface_variables()`
        // identifies this block's variable as live in the shader body
        // (an OpAccessChain / OpLoad reaches it). False for declared-
        // but-unused blocks — used by
        // `glGetProgramResourceiv(…REFERENCED_BY_*_SHADER)` to gate
        // the per-stage referenced bit so unused blocks don't look
        // used.
        bool active = true;
        bool multisampleStorageImage = false;
        bool multisampleStorageImageArray = false;
        GLenum storageImageTarget = 0;
        bool storageImageNonWritable = false;
        bool storageImageNonReadable = false;
        // The image variable is qualified restrict (GLSL 4.60 section
        // 4.10): the shader may be compiled as if no other variable
        // reached its memory, so a draw need not order its accesses with
        // those of another image variable bound to the same texture.
        bool storageImageRestrict = false;
        bool storageBufferWritten = false;
        std::uint32_t metalAtomicBufferBinding = 0xFFFFFFFFu;
        GLint atomicCounterOffset = -1;
        std::vector<std::uint32_t> arrayDims;
        bool sparseStorageImageRead = false;
        bool sparseStorageImageWrite = false;
        bool containsFp64 = false;
        std::vector<UniformMember> members;
    };

    std::vector<VertexInput> vertexInputs;
    std::vector<ResourceBinding> uniformBlocks;
    std::vector<ResourceBinding> sampledTextures;
    // Shader-storage buffer objects (GL 4.3+). Populated for every stage
    // but primarily consumed by the compute-dispatch path, which binds
    // them against GL_SHADER_STORAGE_BUFFER indexed bindings.
    std::vector<ResourceBinding> storageBuffers;
    // ARB_gl_spirv: `uniform atomic_uint` variables of a binary module (AtomicCounter
    // storage class). glslang never emits these for GL-flavoured GLSL (it lowers
    // counters to a storage buffer), so only glShaderBinary stages fill the list.
    // glBinding = the counter buffer binding, atomicCounterOffset = layout(offset),
    // arraySize = the flattened element count, arrayDims = the declared dimensions.
    std::vector<ResourceBinding> atomicCounters;
    // F58-e: the stage's user-declared output variables (no built-ins), as the
    // link needs them for the PROGRAM_OUTPUT interface of a binary fragment
    // stage — GLSL stages get theirs from the GLSL reflection instead.
    struct StageOutput {
        std::string name;            // OpName, empty when the module has none
        GLenum glType = 0;
        std::uint32_t arraySize = 1;
        bool isArray = false;
        GLint location = -1;
        GLint index = 0;             // DecorationIndex (dual-source blending)
    };
    std::vector<StageOutput> stageOutputs;
    // Storage images (imageLoad/imageStore). Separate from sampledTextures
    // because the GL binding model differs — these are bound via
    // glBindImageTexture(unit, tex, …) and the dispatch-time resolver
    // reads the texture unit's imageBindings[] slot directly, not a
    // sampler uniform value.
    std::vector<ResourceBinding> storageImages;
    bool usesPointSize = false;
    bool usesFragmentShadingRateBuiltins = false;
    bool usesFp64 = false;
    bool fp64TranslationActive = false;
    // The stage writes memory other invocations and later commands can read,
    // by its instructions: a store or an atomic operation through a storage
    // buffer (atomic counters among them), an image store or an image atomic,
    // or a storage image handed to a function call (a use the scan does not
    // follow). A fragment stage that does is drawn at one invocation per pixel
    // where GL rasterizes a multisample target without multisampling.
    bool writesBuffersOrImages = false;
    // A fragment stage whose instructions read gl_SampleMaskIn: a load of the
    // Input variable decorated SampleMask that its entry point reaches. GL
    // 4.6 core section 15.2.2 gives that input the samples of the fragment
    // the primitive covers, so such a stage is drawn where each primitive
    // reaches its fragments whole.
    bool readsSampleMaskInput = false;
    // GL_INTEL_conservative_rasterization: a fragment stage that declares
    // layout(inner_coverage) in, whose gl_SampleMaskIn holds the result of
    // the inner coverage test while conservative rasterization is enabled.
    bool declaresInnerCoverage = false;
    // F74 vertex pulling: number of pulled inputs, and the vertex-stage buffer
    // slots of the descriptor table and of each pulled input's source buffer.
    std::uint8_t vertexPullCount = 0;
    std::uint8_t vertexPullDescSlot = 0;
    std::uint8_t vertexPullSourceSlots[kMaxVertexPulls] = {};
};

// The Metal [[attribute(N)]] index of a vertex input that is not pulled.
inline std::uint32_t metalVertexAttributeIndex(
    const ShaderReflection::VertexInput& input) {
    return input.attributeIndex == kVertexAttributeIndexSameAsLocation
        ? input.location : input.attributeIndex;
}

// Compute shader execution modes extracted from SPIR-V.
struct ComputeExecutionModes {
    std::uint32_t localSizeX = 1;
    std::uint32_t localSizeY = 1;
    std::uint32_t localSizeZ = 1;
    // GL_NV_compute_shader_derivatives: 0 none, 1 derivative_group_quadsNV,
    // 2 derivative_group_linearNV (the DerivativeGroup execution modes).
    std::uint32_t derivativeGroup = 0;
};

// Phase 8X Group 4d follow-up⁵ — output of `compileGLSLProgram`. Both
// blobs come from a single `glslang::TProgram::link()` + `mapIO()` pass,
// so cross-stage varying interface variables get coordinated SPIR-V
// `DecorationLocation` values even when the original GLSL source carries
// no explicit `layout(location=N)` qualifiers on the varyings. This is
// required for SPIRV-Cross to subsequently emit matching `[[user(locN)]]`
// Metal attributes on `main0_out` (vertex) and `main0_in` (fragment).
//
// Why this matters: when each stage is compiled through its own private
// TProgram (the per-stage `compileGLSL` path used at glCompileShader time),
// glslang's auto-location pass runs over each stage in isolation. Even
// though the assignment algorithm is deterministic per-stage, the resulting
// vertex-output and fragment-input locations only match by accident — and
// SPIRV-Cross's de-duplicating member-name mangler then emits structs like
// `main0_out { float4 m_27_color; }` (vertex) vs `main0_in { float4
// m_31_color; }` (fragment) where the member-id prefix differs and the
// `[[user(locN)]]` attributes are either missing or mismatched. Metal then
// rejects the pipeline at `MTLRenderPipelineState` creation time with a
// "vertex output ... does not match fragment input" error. See BAR's
// `phase-8x-group-4d-followup4-verification.md` for the captured NSError
// text and the per-program failure shape.
struct LinkedProgramSpirv {
    std::vector<std::uint32_t> vertexSpirv;
    std::vector<std::uint32_t> fragmentSpirv;
    bool linkSucceeded = false;
    // Sprint 8 B Cluster F F1 Day 7 (CKPT79): link error log captured
    // for fail-propagation decisions. When `program.link()` fails with
    // a GL-spec-violation error (cross-stage binding mismatch, location
    // mismatch, etc.), the caller (GLContext::linkProgram) inspects
    // this log to decide whether to fail glLinkProgram outright or
    // fall back to per-stage SPIR-V translation. Empty on success.
    std::string linkLog;
};

// Link/mapIO result for a final pre-fragment producer (VS, TES, or GS)
// paired directly with its fragment consumer. Used by compatibility
// interface repair when intermediate stages make the ordinary VS/FS pair an
// inaccurate location oracle.
struct LinkedStagePairSpirv {
    std::vector<std::uint32_t> producerSpirv;
    std::vector<std::uint32_t> fragmentSpirv;
    bool linkSucceeded = false;
    std::string linkLog;
};

// Tessellation execution mode properties extracted from SPIR-V.
struct TessellationModes {
    int outputVertices = 0;           // from TCS ExecutionModeOutputVertices
    GLenum genMode = GL_TRIANGLES;    // GL_TRIANGLES, GL_QUADS, GL_ISOLINES (from TES)
    GLenum genSpacing = GL_EQUAL;     // GL_EQUAL, GL_FRACTIONAL_EVEN, GL_FRACTIONAL_ODD
    GLenum genVertexOrder = GL_CCW;   // GL_CCW, GL_CW
    bool pointMode = false;
};

// Extract tessellation execution modes from compiled SPIR-V for a TCS or TES stage.
TessellationModes extractTessellationModes(const std::uint32_t* spirv, std::size_t wordCount);

// The source of a pass-through tessellation control shader for a program with
// an evaluation shader and no control shader, which copies each vertex shader
// output to the evaluation shader's per-vertex input it pairs with (GL 4.6
// core sections 11.2.3.1 and 7.4.1). Empty, with the reason in *reason, when
// the two interfaces are outside the forms it writes: 32-bit scalars, vectors
// and matrices, arrays of them and blocks of them, paired one to one by name,
// with the default per-vertex block and no component qualifier.
std::string synthesizeForwardingTessControlSource(const std::uint32_t* vsSpirv, std::size_t vsWords,
                                                  const std::uint32_t* tesSpirv, std::size_t tesWords,
                                                  std::string* reason);

// The locations a stage's module places its user outputs (or inputs) at: every
// location a variable decorated with a Location occupies, and every location a
// block member decorated with one occupies (a block placed by its members). A
// stage compiled on its own carries only the locations its source gives (the
// link numbers the others), so read from that module this is the set the
// source placed. An array counts all its elements, the outer dimension of a
// per-vertex array included: meant for vertex outputs and fragment inputs.
// Sorted, without repeats; empty when nothing is placed or the module cannot be
// read.
std::vector<std::uint32_t> spirvPlacedInterfaceLocations(const std::uint32_t* spirv,
                                                         std::size_t wordCount,
                                                         bool outputs);

// Extract compute-shader `layout(local_size_x/y/z = N) in;` values from
// SPIR-V. Returns (1,1,1) if the shader lacks the decoration (which
// means the application is using default thread group dimensions —
// glslang always emits the decoration for compute, but defensive floor
// keeps dispatchThreadgroups from getting a zero size).
ComputeExecutionModes extractComputeModes(const std::uint32_t* spirv, std::size_t wordCount);

// GL_EXT_mesh_shader: what a task or mesh module declares. The local work
// group size and the mesh outputs come from its execution modes. The payload
// and shared sizes are the bytes its taskPayloadSharedEXT and shared
// variables take by the Metal shading language's layout rules (the sizes and
// alignments of its scalar, vector and matrix tables: a three-component
// vector takes four components, a matrix its columns; an array is its
// element's size rounded up to the element's alignment, times its length; a
// structure aligns each member and rounds its size up to its widest member's
// alignment), which is how the translated variables are laid out.
struct MeshStageModes {
    std::uint32_t localSizeX = 1;
    std::uint32_t localSizeY = 1;
    std::uint32_t localSizeZ = 1;
    std::uint32_t maxVertices = 0;    // OutputVertices (mesh)
    std::uint32_t maxPrimitives = 0;  // OutputPrimitivesEXT (mesh)
    GLenum outputType = GL_POINTS;    // OutputPoints, OutputLinesEXT or OutputTrianglesEXT (mesh)
    std::uint64_t payloadBytes = 0;   // TaskPayloadWorkgroupEXT variables
    std::uint64_t sharedBytes = 0;    // Workgroup variables
    // False when a payload or shared variable has a type the rules above do
    // not size (a runtime-sized array, a length set by a specialization
    // constant, an opaque or pointer type): the byte counts are then lower
    // bounds.
    bool sizesKnown = true;
};
MeshStageModes extractMeshStageModes(const std::uint32_t* spirv, std::size_t wordCount);

// Per-call overrides for `spirvToMSL`. Default-constructed options reproduce
// the env-driven behaviour that predated Phase 1 of the Metal tess pipeline;
// callers that need tess-stage MSL regardless of the `APPGL_ENABLE_METAL_TESS`
// env gate (e.g. link-time tess-program translation) set `forceTessellation`.
struct TranslatorOptions {
    // Sprint 18 Item42: SSBO graphics-stage Option A argbuf. Force Metal
    // argument-buffer emission for this stage even when the global debug
    // env gate is unset. Used by graphics programs whose SSBO footprint can
    // exceed Metal's direct buffer-index budget.
    bool forceArgumentBuffers = false;

    // When true, SPIRV-Cross tess options are applied to TCS/TES stages
    // even if APPGL_ENABLE_METAL_TESS is unset. No effect on non-tess
    // stages. Env gate still forces the options on when set — this field
    // only UPGRADES the decision from "off by default" to "on for this
    // call".
    bool forceTessellation = false;

    // Phase 3 of the metal-tess project: when true, the VS translator
    // emits the vertex shader as a Metal compute kernel that captures
    // per-vertex output into a buffer at
    // `msl_options.shader_output_buffer_index` (buffer 28 in the
    // default layout). Requires the translated stage to be
    // ExecutionModelVertex; no effect on other stages. Pairs with
    // `forceTessellation` on the TCS / TES translation so the full
    // pipeline can run on Metal's native tessellator. Encoded by
    // MetalFrameGraph as a pre-TCS compute dispatch that seeds the
    // TCS's `[[stage_in]]` descriptor.
    bool forceVertexForTessellation = false;

    // Phase 3B groundwork [metal-tess-TF]: request a TES-as-compute
    // emission so the MSL body can run in a compute dispatch instead of
    // the Metal tessellator's `[[patch(...)]] vertex` function. The
    // compute form produces output vertices from a pre-computed domain
    // -coord buffer (written by a separate domain-point generator
    // kernel) rather than from Metal's built-in `[[position_in_patch]]`.
    // Consumers capture the output directly into the bound transform-
    // feedback buffer.
    //
    // Until SPIRV-Cross is fork-patched to honour this flag (Phase
    // 3B.2), setting it produces the same MSL as
    // `forceTessellation=true` — the translation call is wired but
    // the emission is unchanged. Probing / pipeline-state build stays
    // optional and errors out cleanly downstream.
    bool forceTessEvalAsCompute = false;

    // Sprint 20 Decision F: link-time runtime gate for AppGL df64
    // lowering. GLContext sets this from Fp64Module::isAvailable() for
    // the current Metal device; ShaderTranslator independently detects
    // whether the SPIR-V module declares any 64-bit float types.
    bool fp64EmulationAvailable = false;

    // Sprint 17 Day 7+ Bank-Group-H Phase 6-2-r Path B Component A2.
    // When true, the gl_CullDistance → [[clip_distance]] HW-slot
    // routing at ShaderTranslator.cpp:1562-1700 is suppressed for the
    // emitted MSL. Used for VS+FS programs flagged with
    // `needsCullDistancePrepass=true` — the CPU pre-pass at
    // `emulateVsCullPrepass` evaluates GL §14.6.3 per-primitive cull
    // and filters the draw, so the residual per-fragment clip from
    // the cull→clip routing must be disabled to avoid over-clipping
    // 0th vertex pixels on non-tested cull channels (Phase 2
    // empirical confirmed via CTS test design at glcCullDistance.cpp
    // :2236-2246 — 0th vertex always negative on non-tested
    // channels, would trigger unwanted [[clip_distance]] discard).
    bool disableCullDistanceClipRouting = false;

    // Route each cull distance into a [[clip_distance]] slot as
    // (d < 0) ? -1 : 1e30 instead of as d, which clips per pixel: a primitive
    // is clipped away whole when the distance is negative at all of its
    // vertices (GL 4.6 section 13.7) and kept whole otherwise, so the routing
    // agrees with the CPU pre-pass on a draw both apply to. No resize of the
    // clip array that a whole-array use of it would no longer match: such a
    // stage is not routed.
    bool cullDistanceRoutingWholePrimitive = false;

    // The vertex stage's eight [[clip_distance]] slots are the user clip planes
    // the compatibility rewrite writes (a GLSL 1.30 shader that writes no
    // gl_ClipDistance): the routed cull distances take the last ones. Section
    // 13.7 bounds clip and cull half-spaces together by
    // MAX_COMBINED_CLIP_AND_CULL_DISTANCES.
    bool cullDistanceRoutingTakesLegacyClipPlaneSlots = false;

    // Sprint 18 Bank D-3 (`textures_bind_unit`): source-level
    // gl_FragCoord origin convention for fragment translation. The
    // glslang Vulkan target can tag fragment SPIR-V as OriginUpperLeft
    // even for GL-default source, so the translator must not use that
    // execution mode as the GL convention authority.
    bool fragmentCoordOriginUpperLeft = false;

    // ARB_gl_spirv: a module loaded through glShaderBinary was not
    // produced by the glslang Vulkan target, so its OriginUpperLeft /
    // OriginLowerLeft execution mode is the only authority for the
    // gl_FragCoord origin. Set for binary stages; the source scan that
    // fills fragmentCoordOriginUpperLeft has no source to read there.
    bool fragmentCoordOriginFromModule = false;

    // ARB_gl_spirv: a binary module lays its blocks out with its own Offset,
    // ArrayStride and MatrixStride decorations, and a stride may be wider
    // than its element. A uniform block's BUFFER_DATA_SIZE then ends at the
    // last byte its members use (rounded up to a vec4), not a whole stride
    // past the last element. Set for binary stages.
    bool explicitLayoutBlockDataSize = false;

    // Phase 3B.5 [metal-tess-TF]: per-patch control-point count to plumb
    // into SPIRV-Cross's TES compilation so the emitted
    //   gl_in = &spvIn[gl_PrimitiveID * N];
    // stride resolves to the linked TCS's `layout(vertices = N) out;`
    // instead of defaulting to 0 (which collapses every patch to the
    // buffer origin). Only meaningful for TES stages — ignored otherwise.
    std::uint32_t tesePatchVertices = 0;

    // Sprint 5 Phase 1 [metal-tess-TF]: Path L Class 2A — use the
    // full-precision tess level shadow buffer. When true, SPIRV-Cross's
    // TES emission reads gl_TessLevelOuter/Inner from
    // `spvTessLevelFull[primId * stride + idx]` (slot 23) instead of
    // half-precision `spvTessLevel[*].edgeTessellationFactor[idx]` (slot
    // 26). TCS emission ALSO writes to spvTessLevelFull alongside the
    // existing half-precision write (Path L extension at SPIRV-Cross
    // fork commit 635380d). Avoids half-precision rounding error on
    // tess level read-back tests like `tc2te.gl_tessLevel`.
    bool useFullPrecisionTessLevelBuffer = false;

    // Phase 7 [metal-tess-TF]: cross-stage interface wiring (Track 2,
    // scaffold). When translating TCS-as-compute, set these to the
    // linked TES's SPIR-V so spirvToMSL can walk TES's INPUT interface
    // variables and call CompilerMSL::add_msl_shader_output for each
    // USER VARYING. Tells SPIRV-Cross "the next stage reads these slots,
    // ensure your main0_out includes them at matching locations." Closes
    // the per-CP buffer stride mismatch on shapes where TCS doesn't write
    // all the user varyings TES reads (cluster A / C from SPIRV-W's
    // analysis). Builtins are filtered out — they're handled by SPIRV-
    // Cross's own gl_PerVertex propagation. No effect on non-TCS stages.
    const std::uint32_t* siblingTesInputSpirv = nullptr;
    std::size_t siblingTesInputWordCount = 0;

    // Inverse-direction sibling for the tc_barriers cluster: when
    // translating TES (vertex form OR as-compute) and the caller passed
    // the linked TCS's SPIR-V, walk TCS's OUTPUT interface variables
    // (loose top-level non-builtin non-patch varyings) and call
    // CompilerMSL::add_msl_shader_input for each USER VARYING the TES
    // does NOT itself declare. Tells SPIRV-Cross "the previous stage
    // emits extra slots at offsets X/Y/Z, pad your main0_in struct so
    // device-buffer reads find your declared inputs at the same byte
    // offsets the TCS wrote them." Closes the symmetric mismatch where
    // TCS uses its own outputs internally (after barrier()) and so
    // SPIRV-Cross can't trim main0_out down to just TES-relevant slots
    // — the per-CP stride grows beyond what TES expects. Builtins,
    // blocks, and `patch out` variables are filtered for the same
    // reason as the TCS direction. No effect on non-TES stages.
    const std::uint32_t* siblingTcsOutputSpirv = nullptr;
    std::size_t siblingTcsOutputWordCount = 0;

    // Sprint 3 [metal-mesh-GS]: when true, the geometry-shader
    // translator path emits MSL targeting Metal's `[[mesh]]` stage
    // (mesh-shader execution model) instead of the upstream's
    // non-functional vertex-form GS emission. Pairs with the
    // SPIRV-Cross fork patch
    // `third_party/patches/spirv-cross-msl-geometry-shader-as-mesh.patch`
    // which adds `msl_options.geometry_shader_as_mesh`. The patched
    // emission routes `OpEmitVertex` / `OpEndPrimitive` / `OpStore`
    // into mesh-shader infrastructure (`spvMesh.set_vertex` /
    // `set_primitive` / `set_index` / `set_primitive_count`).
    //
    // Only meaningful when `ExecutionModelGeometry` is the current
    // stage AND the device supports `MTLGPUFamilyMetal3` +
    // `MTLGPUFamilyApple7` (probed via
    // `GLCapabilities::meshShaderSupported()`). Caller resolves the
    // gate at link time + sets this flag accordingly. Programs whose
    // GS shape exceeds the patch's MVP coverage (adjacency, streams,
    // max_vertices > 3) keep this false and fall back to the existing
    // CPU GS interpreter path.
    bool forceGeometryShaderAsMesh = false;
    // Sprint 3 Phase 2 Checkpoint 11 [metal-tess-TF]: emit a kernel-exit
    // `threadgroup_barrier(mem_flags::mem_device)` on VS-as-compute
    // when the consumer is a different encoder family (mesh-render
    // pipeline, NOT another compute kernel). Path E mitigation for the
    // cross-encoder-family AIR liveness gap surfaced at Checkpoint 10.
    // OFF by default — preserves byte-identity on tess→tess consumption
    // (98 GENUINE_PASS invariant). Only set to true on the VS-compute
    // translation that feeds mesh-GS.
    bool forceComputeKernelDeviceBarrierAtExit = false;
    // Sprint 3 Phase 2 Checkpoint 11 escalation [metal-tess-TF]: emit
    // `volatile device main0_out*` for the spvOut buffer parameter (and
    // the propagated reference bindings — SPIRV-W's audit, fork commit
    // 76aacf7) on VS-as-compute targeting mesh-pipeline. Path E++
    // mitigation; supersedes Path E barrier as the load-bearing
    // mitigation when the barrier alone is insufficient (CKPT11 Step 1
    // empirical finding). Spec-mandated rather than empirical: AIR
    // optimizer is contractually obligated to preserve writes through
    // volatile pointers. OFF by default; only set on mesh-GS path.
    bool forceComputeKernelDeviceVolatileWrites = false;
    // Sprint 3 Phase 2 Checkpoint 11 escalation 3 [metal-tess-TF]:
    // emit `atomic_store_explicit(..., memory_order_relaxed)` on every
    // spvOut field write (fork commit 915d81c). Tier 3 of the
    // strength-tier ladder — non-eliminable per Apple's atomic-op
    // contract. Heaviest spec-defensible mitigation. Pairs with
    // `forceComputeKernelEntryCounterProbe` for 2-bit signal decoding
    // when atomic still doesn't deliver. OFF by default.
    bool forceComputeKernelAtomicWritesOnSpvOut = false;
    // Sprint 3 Phase 2 Checkpoint 11 diagnostic [metal-tess-TF]: emit
    // a `device atomic_uint*` counter binding at slot 27 that the
    // kernel atomically increments on entry. Distinguishes "kernel
    // doesn't execute" (counter==0) from "kernel runs but writes are
    // eliminated" (counter>0 but spvOut sentinel-preserved).
    // Orthogonal to the strength-tier mitigations.
    bool forceComputeKernelEntryCounterProbe = false;
    // Sprint 3 Phase 2 Checkpoint 14/15 [metal-tess-TF]: emit
    // `[[threads_per_grid]]` instead of `[[grid_size]]` for the
    // bounds-check size parameter (`spvStageInputSize`) on VS-as-
    // compute kernels. Path G mitigation (fork commit f19ce45) — the
    // ACTUAL fix for the kernel-doesn't-execute symptom CKPT11/12/13
    // chased through the strength-tier ladder. Apple's [[grid_size]]
    // returns (0,0,0) for compute kernels dispatched via either
    // dispatchThreads or dispatchThreadgroups on M1 Max — the bounds
    // check then fires for all threads → silent kernel skip.
    // [[threads_per_grid]] returns the dispatched size correctly.
    bool forceThreadsPerGridForStageInputSize = false;

    // Sprint 17 Day 3+ BONUS-1 [clip_control]: per-link clip_control
    // depth-mode snapshot. Drives SPIRV-Cross's `vertex.fixup_clipspace`
    // flag in `spirvToMSL`:
    //   GL_NEGATIVE_ONE_TO_ONE (GL traditional [-1,+1]) → fixup=true
    //     (emit `gl_Position.z = (z + w) * 0.5` for Metal [0,+1]).
    //   GL_ZERO_TO_ONE (D3D-like [0,+1])               → fixup=false
    //     (already Metal-compatible; no shader-side adjustment).
    //
    // Default GL_NEGATIVE_ONE_TO_ONE preserves pre-BONUS-1 behaviour
    // (fixup_clipspace was hardcoded to true). Caller (linkProgram /
    // synth-MSL site) overrides with `state->clipDepthMode()` so each
    // program captures the depth mode in effect at link time.
    //
    // Origin side (`GL_LOWER_LEFT` vs `GL_UPPER_LEFT`) is not encoded
    // as a link-time value, but some renderbuffer-backed clip-control
    // draws need an optional draw-time Y-sign parameter so
    // MetalFrameGraph can keep the viewport rectangle fixed and flip
    // the mapping inside it. Off by default so ordinary texture/default
    // framebuffer programs keep the legacy viewport/readback contract.
    bool enableClipControlYSignFixup = false;
    // The Y-sign parameter is left out of a vertex stage that writes clip or
    // cull distances. A stage whose clip distances the runtime computes from
    // eye coordinates (the fixed-function vertex stage of a fragment-only
    // program) keeps it: the sign flips the position only, and every vertex
    // keeps its own distances.
    bool clipControlYSignFixupWithClipDistances = false;
    // fp64 stage varyings carry both 32-bit limbs only when the vertex stage
    // feeds the fragment stage directly. A tessellation or geometry stage in
    // between consumes the vertex output through a different rewrite that
    // still expects float transport, and widening only one side of that
    // boundary makes the pipeline disagree with itself. Set at link time from
    // linkedStageBits.
    bool fp64VaryingsReachFragmentDirectly = false;
    // OVR_multiview: a draw into a multiview framebuffer is broadcast into
    // every view, whether or not a shader reads gl_ViewID_OVR. The translated
    // vertex function takes the view from the instance index of a draw
    // amplified by the view count and writes the layer. Set for the vertex
    // stage of a program that declares more than one view, so that a vertex
    // shader that never reads the view index is given that code too. Only a
    // vertex stage translated as a vertex function reads it.
    bool vertexBroadcastsToViews = false;
    // OVR_multiview for the stages of a mesh pipeline: a draw into a
    // multiview framebuffer is repeated once per view, and a stage that reads
    // gl_ViewID_OVR takes the view from the first word of the view mask that
    // draw binds, not from the layer. Set at link time for the task, mesh and
    // fragment stages of a program linked from task and mesh shaders.
    bool viewIndexFromViewMask = false;
    GLenum clipDepthMode = GL_NEGATIVE_ONE_TO_ONE;
    std::string spirvEntryPointName;
    std::unordered_map<std::uint32_t, std::uint32_t> specializationConstants;
};

// Phase 3B.5 [metal-tess-TF]: stage-output struct layout. Populated for
// TES-as-compute programs so the transform-feedback writer can locate
// each GL-declared TF varying by name inside SPIRV-Cross's emitted
// `main0_out` struct and deposit the bytes at the right TF-buffer
// offset.
struct StageOutputLayout {
    // Byte size of the full struct in MSL memory layout. Matches the
    // stride between consecutive per-vertex output slots in the
    // TES-compute output buffer.
    std::size_t structSize = 0;
    struct Member {
        std::string name;          // SPIRV-Cross-emitted member name
                                   // (matches the GLSL out-variable name
                                   // for user varyings; "gl_Position"
                                   // for the position builtin).
        std::size_t offset = 0;    // byte offset inside the MSL struct
        std::size_t size = 0;      // byte size in MSL memory (padded:
                                   // vec3 → 16, the extra 4 bytes are
                                   // padding that MSL reads but GL
                                   // doesn't write to TF).
        std::size_t glPackedBytes = 0; // byte size in GL's TF layout
                                   // (tightly packed: vec3 → 12,
                                   // float[4] → 16, etc.). What the TF
                                   // writer copies to the GL-side
                                   // GL_TRANSFORM_FEEDBACK_BUFFER.
        std::uint8_t baseType = 0; // 0=float, 1=int, 2=uint
        bool isBuiltIn = false;
        std::uint32_t builtIn = 0; // spv::BuiltIn enum when isBuiltIn
    };
    std::vector<Member> members;
};

struct StageOutputComponentCount {
    std::uint64_t userComponents = 0;
    bool valid = false;
};

// The vertex stream of each output of a module (GLSL 4.60 section 4.4.2.3),
// by the name an application gives TransformFeedbackVaryings: a variable by
// its own name, a block member as "Block.member" and, when the block has no
// instance name, by its own name as well. Built-in outputs are not listed:
// they are always in stream zero. An output with no stream decoration is in
// stream zero.
struct StageOutputStreams {
    struct Output {
        std::string name;
        std::uint32_t stream = 0;
    };
    std::vector<Output> outputs;
    bool valid = false;
};

// The components of the variables of one stage interface, or of the
// uniforms of one default uniform block, one entry per variable, as the
// link's component limits count them (GL 4.6 sections 7.6 and 11.1.2.1):
// a vector or matrix counts each of its components, an array each of its
// elements, a structure or block each of its members, and a 64-bit
// component counts two.
struct StageVariableComponents {
    struct Variable {
        std::string name;
        std::uint64_t components = 0;
    };
    std::vector<Variable> variables;
    bool valid = false;
};

// The elements of a module's gl_ClipDistance and gl_CullDistance arrays, for
// its input and its output interface, as the combined limit counts them
// (GLSL 4.60 section 7.1): the size of each array. The front end gives an
// array the shader neither sizes nor indexes one element in the module, so
// an array of one element that no instruction reaches is not counted.
struct ClipCullDistanceCounts {
    std::uint32_t inputClip = 0;
    std::uint32_t inputCull = 0;
    std::uint32_t outputClip = 0;
    std::uint32_t outputCull = 0;
    bool valid = false;
};

// ── Geometry-stage layout presence, for the glslang front end ──────────
//
// GL 4.6 §11.3.4.1 and GLSL 1.50 §4.3.8.1/§4.3.8.2 place a geometry
// shader's input-primitive, output-primitive and `max_vertices`
// declarations on the PROGRAM, not on the shader object: "at least one
// geometry shader (compilation unit) in a program must declare an input
// layout / output layout / max_vertices, and all … that declare one must
// declare the same". A single compilation unit that omits them is
// therefore well-formed at `glCompileShader` time and is only rejected at
// `glLinkProgram`.
//
// glslang has no per-compilation-unit mode: `TTProgram::link()` — which
// `compileGLSL` must call because `GlslangToSpv` consumes the LINKED
// intermediate — runs `TIntermediate::finalCheck`
// (third_party/glslang/glslang/MachineIndependent/linkValidate.cpp:1669-1685)
// and raises the three link-time errors on the single stage.
//
// The remedy mirrors the tess-eval precedent already shipped in
// `GLContextShaderObjects.inc.mm` ("3b. Tess-eval primitive-mode
// injection"): synthesise the missing default declarations into the
// GLSLANG-VISIBLE copy of the source only. `GLShaderObject::source` keeps
// the user's unmodified text, so `glLinkProgram` can still apply the
// spec-correct link-time rejection to it.
struct GeometryStageLayoutPresence {
    bool inputPrimitive = false;
    bool outputPrimitive = false;
    bool maxVertices = false;
    // GL_POINTS / GL_LINE_STRIP / GL_TRIANGLE_STRIP when an output
    // primitive is declared; 0 otherwise.
    GLenum outputPrimitiveKind = 0;

    bool complete() const {
        return inputPrimitive && outputPrimitive && maxVertices;
    }
};

GeometryStageLayoutPresence scanGeometryStageLayouts(std::string_view source);

// Expands the preprocessor over a geometry shader so layout-presence
// decisions see what glslang will see. Empty string on failure; callers
// fall back to scanning the raw text.
std::string preprocessGeometrySourceForLayoutScan(std::string_view source);

// The same expansion for a source of any stage, for the text-level layout
// parsers that must see macros resolved (a binding or a declaration name
// spelled through a macro). Empty string on failure.
std::string preprocessSourceForLayoutScan(std::string_view source);

// The GLSL version a source declares (`#version N`), or 110 when it declares
// none, as the language defines. Read from the ORIGINAL source: the
// compatibility rewrite lifts every desktop source below 1.40 to 3.30 before
// the front end sees it, and a link that resolves calls across units by
// implicit conversion must still know that a 1.10 program has none.
int glslDeclaredSourceVersion(std::string_view source);

// Returns `source` unchanged when all three declarations are present;
// otherwise returns a copy with only the MISSING ones inserted after the
// `#version`/`#extension`/`#pragma` preamble.
std::string injectMissingGeometryStageLayoutsForGlslang(std::string_view source);

// ── Which input primitive to synthesise (FR2) ──────────────────────────
//
// GLSL 1.50 §4.3.8.1 sizes a geometry shader's per-vertex input arrays from
// the input primitive (points 1, lines 2, triangles 3, lines_adjacency 4,
// triangles_adjacency 6) and makes an inconsistent declared size a
// compile-time error.  A synthesised `layout(triangles) in;` is therefore
// wrong for any unit that declares `in vec4 v[2];`, and turning that legal
// unit into a compile error is the whole of the regression recorded in
// docs/WAVE1-20260824/MEASUREMENT-VERDICT.md §3.
//
// `decline` is an EXPLICIT outcome, not an accident: when no primitive can be
// named that is certainly correct, nothing is synthesised and the unit is
// handed to glslang unchanged, exactly as before the injection existed.
struct GeometryInputPrimitiveChoice {
    const char* primitive = "triangles";
    bool decline = false;
    const char* reason = "";
};

GeometryInputPrimitiveChoice chooseGeometryInputPrimitive(std::string_view source);


// ── Layout-qualifier declaration form (ARB_shading_language_420pack /
//    ARB_enhanced_layouts) ────────────────────────────────────────────────
//
// Two forms are legal only from a given version/extension onwards, and
// glslang's GLSL front end accepts both unconditionally:
//
//   `layout(a) layout(b) out vec3 v;`   more than one layout qualifier in a
//                                       single declaration — ARB_shading_
//                                       language_420pack / GLSL 4.20
//   `layout(a = 1, a = 2) out vec3 v;`  the same layout-qualifier-name twice
//                                       inside one qualifier list —
//                                       ARB_enhanced_layouts / GLSL 4.40
//
// Both are compile-time errors below that bar, except that the six
// block-layout names (which GLSL defines as overrides) and binding and
// offset (accepted with the GLSL 4.40 meaning: the last occurrence
// applies) may repeat inside one qualifier list. Enforcing them is a
// prerequisite for completing the geometry-stage layout injection above:
// four `*-no-420-pack.geom` / `*-no-enhanced-layouts.geom` negative tests
// currently pass only because glslang rejects them for the unrelated missing
// `max_vertices`, so completing that declaration would turn them red.
//
// Both bars are DESKTOP-PROFILE bars. ESSL has neither rule and cannot enable
// either extension, so an `#version ... es` source is exempt outright; see the
// spec citation at the head of the definition.
struct LayoutQualifierFormResult {
    bool ok = true;
    std::string error;
};

LayoutQualifierFormResult validateLayoutQualifierDeclarationForm(
    std::string_view source);

// The sample counts every compiled shader reads as the built-in constants
// gl_MaxSamples and gl_MaxImageSamples. GL_ARB_ES3_1_compatibility defines
// gl_MaxSamples as the value of MAX_SAMPLES, and gl_MaxImageSamples is the
// shader's view of MAX_IMAGE_SAMPLES (GL_ARB_shader_image_load_store, GLSL
// 4.60 section 7.3). GLCapabilities calls this with the two values its
// queries answer once it has sized the limits of a context's Metal device.
// Every context of a process is created on the system default device, so
// one pair of values serves all of them. A compile that runs before any
// context published its values reads 4 for both.
void setShaderBuiltInSampleLimits(int maxSamples, int maxImageSamples);

// GLSL 4.60 section 4.3.5: "The link-time initial value is either the value
// of the variable's initializer, if present, or 0 if no initializer is
// present." The value of one leaf of a basic type of a uniform declared with
// an initializer, as the front end folds the initializer: the uniform itself,
// a member of a structure (".member") or an element of an array of structures
// ("[i]"); an array of a basic type, of one or more dimensions, is one leaf
// holding every element, outer dimension first. compileGLSL fills a list of
// them.
struct UniformInitialValue {
    std::string name;
    GLenum type = 0;        // the GL type of one element
    GLint elements = 0;     // 0 when the leaf is not an array
    // One word per component, a matrix's in column order: a float's 32 bits,
    // a double's 64 bits, an integer's value, a bool's 1 or 0.
    std::vector<std::uint64_t> bits;
};

// ARB_shading_language_include: the named-string tree lives in the GL
// context. The translator receives a resolver over it plus the ordered
// search points of the compile in flight and answers the preprocessor's
// #include directives with the extension's rules: absolute paths directly,
// <path> against the search points in order, "path" first relative to the
// including string's own location when that string was itself included.
class ShaderIncludeResolver {
public:
    virtual ~ShaderIncludeResolver() = default;
    virtual bool lookupNamedString(const std::string& absolutePath,
                                   std::string& text) const = 0;
};

class ShaderTranslator {
public:
    // ARB_shading_language_include: resolver over the context's named-string
    // tree and the search points of the compile(s) that follow. Without a
    // resolver every #include is refused, as before.
    void setIncludeEnvironment(const ShaderIncludeResolver* resolver,
                               std::vector<std::string> searchPaths);
    // `sourceVersion` (here and in the link entry points below): the version
    // a unit's ORIGINAL source declared (glslDeclaredSourceVersion), 0 when
    // unknown. The compatibility rewrite compiles a desktop source declared
    // below GLSL 1.40 at a later version; the front end reads the declared
    // version where the version a source was written for decides a rule
    // (GLSL 1.10's exact-signature rule when it resolves a call across
    // units is one). Every compile of a unit passes it, at glCompileShader
    // and at each link-time compile, so that a unit meets the same rules in
    // both.
    // `initialValues`: when not null, receives the folded initial value of
    // every uniform the unit declares with an initializer (empty when the
    // unit's parse fails), filled whether or not the unit links on its own.
    std::vector<std::uint32_t> compileGLSL(std::string_view source, GLenum stage, int version, std::string* log,
                                           int sourceVersion = 0,
                                           std::vector<UniformInitialValue>* initialValues = nullptr) const;
    // `sourceVersion`: the smallest version the units' ORIGINAL sources declared
    // (glslDeclaredSourceVersion), 0 when unknown; the front end keeps GLSL 1.10's
    // exact-signature rule when it resolves a call across units.
    std::vector<std::uint32_t> compileGLSLStageProgram(const std::vector<std::string>& sources, GLenum stage, int version, std::string* log,
                                                       int sourceVersion = 0) const;
    std::string spirvToMSL(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log) const;
    std::string spirvToMSL(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log, const TranslatorOptions& options) const;
    ShaderReflection reflect(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log) const;
    ShaderReflection reflect(const std::uint32_t* spirv, std::size_t wordCount, const BindingMap& bindings, std::string* log, const TranslatorOptions& options) const;
    // The members of the module's default uniform block that its entry
    // point reads, counted as StageVariableComponents describes.
    StageVariableComponents reflectDefaultUniformComponents(
        const std::uint32_t* spirv, std::size_t wordCount) const;
    // The gl_ClipDistance and gl_CullDistance arrays of the module, counted
    // as ClipCullDistanceCounts describes.
    ClipCullDistanceCounts reflectClipCullDistances(
        const std::uint32_t* spirv, std::size_t wordCount) const;
    // Phase 3B.5: reflect the TES output struct layout under the same
    // MSL options used by the TES-as-compute translation. Returns
    // `structSize == 0` + empty `members` on failure (or when the
    // stage has no outputs to reflect).
    StageOutputLayout reflectStageOutputLayout(const std::uint32_t* spirv, std::size_t wordCount, const TranslatorOptions& options) const;
    StageOutputComponentCount reflectStageOutputComponentCount(
        const std::uint32_t* spirv, std::size_t wordCount) const;
    // The vertex stream of each output of the module, as StageOutputStreams
    // describes.
    StageOutputStreams reflectOutputStreams(
        const std::uint32_t* spirv, std::size_t wordCount) const;
    // The input variables the module's entry point reads, built-ins left
    // out. The options select the entry point and the specialization
    // constants of a module given as a SPIR-V binary.
    StageVariableComponents reflectStageInputComponents(
        const std::uint32_t* spirv, std::size_t wordCount,
        const TranslatorOptions& options) const;
    // The output variables the module's entry point writes, built-ins left
    // out: an output that is only declared is not active. The options select
    // the entry point and the specialization constants of a module given as a
    // SPIR-V binary.
    StageVariableComponents reflectStageOutputComponents(
        const std::uint32_t* spirv, std::size_t wordCount,
        const TranslatorOptions& options) const;

    // Phase 8X Group 4d follow-up⁵ — link-time co-compile entry point.
    // Re-parses both vertex and fragment GLSL into a single
    // `glslang::TProgram` and runs `link()` followed by `mapIO()` so the
    // cross-stage varying interface gets coordinated location decorations.
    // Returns `linkSucceeded == false` on any failure (parse, link, or IO
    // map) with `log` populated with the failing stage tag and glslang's
    // info log; callers may then fall back to the per-stage cached SPIR-V
    // path that `compileShader` already produced via `compileGLSL`.
    LinkedProgramSpirv compileGLSLProgram(std::string_view vertexSource,
                                           std::string_view fragmentSource,
                                           int version,
                                           std::string* log,
                                           int vertexSourceVersion = 0,
                                           int fragmentSourceVersion = 0) const;
    LinkedStagePairSpirv compileGLSLStagePair(
        std::string_view producerSource,
        GLenum producerStage,
        std::string_view fragmentSource,
        int version,
        std::string* log,
        int producerSourceVersion = 0,
        int fragmentSourceVersion = 0) const;
    // The same pair link for a producer stage split across several
    // compilation units (a program with more than one shader object of
    // that stage); main may sit in any unit. `sourceVersion` is the
    // smallest version the producer units declared.
    LinkedStagePairSpirv compileGLSLStagePair(
        const std::vector<std::string>& producerSources,
        GLenum producerStage,
        std::string_view fragmentSource,
        int version,
        std::string* log,
        int sourceVersion = 0,
        int fragmentSourceVersion = 0) const;
    // The same pair link for a fragment stage split across several
    // compilation units as well; each stage's main may sit in any of its
    // units. `fragmentSourceVersion` is the smallest version the fragment
    // units declared.
    LinkedStagePairSpirv compileGLSLStagePair(
        const std::vector<std::string>& producerSources,
        GLenum producerStage,
        const std::vector<std::string>& fragmentSources,
        int version,
        std::string* log,
        int sourceVersion = 0,
        int fragmentSourceVersion = 0) const;
    // Link a producer stage with its consumer through the front end for
    // the verdict only: no IO mapping, no SPIR-V. Returns true when both
    // stages parse and the pair links. On a link failure `log` carries
    // the front end's log prefixed "link: "; on a parse failure it names
    // the stage that did not parse, which callers treat as no verdict.
    bool validateGLSLStagePair(std::string_view producerSource,
                               GLenum producerStage,
                               std::string_view consumerSource,
                               GLenum consumerStage,
                               int version,
                               std::string* log,
                               int producerSourceVersion = 0,
                               int consumerSourceVersion = 0) const;

private:
    const ShaderIncludeResolver* includeResolver_ = nullptr;
    std::vector<std::string> includeSearchPaths_;
};

// F74: fit a vertex stage's `struct main0_in` into Metal's 31 attribute
// slots. No-op (returns false, nothing touched) when every [[attribute(N)]]
// is below the capacity. Otherwise remaps out-of-range attribute numbers into
// free slots and, past 31 fields, pulls the highest-numbered inputs from their
// vertex buffers inside main0. On refusal returns false with *diagnostic set
// and leaves msl and reflection untouched.
bool finalizeVertexAttributeBudget(std::string& msl,
                                   ShaderReflection& reflection,
                                   std::string* diagnostic);

// Whether the mesh function `msl` the translator made writes gl_Layer or
// gl_ViewportIndex. The translator declares both outputs for a mesh function
// whose shader declares them, written or not: one the shader never writes
// reaches the rasterizer as zero, where Metal would leave it undefined. The
// shader's value is copied into the primitive only for an output the shader
// writes, so the copy is what tells a writer from a function that only
// declares the output.
inline bool meshFunctionWritesLayer(const std::string& msl) {
    return msl.find("spvP.gl_Layer = ") != std::string::npos;
}
inline bool meshFunctionWritesViewportIndex(const std::string& msl) {
    return msl.find("spvP.gl_ViewportIndex = ") != std::string::npos;
}

// GL_NV_viewport_array2 (OpenGL 4.3 compatibility section 13.6.1 as the
// extension edits it): a primitive whose last vertex processing stage writes
// gl_ViewportMask[] is emitted to every viewport whose bit is set. Metal has no
// output for the mask: the translator keeps it in the local
// kViewportMaskLocalName of the stage's entry function. The vertex function of
// a program whose vertex shader writes it and is that stage takes the form
// vertexMslWithViewportBroadcast writes; such a draw is drawn once for each
// viewport, the copy's viewport in the parameter
// kViewportBroadcastCopyParameter, and the statements that form writes before
// a return carry kViewportBroadcastMarker.
inline constexpr char kViewportMaskLocalName[] = "_appgl_ViewportMask";
inline constexpr char kViewportBroadcastCopyParameter[] = "_appgl_ViewportCopy";
inline constexpr char kViewportBroadcastMarker[] =
    "// Send the vertex to the viewport of its copy";
bool vertexMslWithViewportBroadcast(std::string& msl,
                                    bool relativeLayer,
                                    const char** declined);

// The buffer slot of kViewportBroadcastCopyParameter in a vertex function, or
// -1 when it declares none (a draw that is not drawn once for each viewport).
inline int viewportBroadcastCopyBufferSlot(const std::string* msl) {
    if (msl == nullptr) {
        return -1;
    }
    static constexpr char kNeedle[] = "_appgl_ViewportCopy [[buffer(";
    const std::size_t at = msl->find(kNeedle);
    if (at == std::string::npos) {
        return -1;
    }
    int slot = 0;
    bool digit = false;
    for (std::size_t i = at + sizeof(kNeedle) - 1;
         i < msl->size() && (*msl)[i] >= '0' && (*msl)[i] <= '9'; ++i) {
        slot = slot * 10 + ((*msl)[i] - '0');
        digit = true;
    }
    return digit ? slot : -1;
}

// GL_NV_shader_atomic_int64: the buffer slot at which a translated stage
// declares the lock table of its 64-bit atomics (spvAtomic64Locks), or 31 when
// it declares none; and whether a SPIR-V module declares the Int64Atomics
// capability (an atomic memory function on a 64-bit integer).
std::uint32_t atomic64LockTableBufferSlot(const std::string& msl);
bool spirvModuleHasInt64Atomics(const std::uint32_t* spirv,
                                std::size_t wordCount);

// GL_EXT_fragment_shading_rate, section 14.X.2: "If the last active
// pre-rasterization shader stage does not write to
// gl_PrimitiveShadingRateEXT, then it is as if the shader specified a
// fragment shading rate value of 0". A translated fragment function reads
// gl_ShadingRateEXT as its integer input spv_ShadingRateEXT, which the
// vertex function writes with the combined rate, and Metal builds no
// pipeline whose fragment function reads an input the vertex function does
// not write. When the fragment function reads the rate and the vertex
// function has no such output (its shader writes no primitive rate), the
// vertex function is given the output, its primitive rate 0, combined as a
// written one is. True when the vertex text was changed.
bool supplyVertexShadingRateForFragment(std::string& vertexMSL,
                                        const std::string& fragmentMSL);

}  // namespace appgl
