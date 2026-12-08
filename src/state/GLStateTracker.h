#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

#include "../../include/AppGL/glcorearb.h"

#ifndef GL_ALPHA_TEST
#define GL_ALPHA_TEST 0x0BC0
#endif
#ifndef GL_ALPHA_TEST_FUNC
#define GL_ALPHA_TEST_FUNC 0x0BC1
#endif
#ifndef GL_ALPHA_TEST_REF
#define GL_ALPHA_TEST_REF 0x0BC2
#endif
#ifndef GL_QUAD_STRIP
#define GL_QUAD_STRIP 0x0008
#endif
#ifndef GL_POLYGON
#define GL_POLYGON 0x0009
#endif

namespace appgl {

class GLObjectStore;

enum class DirtyBit : std::uint32_t {
    BlendState = 1u << 0u,
    DepthStencilState = 1u << 1u,
    RasterState = 1u << 2u,
    VertexInput = 1u << 3u,
    Program = 1u << 4u,
    Framebuffer = 1u << 5u,
    ViewportScissor = 1u << 6u,
};

struct GLViewportState {
    GLint x = 0;
    GLint y = 0;
    GLsizei width = 1;
    GLsizei height = 1;
};

struct GLDepthRangeState {
    GLdouble nearValue = 0.0;
    GLdouble farValue = 1.0;
};

// GL_EXT_depth_bounds_test: the bounds DepthBoundsEXT sets, each in [0, 1],
// zmin no greater than zmax; initially 0 and 1.
struct GLDepthBoundsState {
    GLdouble zmin = 0.0;
    GLdouble zmax = 1.0;
};

enum class GLClearColorType {
    Float,
    SignedInteger,
    UnsignedInteger,
};

struct GLClearState {
    GLfloat color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    GLint colorI[4] = {0, 0, 0, 0};
    GLuint colorUI[4] = {0u, 0u, 0u, 0u};
    GLClearColorType colorType = GLClearColorType::Float;
    GLdouble depth = 1.0;
    GLint stencil = 0;
};

struct GLScissorState {
    GLint x = 0;
    GLint y = 0;
    GLsizei width = 1;
    GLsizei height = 1;
};

struct GLBlendPerTarget {
    GLenum srcRGB = GL_ONE;
    GLenum dstRGB = GL_ZERO;
    GLenum srcAlpha = GL_ONE;
    GLenum dstAlpha = GL_ZERO;
    GLenum equationRGB = GL_FUNC_ADD;
    GLenum equationAlpha = GL_FUNC_ADD;
};

struct GLBlendState {
    GLenum srcRGB = GL_ONE;
    GLenum dstRGB = GL_ZERO;
    GLenum srcAlpha = GL_ONE;
    GLenum dstAlpha = GL_ZERO;
    GLenum equationRGB = GL_FUNC_ADD;
    GLenum equationAlpha = GL_FUNC_ADD;
    GLfloat color[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    std::array<GLboolean, 4> colorMask = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    std::array<std::array<GLboolean, 4>, 8> indexedColorMasks{};
    std::array<GLBlendPerTarget, 8> indexedBlend{};
    // Blend enable per draw buffer; entry 0 follows the BLEND capability.
    std::array<bool, 8> indexedEnabled{};
    GLfloat minSampleShading = 0.0f;
};

struct GLDepthState {
    GLenum func = GL_LESS;
    GLboolean writeMask = GL_TRUE;
};

struct GLStencilFaceState {
    GLenum func = GL_ALWAYS;
    GLint ref = 0;
    GLuint valueMask = ~0u;
    GLenum fail = GL_KEEP;
    GLenum depthFail = GL_KEEP;
    GLenum depthPass = GL_KEEP;
    GLuint writeMask = ~0u;
};

struct GLStencilState {
    GLStencilFaceState front;
    GLStencilFaceState back;
};

struct GLRasterState {
    GLenum cullFaceMode = GL_BACK;
    GLenum frontFace = GL_CCW;
    GLenum polygonFillMode = GL_FILL;   // GL_FILL, GL_LINE, or GL_POINT
    GLenum polygonModeFront = GL_FILL;
    GLenum polygonModeBack = GL_FILL;
    GLfloat polygonOffsetFactor = 0.0f;
    GLfloat polygonOffsetUnits = 0.0f;
    GLfloat polygonOffsetClamp = 0.0f;
    GLfloat lineWidth = 1.0f;
    GLfloat pointSize = 1.0f;
    GLenum pointSpriteCoordOrigin = GL_UPPER_LEFT;
};

// The polygon modes under which the polygons of a draw are filled: FILL on
// both faces, or FILL_RECTANGLE_NV on both (GL_NV_fill_rectangle), under
// which each triangle is filled as its window-aligned bounding box. The
// draw routes that choose by the polygon mode take the two alike, and draw
// points and lines as in FILL mode under either.
inline bool polygonModesFill(const GLRasterState& raster) {
    return (raster.polygonModeFront == GL_FILL &&
            raster.polygonModeBack == GL_FILL) ||
           (raster.polygonModeFront == GL_FILL_RECTANGLE_NV &&
            raster.polygonModeBack == GL_FILL_RECTANGLE_NV);
}

// The primitive types whose primitives reach the rasterizer as triangles
// when no geometry or tessellation stage runs (GL 4.6 compatibility section
// 10.1: quadrilaterals and polygons are taken apart as triangles, and the
// adjacent vertices of the adjacency types are not drawn): the primitives
// the polygon modes apply to.
inline bool primitiveModeAssemblesTriangles(GLenum mode) {
    switch (mode) {
        case GL_TRIANGLES:
        case GL_TRIANGLE_STRIP:
        case GL_TRIANGLE_FAN:
        case GL_TRIANGLES_ADJACENCY:
        case GL_TRIANGLE_STRIP_ADJACENCY:
        case GL_QUADS:
        case GL_QUAD_STRIP:
        case GL_POLYGON:
            return true;
        default:
            return false;
    }
}

struct GLFixedFunctionFogState {
    GLfloat start = 0.0f;
};

struct GLAlphaTestState {
    GLenum func = GL_ALWAYS;
    GLfloat ref = 0.0f;
};

struct GLTextureUnitState {
    std::unordered_map<GLenum, GLuint> bindings;
    std::unordered_set<GLenum> enabledCaps;
    GLuint sampler = 0;
};

// GL_MESA_pack_invert's pixel-storage parameter.
#ifndef GL_PACK_INVERT_MESA
#define GL_PACK_INVERT_MESA 0x8758
#endif

// GL_NV_primitive_restart's client state, names of the primitive restart
// enable and index of section 10.3.6.
#ifndef GL_PRIMITIVE_RESTART_NV
#define GL_PRIMITIVE_RESTART_NV 0x8558
#endif
#ifndef GL_PRIMITIVE_RESTART_INDEX_NV
#define GL_PRIMITIVE_RESTART_INDEX_NV 0x8559
#endif

// GL_AMD_depth_clamp_separate's enables of depth clamping at the near and at
// the far plane; DEPTH_CLAMP is enabled while either is.
#ifndef GL_DEPTH_CLAMP_NEAR_AMD
#define GL_DEPTH_CLAMP_NEAR_AMD 0x901E
#endif
#ifndef GL_DEPTH_CLAMP_FAR_AMD
#define GL_DEPTH_CLAMP_FAR_AMD 0x901F
#endif

// GL_EXT_depth_bounds_test's enable and bounds.
#ifndef GL_DEPTH_BOUNDS_TEST_EXT
#define GL_DEPTH_BOUNDS_TEST_EXT 0x8890
#endif
#ifndef GL_DEPTH_BOUNDS_EXT
#define GL_DEPTH_BOUNDS_EXT 0x8891
#endif

struct GLPixelStoreState {
    GLint packSwapBytes = GL_FALSE;
    GLint packLsbFirst = GL_FALSE;
    GLint packRowLength = 0;
    GLint packSkipRows = 0;
    GLint packSkipPixels = 0;
    GLint packAlignment = 4;
    GLint packImageHeight = 0;
    GLint packSkipImages = 0;
    GLint packCompressedBlockWidth = 0;
    GLint packCompressedBlockHeight = 0;
    GLint packCompressedBlockDepth = 0;
    GLint packCompressedBlockSize = 0;
    GLint unpackSwapBytes = GL_FALSE;
    GLint unpackLsbFirst = GL_FALSE;
    GLint unpackRowLength = 0;
    GLint unpackSkipRows = 0;
    GLint unpackSkipPixels = 0;
    GLint unpackAlignment = 4;
    GLint unpackImageHeight = 0;
    GLint unpackSkipImages = 0;
    GLint unpackCompressedBlockWidth = 0;
    GLint unpackCompressedBlockHeight = 0;
    GLint unpackCompressedBlockDepth = 0;
    GLint unpackCompressedBlockSize = 0;
    // PACK_INVERT_MESA (GL_MESA_pack_invert): TRUE packs an image's rows
    // top to bottom.
    GLint packInvertMesa = GL_FALSE;
};

struct GLTessellationState {
    GLint patchVertices = 3;
    GLfloat defaultOuterLevel[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    GLfloat defaultInnerLevel[2] = {1.0f, 1.0f};
};

struct GLIndexedBufferBinding {
    GLuint buffer = 0;
    GLintptr offset = 0;
    GLsizeiptr size = 0;
};

class GLStateTracker {
public:
    GLStateTracker();

    void setViewport(GLint x, GLint y, GLsizei width, GLsizei height);
    const GLViewportState& viewport() const;

    void setScissor(GLint x, GLint y, GLsizei width, GLsizei height);
    const GLScissorState& scissor() const;

    void setDepthRange(GLdouble nearValue, GLdouble farValue);
    const GLDepthRangeState& depthRange() const;

    // GL_EXT_depth_bounds_test: DepthBoundsEXT's bounds, set as given (the
    // command clamps and checks them).
    void setDepthBounds(GLdouble zmin, GLdouble zmax);
    const GLDepthBoundsState& depthBounds() const;

    // Per-viewport-index state (GL 4.1 ARB_viewport_array).
    static constexpr std::size_t kMaxViewports = 16;
    void setViewportIndexed(GLuint index, GLfloat x, GLfloat y, GLfloat w, GLfloat h);
    void setViewportArray(GLuint first, GLsizei count, const GLfloat* v);
    void setScissorIndexed(GLuint index, GLint left, GLint bottom, GLsizei width, GLsizei height);
    void setScissorArray(GLuint first, GLsizei count, const GLint* v);
    void setDepthRangeIndexed(GLuint index, GLdouble nearVal, GLdouble farVal);
    void setDepthRangeArray(GLuint first, GLsizei count, const GLdouble* v);
    bool queryFloatIndexed(GLenum target, GLuint index, GLfloat* data) const;
    bool queryDoubleIndexed(GLenum target, GLuint index, GLdouble* data) const;
    // Sprint 15 Q3-Option-B Day 8 [metal-viewport-array]: bulk read
    // accessor for the kMaxViewports indexed-viewport array. Used by
    // MetalFrameGraph to bind multiple Metal viewports via
    // `setViewports:count:` when a draw uses gl_ViewportIndex routing.
    // Returns kMaxViewports (16) entries; caller decides how many to
    // pass to Metal based on draw-time program characteristics.
    struct IndexedViewportEntry {
        GLfloat x = 0;
        GLfloat y = 0;
        GLfloat width = 1;
        GLfloat height = 1;
        GLdouble depthNear = 0.0;
        GLdouble depthFar = 1.0;
    };
    void getViewportArray(IndexedViewportEntry* outArray,
                          std::size_t outCapacity,
                          std::size_t* outCount) const;
    // Sprint 16 Day 3 [viewport_array]: sister bulk read for the
    // indexed-scissor array. Mirrors getViewportArray; needed because
    // Metal's setScissorRects:count: must be matched 1:1 with
    // setViewports:count: when a draw uses gl_ViewportIndex routing.
    struct IndexedScissorEntry {
        GLint x = 0;
        GLint y = 0;
        GLsizei width = 1;
        GLsizei height = 1;
        bool enabled = false;
    };
    void getScissorArray(IndexedScissorEntry* outArray,
                         std::size_t outCapacity,
                         std::size_t* outCount) const;
    // Per-viewport SCISSOR_TEST state. GL 4.1 §17.3.2:
    //   Enable(SCISSOR_TEST)       → all slots TRUE
    //   Disable(SCISSOR_TEST)      → all slots FALSE
    //   Enablei(SCISSOR_TEST, i)   → slot i TRUE
    //   Disablei(SCISSOR_TEST, i)  → slot i FALSE
    //   IsEnabled(SCISSOR_TEST)    → slot 0
    //   IsEnabledi(SCISSOR_TEST,i) → slot i
    void setScissorTestIndexed(GLuint index, bool enabled);
    bool isScissorTestIndexedEnabled(GLuint index) const;

    // Tessellation state (GL 4.0).
    void setPatchParameteri(GLenum pname, GLint value);
    void setPatchParameterfv(GLenum pname, const GLfloat* values);
    const GLTessellationState& tessellationState() const;

    // Primitive-restart index (GL 3.1). Used by the drawElements
    // paths to skip restart indices when crediting
    // GL_VERTICES_SUBMITTED pipeline-stats queries, per GL 4.6 §22.3.
    void setPrimitiveRestartIndex(GLuint index);
    GLuint primitiveRestartIndex() const;

    // GL_ARB/KHR_parallel_shader_compile. Tracked for the query
    // round-trip; our compile path is synchronous so the stored
    // value has no backend effect.
    void setMaxShaderCompilerThreads(GLuint count);
    GLuint maxShaderCompilerThreads() const;

    void setClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
    void setClearColorI(GLint red, GLint green, GLint blue, GLint alpha);
    void setClearColorUI(GLuint red, GLuint green, GLuint blue, GLuint alpha);
    void restoreClearColorState(const GLClearState& clear);
    void setClearDepth(GLdouble depth);
    void setClearStencil(GLint stencil);
    const GLClearState& clearState() const;

    void setBlendFuncSeparate(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha);
    void setBlendFuncSeparatei(GLuint index, GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha);
    void setBlendEquationSeparate(GLenum equationRGB, GLenum equationAlpha);
    void setBlendEquationSeparatei(GLuint index, GLenum equationRGB, GLenum equationAlpha);
    void setBlendColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
    void setColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
    void setColorMaski(GLuint index, GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
    // Blending enabled for one draw buffer (GL 4.6 17.3.6). Enable and
    // Disable of BLEND set every draw buffer; IsEnabled(BLEND) reads draw
    // buffer 0. An index at or above 8 (MAX_DRAW_BUFFERS) is ignored.
    void setBlendEnabledi(GLuint index, bool enabled);
    bool isBlendEnabledi(GLuint index) const;
    // True when a draw buffer's blend enable, functions, equations or
    // colour write mask differ from draw buffer 0's.
    bool drawBufferBlendStateDiffers() const;
    // One draw buffer's BLEND, BLEND_SRC / BLEND_DST (the RGB functions),
    // BLEND_{SRC,DST}_{RGB,ALPHA}, BLEND_EQUATION_{RGB,ALPHA} or
    // COLOR_WRITEMASK (four values). False for an index at or above 8 or
    // any other pname.
    bool queryDrawBufferBlendState(GLenum pname, GLuint index, GLint* out) const;
    void setMinSampleShading(GLfloat value);
    const GLBlendState& blendState() const;
    void setSampleCoverage(GLfloat value, GLboolean invert);
    GLfloat sampleCoverageValue() const;
    GLboolean sampleCoverageInvert() const;
    GLbitfield sampleCoverageMask() const;
    void setSampleMask(GLuint index, GLbitfield mask);
    GLbitfield sampleMask(GLuint index) const;
    // GL_NV_alpha_to_coverage_dither_control: ALPHA_TO_COVERAGE_DITHER_MODE_NV,
    // the kind of conversion alpha to coverage makes of a fragment's alpha
    // (GL 4.6 core section 17.3.1, the extension's change to it); initially
    // ALPHA_TO_COVERAGE_DITHER_DEFAULT_NV. The caller checks the mode.
    void setAlphaToCoverageDitherMode(GLenum mode);
    GLenum alphaToCoverageDitherMode() const;

    void setDepthFunc(GLenum func);
    void setDepthMask(GLboolean flag);
    const GLDepthState& depthState() const;

    void setStencilFuncSeparate(GLenum face, GLenum func, GLint ref, GLuint mask);
    void setStencilOpSeparate(GLenum face, GLenum fail, GLenum depthFail, GLenum depthPass);
    void setStencilMaskSeparate(GLenum face, GLuint mask);
    const GLStencilState& stencilState() const;

    void setCullFace(GLenum mode);
    void setFrontFace(GLenum mode);
    void setPolygonMode(GLenum face, GLenum mode);
    // GL_NV_fill_rectangle: whether both polygon modes are
    // FILL_RECTANGLE_NV, under which a triangle is rasterized as its
    // window-aligned bounding box; and whether the two modes agree on it
    // (both are or neither is), without which Begin and every drawing command
    // generate INVALID_OPERATION.
    bool fillRectangleRasterization() const;
    bool fillRectangleModesAgree() const;
    void setPolygonFillMode(GLenum mode);
    void setPolygonOffset(GLfloat factor, GLfloat units);
    void setPolygonOffsetClamp(GLfloat factor, GLfloat units, GLfloat clamp);
    void setLineWidth(GLfloat width);
    void setPointSize(GLfloat size);
    void setPointSpriteCoordOrigin(GLenum origin);
    void setProvokingVertexMode(GLenum mode);
    GLenum provokingVertexMode() const;
    void setHint(GLenum target, GLenum mode);
    const GLRasterState& rasterState() const;
    void setAlphaFunc(GLenum func, GLfloat ref);
    const GLAlphaTestState& alphaTestState() const;
    void setFogFloat(GLenum pname, GLfloat value);
    const GLFixedFunctionFogState& fogState() const;

    void enable(GLenum cap);
    void disable(GLenum cap);
    bool isEnabled(GLenum cap) const;
    void setTextureEnableIndexed(GLenum cap, GLuint unit, bool enabled);
    bool isTextureEnableIndexed(GLenum cap, GLuint unit) const;

    bool queryBoolean(GLenum pname, GLboolean* out) const;
    bool queryInteger(GLenum pname, GLint* out) const;
    bool queryInteger64(GLenum pname, GLint64* out) const;
    bool queryFloat(GLenum pname, GLfloat* out) const;
    bool queryDouble(GLenum pname, GLdouble* out) const;

    void bindBuffer(GLenum target, GLuint object);
    GLuint boundBuffer(GLenum target) const;
    void bindIndexedBuffer(GLenum target, GLuint index, GLuint object, GLintptr offset, GLsizeiptr size);
    GLIndexedBufferBinding indexedBufferBinding(GLenum target, GLuint index) const;
    void deleteBufferBindings(GLuint object);
    void bindTexture(GLenum target, GLuint object);
    GLuint boundTexture(GLenum target) const;
    // Phase 8X Group 4d follow-up⁷ — explicit-unit accessor used by the
    // draw-time sampler resolution path to read texture bindings from
    // units other than the active `glActiveTexture` pointer.
    GLuint boundTextureOnUnit(GLuint unit, GLenum target) const;
    // Any-target variant: returns the first non-zero texture bound to
    // `unit` across any target, along with its target via *outTarget.
    // Used by the draw-time sampler binding path when the shader's
    // sampler type can't be recovered from reflection (e.g. sampler2DArray,
    // samplerCube, usampler2D — any non-plain-2D binding).
    GLuint boundTextureOnUnitAny(GLuint unit, GLenum* outTarget) const;
    void deleteTextureBindings(GLuint object);
    void bindRenderbuffer(GLuint object);
    GLuint boundRenderbuffer() const;
    void deleteRenderbufferBinding(GLuint object);

    void setActiveTextureUnit(GLuint unit);
    GLuint activeTextureUnit() const;
    // CLIENT_ACTIVE_TEXTURE, the client texture unit selector: client
    // state of its own beside ACTIVE_TEXTURE (GL 4.6 compatibility
    // table 23.8).
    void setClientActiveTextureUnit(GLuint unit);
    GLuint clientActiveTextureUnit() const;
    void bindSampler(GLuint unit, GLuint object);
    GLuint boundSampler(GLuint unit) const;
    void deleteSamplerBindings(GLuint object);

    void setPixelStore(GLenum pname, GLint value);
    const GLPixelStoreState& pixelStore() const;

    void bindVertexArray(GLuint vao);
    GLuint boundVertexArray() const;
    void bindDrawFramebuffer(GLuint framebuffer);
    GLuint boundDrawFramebuffer() const;
    void bindReadFramebuffer(GLuint framebuffer);
    GLuint boundReadFramebuffer() const;
    void deleteFramebufferBindings(GLuint framebuffer);
    bool setDrawBuffers(GLsizei count, const GLenum* buffers);
    GLenum drawBuffer(GLuint index) const;
    bool setReadBuffer(GLenum buffer);
    GLenum readBuffer() const;
    void useProgram(GLuint program);
    GLuint currentProgram() const;
    // GL 4.1 separable program pipelines (glBindProgramPipeline).
    // Stored here rather than in glBindProgramPipeline's entry-point
    // impl so drawArrays / drawElements can consult it when
    // `currentProgram() == 0` (a program pipeline supplies the
    // program stages instead of a single linked program). Returns
    // 0 when no pipeline is bound.
    void setCurrentProgramPipeline(GLuint pipeline);
    GLuint currentProgramPipeline() const;

    // GL_EXT_separate_shader_objects, its Required State: the current
    // vertex, geometry and fragment shader programs and the active program
    // the Uniform commands update. UseProgram(p) is UseShaderProgramEXT of
    // each stage and ActiveProgramEXT with p, so the GL command UseProgram
    // sets all four (setExtProgramsFromUseProgram); each command of the
    // extension sets one and leaves the program UseProgram made current as
    // it was. Until one of them runs the four hold that program, and the
    // accessors below answer what currentProgram() answers.
    void setExtProgramsFromUseProgram(GLuint program);
    void setExtStageProgram(GLenum stage, GLuint program);
    void setExtActiveProgram(GLuint program);
    GLuint extStageProgram(GLenum stage) const;
    GLuint extActiveProgram() const;
    bool extStageBindingsSet() const;
    // A program is bound to a stage or active through the extension's
    // commands: a bound program pipeline object then supplies neither a
    // stage nor the uniform target (ARB_separate_shader_objects,
    // Dependencies on EXT_separate_shader_objects).
    bool extProgramsEstablished() const;
    // The program is bound to a stage or active through those commands, so
    // it is part of the current rendering state.
    bool extBindingsReferenceProgram(GLuint program) const;
    // CURRENT_PROGRAM, which ACTIVE_PROGRAM_EXT aliases: the program the
    // last of UseProgram and ActiveProgramEXT named.
    GLuint currentProgramQueryValue() const;
    // The program the Uniform commands update: the active program once the
    // extension's commands have run, else the current program.
    GLuint uniformCommandProgram() const;
    // The draw the stage bindings make once a program is bound to a stage
    // or active through the extension's commands (the context computes it:
    // GLContext::Impl::refreshExtDrawBindings): while it is active,
    // currentProgram() and currentProgramPipeline(), which every draw route
    // reads, answer that draw's program (a program whose stages draw
    // alone) or the pipeline object that composes the stage programs; with
    // neither, every stage is fixed-function. UseProgram ends it.
    void setExtDrawBindings(bool active, GLuint program, GLuint pipeline);
    // The draw's program while the bindings decide the draw (the assembly
    // programs' draw scope puts its own program there for one draw).
    void setExtDrawProgram(GLuint program);
    bool extDrawBindingsActive() const;
    // The program UseProgram made current and the program pipeline object
    // BindProgramPipeline bound, whatever the stage bindings decide.
    GLuint programBoundByUseProgram() const;
    GLuint programPipelineBinding() const;

    // GL 4.5 ClipControl state.
    void setClipOrigin(GLenum origin);
    GLenum clipOrigin() const;
    void setClipDepthMode(GLenum depth);
    GLenum clipDepthMode() const;

    void markDirty(DirtyBit bit);
    // C51 draw-prep memo: monotonic generation — bumped by every dirty
    // marking AND by binding mutators outside the DirtyBit system
    // (texture/sampler/indexed-buffer/VAO/program binds, plus explicit
    // context-side bumps for texture/sampler parameter edits). A
    // matching generation means no state-derived draw-prep input changed.
    std::uint64_t stateGeneration() const { return stateGeneration_; }
    void bumpStateGeneration() { ++stateGeneration_; }
    // C52(a) instrument: per-domain generations for bust-topology
    // attribution (observation-only; the memo still keys on the global
    // generation). A mutator may advance more than one domain (e.g.
    // bindTexture also marks Program dirty) — analysis reads the SET of
    // advanced domains per bust; documented caveat.
    enum StateDomain : unsigned {
        kDomainTexture = 0, kDomainBuffer, kDomainVertexInput,
        kDomainFixedFunction, kDomainProgram, kDomainFramebuffer,
        kDomainCount
    };
    std::uint64_t domainGeneration(unsigned d) const { return domainGenerations_[d]; }
    void bumpDomain(unsigned d) { ++stateGeneration_; ++domainGenerations_[d]; }
    bool isDirty(DirtyBit bit) const;
    void clearDirty(DirtyBit bit);
    std::uint32_t dirtyMask() const;

    // Returns true if a draw command may proceed under the current state. In core
    // profile this rejects VAO 0 (the default vertex array) — bound by spec to be
    // GL_INVALID_OPERATION since 3.2 core. Compatibility profile permits VAO 0 as
    // the default vertex array. Either profile rejects front and back polygon
    // modes of which only one is FILL_RECTANGLE_NV (GL_NV_fill_rectangle). The
    // caller is responsible for translating a false return into the
    // appropriate GL error and skipping applyDirtyStateForDraw.
    bool validateForDraw() const;

    void applyDirtyStateForDraw(GLObjectStore& objects);

private:
    // DEPTH_CLAMP and the enables of depth clamping at each plane; false for
    // any other cap.
    bool setDepthClampPlanes(GLenum cap, bool enabled);

    // Matches advertised GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS (144) so
    // texture + sampler bindings at indices 0..143 all reach live
    // state slots. CTS `multi_bind.functional_bind_samplers`
    // probes index 48; prior 48-slot cap made queries past the
    // 48th unit return zero.
    static constexpr std::size_t kMaxTextureUnits = 144;
    static constexpr std::size_t kMaxDrawBuffers = 8;
    // Matches advertised GL_MAX_UNIFORM_BUFFER_BINDINGS (84) +
    // headroom for the other indexed buffer targets (TFB, SSBO,
    // atomic-counter). CTS `multi_bind.functional_bind_buffers_*`
    // probes UBO index 32 — the previous 32-slot cap left those
    // slots unreachable.
    static constexpr std::size_t kMaxIndexedBufferBindings = 96;

    GLViewportState viewport_;
    GLDepthRangeState depthRange_;
    GLDepthBoundsState depthBounds_;
    GLClearState clear_;
    GLScissorState scissor_;
    // Per-viewport-index arrays for GL 4.1.
    struct IndexedViewport { GLfloat x = 0, y = 0, w = 1, h = 1; };
    struct IndexedScissor { GLint x = 0, y = 0; GLsizei w = 1, h = 1; };
    std::array<IndexedViewport, kMaxViewports> indexedViewports_{};
    std::array<IndexedScissor, kMaxViewports> indexedScissors_{};
    std::array<GLDepthRangeState, kMaxViewports> indexedDepthRanges_{};
    // Per-viewport SCISSOR_TEST enable bits (GL 4.1 §17.3.2). The
    // non-indexed `glEnable(SCISSOR_TEST)` is spec-equivalent to
    // setting every slot true; `glEnablei(SCISSOR_TEST, i)` sets
    // only slot i. Initial state per spec: all slots FALSE.
    std::array<bool, kMaxViewports> indexedScissorTest_{};
    GLTessellationState tessellation_;
    GLuint primitiveRestartIndex_ = 0;
    // GL_ARB/KHR_parallel_shader_compile. Our compile path is
    // synchronous so this is purely a round-trippable setting.
    // The extension's state table gives the initial value 0xFFFFFFFF
    // (an implementation-chosen maximum) and has GetIntegerv return
    // the value as it was set. It is held as the signed 32-bit number
    // GetIntegerv reports (0xFFFFFFFF is -1), so that the boolean,
    // 64-bit, float and double queries convert that one number and
    // agree with it; converting the unsigned value instead gives a
    // float no GLint can hold.
    GLint maxShaderCompilerThreads_ = -1;
    GLBlendState blend_;
    GLfloat sampleCoverageValue_ = 1.0f;
    GLboolean sampleCoverageInvert_ = GL_FALSE;
    std::array<GLbitfield, 1> sampleMasks_ = {~0u};
    GLenum alphaToCoverageDitherMode_ = GL_ALPHA_TO_COVERAGE_DITHER_DEFAULT_NV;
    GLDepthState depth_;
    GLStencilState stencil_;
    GLRasterState raster_;
    GLFixedFunctionFogState fog_;
    GLAlphaTestState alphaTest_;
    std::unordered_map<GLenum, GLenum> hints_;
    std::unordered_set<GLenum> enabledCaps_;
    std::unordered_map<GLenum, GLuint> bufferBindings_;
    std::unordered_map<GLenum, std::array<GLIndexedBufferBinding, kMaxIndexedBufferBindings>> indexedBufferBindings_;
    std::array<GLTextureUnitState, kMaxTextureUnits> textureUnits_;
    GLPixelStoreState pixelStore_;
    GLuint activeTextureUnit_ = 0;
    GLuint clientActiveTextureUnit_ = 0;
    GLuint renderbuffer_ = 0;
    std::array<GLenum, kMaxDrawBuffers> drawBuffers_;
    GLenum readBuffer_ = GL_BACK;
    GLuint currentProgram_ = 0;
    GLuint currentProgramPipeline_ = 0;
    GLuint extVertexProgram_ = 0;
    GLuint extGeometryProgram_ = 0;
    GLuint extFragmentProgram_ = 0;
    GLuint extActiveProgram_ = 0;
    bool extStageBindingsSet_ = false;
    bool extDrawBindingsActive_ = false;
    GLuint extDrawProgram_ = 0;
    GLuint extDrawPipeline_ = 0;
    GLenum provokingVertexMode_ = GL_LAST_VERTEX_CONVENTION;
    GLuint currentVertexArray_ = 0;
    GLuint drawFramebuffer_ = 0;
    GLuint readFramebuffer_ = 0;
    std::uint32_t dirtyMask_ = 0xffffffffu;
    std::uint64_t stateGeneration_ = 1;
    std::uint64_t domainGenerations_[6] = {0, 0, 0, 0, 0, 0};
    GLenum clipOrigin_ = GL_LOWER_LEFT;
    GLenum clipDepthMode_ = GL_NEGATIVE_ONE_TO_ONE;
};

}  // namespace appgl
