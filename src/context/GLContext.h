#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <array>
#include <functional>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#include "../../include/AppGL/glcorearb.h"
#include "AppGLCommandReasons.h"
#include "MetalMemoryPressure.h"
#include "MetalResourceResidency.h"

struct SynthesizedFixedFunctionState;  // defined in GLContext.mm

namespace appgl {

class GLCapabilities;
class GLObjectStore;
class GLStateTracker;
class MatrixStateMirror;
struct GLProgramPipelineMeshComposition;
struct GLProgramObject;
struct GLProgramBinaryLinkInputs;
struct GLProgramPipelineObject;
struct GLTextureObject;
struct GLTextureImageLevel;
struct GLTextureParameters;

struct GLQueryObject;
struct AssemblyProgramObject;
struct AssemblyProgramTarget;
struct AssemblyDrawPair;
struct DrawSampleLocations;
struct WindowRectangles;
struct ViewportSwizzle;
enum class BeginEndCommandClass : std::uint8_t;  // AppGLBeginEndCommands.h
namespace assembly {
struct StateBinding;
}  // namespace assembly
namespace atifs {
struct FragmentDraw;
struct Shader;
}  // namespace atifs
class GLContext {
public:
    enum class FramebufferTextureNameError {
        InvalidOperation,
        InvalidValue,
    };
    enum class CompatMatrixCommand : GLenum {
        LoadIdentity = 1,
        LoadMatrixFloat,
        LoadMatrixDouble,
        LoadTransposeMatrixFloat,
        LoadTransposeMatrixDouble,
        MultMatrixFloat,
        MultMatrixDouble,
        MultTransposeMatrixFloat,
        MultTransposeMatrixDouble,
        Translate,
        Rotate,
        Scale,
        Ortho,
        Frustum,
        Push,
        Pop,
    };

    // contextFlags is the GL_CONTEXT_FLAGS mask the context is created with
    // (GL 4.6 section 22.2). The creation entries validate it.
    // defaultFramebufferAlphaBits: 0 makes the default framebuffer's colour
    // buffers alpha-less (the GL_ALPHA_BITS creation attribute); 8 otherwise.
    explicit GLContext(void* layer, GLbitfield contextFlags = 0,
                       GLint defaultFramebufferAlphaBits = 8);
    GLContext(GLsizei offscreenWidth, GLsizei offscreenHeight, GLbitfield contextFlags = 0,
              GLint defaultFramebufferAlphaBits = 8);
    ~GLContext();

    GLContext(const GLContext&) = delete;
    GLContext& operator=(const GLContext&) = delete;

    void setClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
    void setClearColorI(GLint red, GLint green, GLint blue, GLint alpha);
    void setClearColorUI(GLuint red, GLuint green, GLuint blue, GLuint alpha);
    void setClearDepth(GLdouble depth);
    void setClearStencil(GLint stencil);
    void clear(GLbitfield mask);
    void setViewport(GLint x, GLint y, GLsizei width, GLsizei height);
    void setScissor(GLint x, GLint y, GLsizei width, GLsizei height);
    void setDepthRange(GLdouble nearValue, GLdouble farValue);
    // GL_EXT_depth_bounds_test: DepthBoundsEXT; false after an error.
    bool setDepthBounds(GLdouble zmin, GLdouble zmax);

    // Per-viewport-index state (GL 4.1 ARB_viewport_array).
    void setViewportIndexed(GLuint index, GLfloat x, GLfloat y, GLfloat w, GLfloat h);
    void setViewportArray(GLuint first, GLsizei count, const GLfloat* v);
    void setScissorIndexed(GLuint index, GLint left, GLint bottom, GLsizei width, GLsizei height);
    void setScissorArray(GLuint first, GLsizei count, const GLint* v);
    // GL_EXT_window_rectangles: WindowRectanglesEXT (the extension's section
    // 17.3.X), placed in a display list under construction; false when it
    // raised an error. The state (MetalFrameGraph.h WindowRectangles) is read
    // by the draws, clears, blits and pixel rectangles into a framebuffer
    // object.
    bool setWindowRectangles(GLenum mode, GLsizei count, const GLint* box);
    const WindowRectangles& windowRectanglesState() const;
    // Its state values while the extension is advertised:
    // WINDOW_RECTANGLE_MODE_EXT, MAX_WINDOW_RECTANGLES_EXT and
    // NUM_WINDOW_RECTANGLES_EXT. False for any other name.
    bool queryWindowRectangleState(GLenum pname, GLdouble& value) const;
    // WINDOW_RECTANGLE_EXT at `index` while the extension is advertised: 1
    // with the box in `box`, -1 after INVALID_VALUE for an index of
    // MAX_WINDOW_RECTANGLES_EXT or more, 0 for any other name.
    int queryWindowRectangleBox(GLenum target, GLuint index, GLint box[4]);
    // GL_NV_viewport_swizzle: ViewportSwizzleNV (the extension's section
    // 13.X), placed in a display list under construction; false when it
    // raised an error. The state (MetalFrameGraph.h ViewportSwizzle) is read
    // by every route that hands clip coordinates on to clipping.
    bool setViewportSwizzle(GLuint index, GLenum swizzlex, GLenum swizzley,
                            GLenum swizzlez, GLenum swizzlew);
    const ViewportSwizzle& viewportSwizzleState() const;
    // The swizzles a draw being encoded hands the encoder: none while its
    // clip coordinates were computed and swizzled on the CPU.
    ViewportSwizzle viewportSwizzleForDraw() const;
    // VIEWPORT_SWIZZLE_{X,Y,Z,W}_NV of viewport `index` while the extension
    // is advertised: 1 with the value in `value`, -1 after INVALID_VALUE for
    // an index of MAX_VIEWPORTS or more, 0 for any other name.
    int queryViewportSwizzle(GLenum target, GLuint index, GLint& value);
    void setDepthRangeIndexed(GLuint index, GLdouble nearVal, GLdouble farVal);
    void setDepthRangeArray(GLuint first, GLsizei count, const GLdouble* v);
    bool queryFloatIndexed(GLenum target, GLuint index, GLfloat* data);
    bool queryDoubleIndexed(GLenum target, GLuint index, GLdouble* data);
    bool queryBooleanIndexed(GLenum target, GLuint index, GLboolean* data);

    // Tessellation state (GL 4.0).
    void setPatchParameteri(GLenum pname, GLint value);
    void setPatchParameterfv(GLenum pname, const GLfloat* values);

    // Shader precision query (GL 4.1).
    void getShaderPrecisionFormat(GLenum shadertype, GLenum precisiontype, GLint* range, GLint* precision);
    void setBlendFuncSeparate(GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha);
    void setBlendFuncSeparatei(GLuint index, GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha);
    void setBlendEquationSeparate(GLenum equationRGB, GLenum equationAlpha);
    void setBlendEquationSeparatei(GLuint index, GLenum equationRGB, GLenum equationAlpha);
    void setBlendColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
    void setColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
    void setColorMaski(GLuint index, GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha);
    void setMinSampleShading(GLfloat value);
    // GL_NV_alpha_to_coverage_dither_control: AlphaToCoverageDitherControlNV,
    // placed in a display list under construction; false when it raised an
    // error.
    bool setAlphaToCoverageDitherControl(GLenum mode);
    void setDepthFunc(GLenum func);
    void setDepthMask(GLboolean flag);
    void setStencilFuncSeparate(GLenum face, GLenum func, GLint ref, GLuint mask);
    void setStencilOpSeparate(GLenum face, GLenum fail, GLenum depthFail, GLenum depthPass);
    void setStencilMaskSeparate(GLenum face, GLuint mask);
    void setCullFace(GLenum mode);
    void setFrontFace(GLenum mode);
    void setPolygonMode(GLenum face, GLenum mode);
    void setPolygonOffset(GLfloat factor, GLfloat units);
    void setLineWidth(GLfloat width);
    void setPointSize(GLfloat size);
    bool setPointSpriteCoordOrigin(GLenum origin);
    bool provokingVertex(GLenum mode);
    bool setAlphaFuncCompat(GLenum func, GLfloat ref);
    void setHint(GLenum target, GLenum mode);
    void setShadeModel(GLenum mode);
    GLenum shadeModel() const;
    void flush();
    void finish();
    void swapBuffers();
    AppGLCommandSubmissionDebugCounters commandSubmissionDebugCounters() const;
    bool readPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels);
    // ReadPixels and ReadnPixels as the client asked for them: readPixels,
    // then the rows in top-to-bottom order while PACK_INVERT_MESA is TRUE
    // (GL_MESA_pack_invert). The runtime's own reads of the framebuffer
    // call readPixels.
    bool readPixelsClient(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void* pixels);
    bool queryBoolean(GLenum pname, GLboolean* data);
    bool queryInteger(GLenum pname, GLint* data);
    bool queryInteger64(GLenum pname, GLint64* data);
    bool queryIntegerIndexed(GLenum pname, GLuint index, GLint* data);
    bool queryInteger64Indexed(GLenum pname, GLuint index, GLint64* data);
    bool queryFloat(GLenum pname, GLfloat* data);
    /* queryFloat applies the ARB_color_buffer_float fragment clamp on top of this. */
    bool queryFloatUnclamped(GLenum pname, GLfloat* data);
    bool queryDouble(GLenum pname, GLdouble* data);
    // The light model's LIGHT_MODEL_LOCAL_VIEWER (GL 4.6 compatibility
    // table 23.13) in a context that exposes the compatibility profile.
    // False for any other name.
    bool queryLightModelState(GLenum pname, GLdouble& value) const;
    // The value of SAMPLES: the sample count of the framebuffer bound to
    // DRAW_FRAMEBUFFER (GL 4.6 sections 9.2.3.1 and 9.4.5).
    GLsizei drawFramebufferSampleCount() const;
    // GL_ARB_sample_locations' state values, while the extension is
    // advertised: SAMPLE_LOCATION_SUBPIXEL_BITS_ARB and the grid's width and
    // height (of the draw framebuffer, zero while it is incomplete) and
    // PROGRAMMABLE_SAMPLE_LOCATION_TABLE_SIZE_ARB. False for any other name.
    bool querySampleLocationState(GLenum pname, GLdouble& value) const;
    // The sample locations a draw into the framebuffer bound for drawing
    // rasterizes with (MetalFrameGraph.h): its programmable ones while they
    // are enabled and the framebuffer is multisample, else the defaults.
    void drawFramebufferSampleLocations(DrawSampleLocations& out) const;
    bool getFragmentShadingRatesEXT(GLsizei samples, GLsizei maxCount, GLsizei* count, GLenum* shadingRates);
    bool shadingRateEXT(GLenum rate);
    bool shadingRateCombinerOpsEXT(GLenum combinerOp0, GLenum combinerOp1);
    bool framebufferShadingRateEXT(GLenum target,
                                   GLenum attachment,
                                   GLuint texture,
                                   GLint baseLayer,
                                   GLsizei numLayers,
                                   GLsizei texelWidth,
                                   GLsizei texelHeight);
    void setEnabled(GLenum cap, bool enabled);
    bool isEnabled(GLenum cap) const;
    bool clampColor(GLenum target, GLenum clamp);
    // MSAA-TAIL-5: true between glBegin and glEnd. GL 4.6 §10.7.4 makes
    // most commands INVALID_OPERATION there; entry points outside
    // GLContext (AppGLGroup8) need this to enforce it.
    bool immediateModeActiveCompat() const;

    // GL 4.6 compatibility section 10.7.5: between the execution of Begin
    // and End a command other than those allowed there generates
    // INVALID_OPERATION and has no other effect. The entry points ask
    // admitCommand before a command runs (Runtime::admitCommand): false
    // when the command must not run, with its error recorded.
    // commandChecksApply() is the cheap test before it: whether the rule
    // can refuse anything in this context now. APPGL_BEGIN_END_ERRORS=0 in
    // the environment turns the rule off.
    bool commandChecksApply() const;
    bool admitCommand(BeginEndCommandClass commandClass, std::string_view functionName);

    // ARB_color_buffer_float: the alpha-test reference clamped iff the draw
    // buffer is fixed-point (GL 4.6 compat §17.3.4). Draw-side readers outside
    // the Impl (the translated-draw state populate) reach the rule through this.
    GLfloat alphaTestReferenceForDraw() const;

    void setDebugCallback(GLDEBUGPROC callback, const void* userParam);
    void emitDebugMessage(GLenum source, GLenum type, GLuint id, GLenum severity, std::string_view message);
    void setDebugMessageControl(GLenum source, GLenum type, GLenum severity, GLsizei count, const GLuint* ids, GLboolean enabled);
    void insertDebugMessage(GLenum source, GLenum type, GLuint id, GLenum severity, std::string_view message);
    GLuint getDebugMessageLog(
        GLuint count,
        GLsizei bufSize,
        GLenum* sources,
        GLenum* types,
        GLuint* ids,
        GLenum* severities,
        GLsizei* lengths,
        GLchar* messageLog
    );
    void pushDebugGroup(GLenum source, GLuint id, std::string_view message);
    bool popDebugGroup();
    // `extNaming` applies EXT_debug_label's reading of a name: one reserved
    // by glGen* is an object of its type, and a name that is not an object
    // of the type is INVALID_OPERATION (KHR_debug: INVALID_VALUE, and only
    // bound or created objects are labelled).
    void setObjectLabel(GLenum identifier, GLuint name, std::string_view label, bool extNaming = false);
    void getObjectLabel(GLenum identifier, GLuint name, GLsizei bufSize, GLsizei* length, GLchar* label,
                        bool extNaming = false);
    void setObjectPtrLabel(const void* ptr, std::string_view label);
    void getObjectPtrLabel(const void* ptr, GLsizei bufSize, GLsizei* length, GLchar* label);
    bool getPointer(GLenum pname, void** params);

    bool genBuffers(GLsizei count, GLuint* buffers);
    bool deleteBuffers(GLsizei count, const GLuint* buffers);
    bool isBuffer(GLuint buffer) const;
    bool bindBuffer(GLenum target, GLuint buffer);
    bool bindBufferBase(GLenum target, GLuint index, GLuint buffer);
    bool bindBufferRange(GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size);
    bool bindBufferOffset(GLenum target, GLuint index, GLuint buffer, GLintptr offset);
    bool bufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage);
    bool bufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data);
    bool copyBufferSubData(GLenum readTarget, GLenum writeTarget, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size);
    bool getBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, void* data);
    void* mapBuffer(GLenum target, GLenum access);
    void* mapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access);
    GLboolean unmapBuffer(GLenum target);
    bool flushMappedBufferRange(GLenum target, GLintptr offset, GLsizeiptr length);
    bool getBufferParameterInteger(GLenum target, GLenum pname, GLint* params);
    bool getBufferParameterInteger64(GLenum target, GLenum pname, GLint64* params);
    bool getBufferPointer(GLenum target, GLenum pname, void** params);
    bool genVertexArrays(GLsizei count, GLuint* arrays);
    bool deleteVertexArrays(GLsizei count, const GLuint* arrays);
    bool isVertexArray(GLuint array) const;
    bool bindVertexArray(GLuint array);
    bool enableVertexAttribArray(GLuint index, bool enabled);
    bool vertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer);
    bool vertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer);
    bool vertexAttribDivisor(GLuint index, GLuint divisor);
    bool getVertexAttribInteger(GLuint index, GLenum pname, GLint* params);
    bool getVertexAttribFloat(GLuint index, GLenum pname, GLfloat* params);
    bool getVertexAttribPointer(GLuint index, GLenum pname, void** pointer);
    // GL 4.3 — separated vertex format (ARB_vertex_attrib_binding).
    bool bindVertexBuffer(GLuint bindingindex, GLuint buffer, GLintptr offset, GLsizei stride);
    bool vertexAttribFormat(GLuint attribindex, GLint size, GLenum type, GLboolean normalized, GLuint relativeoffset);
    bool vertexAttribIFormat(GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset);
    bool vertexAttribLFormat(GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset);
    bool vertexAttribBinding(GLuint attribindex, GLuint bindingindex);
    bool vertexBindingDivisor(GLuint bindingindex, GLuint divisor);
    // GL 4.1 — double-precision vertex attributes (f64→f32 narrowing).
    bool vertexAttribLPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer);
    bool setVertexAttribImmediate(GLuint index, GLint count, const GLdouble* values);
    bool setVertexAttribIImmediate(GLuint index, const GLint* values, bool isUnsigned);
    // Unpacks one packed vertex word of `type` GL_INT_2_10_10_10_REV or
    // GL_UNSIGNED_INT_2_10_10_10_REV (x in bits 0-9, y in 10-19, z in 20-29,
    // w in 30-31) into four floats: as integers, or, when `normalized`, as
    // normalized fixed-point (GL 4.6 §2.3.5.1: unsigned c / (2^b - 1),
    // signed max(c / (2^(b-1) - 1), -1)).
    static void unpackPacked2101010(GLenum type, GLuint packed, bool normalized, GLfloat out[4]);
    bool setVertexAttribLImmediate(GLuint index, GLint count, const GLdouble* values);
    bool getVertexAttribLdv(GLuint index, GLenum pname, GLdouble* params);
    // GetVertexAttribIiv / GetVertexAttribIuiv: CURRENT_VERTEX_ATTRIB as four
    // signed or four unsigned integers, every other pname as
    // getVertexAttribInteger answers it.
    bool getVertexAttribIiv(GLuint index, GLenum pname, GLint* params);
    bool getVertexAttribIuiv(GLuint index, GLenum pname, GLuint* params);
    bool activeTexture(GLenum texture);
    bool clientActiveTexture(GLenum texture);
    bool genTextures(GLsizei count, GLuint* textures);
    bool deleteTextures(GLsizei count, const GLuint* textures);
    bool isTexture(GLuint texture) const;
    bool bindTexture(GLenum target, GLuint texture);
    bool texImage(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type, const void* pixels);
    bool copyTexImage1D(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLint border);
    bool copyTexImage2D(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border);
    bool copyTexImage2DImpl(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei width, GLsizei height, GLint border, bool allowOneDimensionalTarget);
    bool texSubImage(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void* pixels);
    bool copyTexSubImage1D(GLenum target, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width);
    bool copyTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height);
    bool copyTexSubImage3D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height);
    // Sprint 17 Day 7+ Bank-Group-E: compressed texture upload.
    // Allocates a Metal texture with the matching MTLPixelFormat (per
    // GLCapabilities format table) and uploads the user payload via
    // replaceRegion with compressed-block pixel-store layout.
    bool compressedTexImage(GLenum target, GLint level, GLenum internalformat,
                            GLsizei width, GLsizei height, GLsizei depth,
                            GLsizei imageSize, const void* data);
    // R1.0-c item #12 — GL 4.6 §8.11 Table 8.23 GL_TEXTURE_COMPRESSED /
    // GL_TEXTURE_COMPRESSED_IMAGE_SIZE. Plain-C++ callers (AppGLGroup8.cpp)
    // cannot include GLContextTextureHelpers.h because it imports Foundation,
    // so the block-size arithmetic is exposed through this thin accessor
    // instead of being duplicated. Returns false for a non-compressed format
    // (both out-params are still written: compressed = GL_FALSE, size = 0).
    bool compressedLevelImageSize(GLenum internalFormat,
                                  GLsizei width, GLsizei height, GLsizei depth,
                                  GLint* outCompressed, GLint* outImageSize) const;
    // OES_texture_compression_astc: whether internalFormat is a format of
    // three-dimensional ASTC blocks while the extension is offered. Exposed
    // to the same plain-C++ callers as compressedLevelImageSize.
    bool astcVolumeFormatAccepted(GLenum internalFormat) const;
    // 3DFX_texture_compression_FXT1: whether internalFormat is one of its
    // two formats while the extension is offered. Exposed to the same
    // plain-C++ callers as compressedLevelImageSize.
    bool fxt1FormatAccepted(GLenum internalFormat) const;
    // GL 4.6 core section 8.7: whether CompressedTexImage*D takes
    // internalFormat for target: a specific compressed internal format the
    // context offers, never a generic one, and a target other than
    // TEXTURE_RECTANGLE. Exposed to the same plain-C++ callers as
    // compressedLevelImageSize.
    bool compressedImageFormatAccepted(GLenum target, GLenum internalFormat) const;
    // GL_TEXTURE_INTERNAL_FORMAT of a level from its stored and requested
    // internal formats: a generic compressed request stored uncompressed
    // reports the generic's base internal format (GL 4.6 section 8.5).
    // Exposed to the same plain-C++ callers as compressedLevelImageSize.
    GLenum reportedTextureInternalFormat(GLenum storageInternalFormat,
                                         GLenum requestedInternalFormat) const;
    // normalizedBorderColor: the *iv entry points (equation 2.2 / 2.3 for
    // GL_TEXTURE_BORDER_COLOR); the I*iv entry points pass false.
    bool texParameterInteger(GLenum target, GLenum pname, const GLint* params, bool normalizedBorderColor = false);
    bool texParameterUnsignedInteger(GLenum target, GLenum pname, const GLuint* params);
    bool texParameterFloat(GLenum target, GLenum pname, const GLfloat* params);
    bool getTexParameterInteger(GLenum target, GLenum pname, GLint* params, bool normalizedBorderColor = false);
    bool getTexParameterUnsignedInteger(GLenum target, GLenum pname, GLuint* params);
    bool getTexParameterFloat(GLenum target, GLenum pname, GLfloat* params);
    bool generateMipmap(GLenum target);
    bool texStorage(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth);
    // `immutable` = TexStorage*Multisample / TextureStorage*Multisample semantics (§8.19: unsized
    // base formats are INVALID_ENUM). glTexImage2D/3DMultisample pass false: §8.8 lets a
    // mutable multisample texture take GL_RGBA and friends.
    bool texStorageMultisample(GLenum target, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedsamplelocations, bool immutable = true);
    bool texPageCommitment(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLboolean commit);
    bool texturePageCommitment(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLboolean commit);
    bool texBufferRange(GLenum target, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size, bool wholeBuffer = false);
    // Buffer textures (section 8.9): whether one can take internalformat,
    // and the bytes one texel of it takes in the buffer (0 when it cannot).
    static bool acceptsBufferTextureFormat(GLenum internalformat);
    static GLint bufferTextureTexelSize(GLenum internalformat);
    bool pixelStore(GLenum pname, GLint value);
    bool genRenderbuffers(GLsizei count, GLuint* renderbuffers);
    bool deleteRenderbuffers(GLsizei count, const GLuint* renderbuffers);
    bool isRenderbuffer(GLuint renderbuffer) const;
    bool bindRenderbuffer(GLenum target, GLuint renderbuffer);
    bool renderbufferStorage(GLenum target, GLenum internalformat, GLsizei width, GLsizei height, GLsizei samples);
    // Renderbuffer storage (section 9.2.4): whether a renderbuffer can take
    // internalformat, the one table of every storage entry point.
    static bool acceptsRenderbufferFormat(GLenum internalformat);
    bool getRenderbufferParameterInteger(GLenum target, GLenum pname, GLint* params);
    bool genFramebuffers(GLsizei count, GLuint* framebuffers);
    bool deleteFramebuffers(GLsizei count, const GLuint* framebuffers);
    bool isFramebuffer(GLuint framebuffer) const;
    bool bindFramebuffer(GLenum target, GLuint framebuffer);
    GLenum checkFramebufferStatus(GLenum target) const;
    bool framebufferTexture(GLenum target,
                            GLenum attachment,
                            GLenum textarget,
                            GLuint texture,
                            GLint level,
                            GLint layer,
                            bool layered,
                            FramebufferTextureNameError nameError);
    bool framebufferTextureMultiviewOVR(GLenum target, GLenum attachment, GLuint texture, GLint level, GLint baseViewIndex, GLsizei numViews);
    bool framebufferRenderbuffer(GLenum target, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
    bool blitFramebuffer(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter);
    bool getFramebufferAttachmentParameterInteger(GLenum target, GLenum attachment, GLenum pname, GLint* params) const;
    bool drawBuffer(GLenum buffer);
    bool drawBuffers(GLsizei count, const GLenum* buffers);
    bool readBuffer(GLenum buffer);
    bool genSamplers(GLsizei count, GLuint* samplers);
    bool deleteSamplers(GLsizei count, const GLuint* samplers);
    bool isSampler(GLuint sampler) const;
    bool bindSampler(GLuint unit, GLuint sampler);
    bool samplerParameterInteger(GLuint sampler, GLenum pname, const GLint* params, bool normalizedBorderColor = false);
    bool samplerParameterUnsignedInteger(GLuint sampler, GLenum pname, const GLuint* params);
    bool samplerParameterFloat(GLuint sampler, GLenum pname, const GLfloat* params);
    bool getSamplerParameterInteger(GLuint sampler, GLenum pname, GLint* params, bool normalizedBorderColor = false);
    bool getSamplerParameterUnsignedInteger(GLuint sampler, GLenum pname, GLuint* params);
    bool getSamplerParameterFloat(GLuint sampler, GLenum pname, GLfloat* params);

    GLuint createShader(GLenum stage);
    bool deleteShader(GLuint shader);
    bool isShader(GLuint shader) const;
    bool shaderSource(GLuint shader, GLsizei count, const GLchar* const* strings, const GLint* length);
    bool compileShader(GLuint shader, bool clearIncludeSearchPaths = true);
    // ARB_shading_language_include: the named-string tree and the compile
    // with search points. Error semantics follow the extension spec.
    void namedStringARB(GLenum type, GLint namelen, const GLchar* name, GLint stringlen, const GLchar* string);
    void deleteNamedStringARB(GLint namelen, const GLchar* name);
    bool compileShaderIncludeARB(GLuint shader, GLsizei count, const GLchar* const* path, const GLint* length);
    GLboolean isNamedStringARB(GLint namelen, const GLchar* name) const;
    void getNamedStringARB(GLint namelen, const GLchar* name, GLsizei bufSize, GLint* stringlen, GLchar* string);
    void getNamedStringivARB(GLint namelen, const GLchar* name, GLenum pname, GLint* params);
    bool getShaderiv(GLuint shader, GLenum pname, GLint* params);
    bool getShaderInfoLog(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
    bool getShaderSource(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* source);

    GLuint createProgram();
    bool deleteProgram(GLuint program);
    void finalizeDeletedProgramIfUnused(GLuint program);
    bool isProgram(GLuint program) const;
    bool attachShader(GLuint program, GLuint shader);
    bool detachShader(GLuint program, GLuint shader);
    bool linkProgram(GLuint program);
    // GL 4.6 section 7.5: the program binary of a linked program in the
    // runtime's one binary format, and the load of such a binary.
    bool getProgramBinary(GLuint program, GLsizei bufSize, GLsizei* length, GLenum* binaryFormat, void* binary);
    bool programBinary(GLuint program, GLenum binaryFormat, const void* binary, GLsizei length);
    bool useProgram(GLuint program);
    // GL_EXT_separate_shader_objects (GLContextShaderProgramQuery.inc.mm).
    bool extSeparateShaderObjectsAvailable() const;
    bool useShaderProgramEXT(GLenum type, GLuint program);
    bool activeProgramEXT(GLuint program);
    bool queryExtSeparateShaderObjectState(GLenum pname, GLuint& value) const;
    bool validateProgram(GLuint program);
    bool getProgramiv(GLuint program, GLenum pname, GLint* params);
    bool getProgramInfoLog(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
    bool getAttachedShaders(GLuint program, GLsizei maxCount, GLsizei* count, GLuint* shaders);
    bool bindAttribLocation(GLuint program, GLuint index, const GLchar* name);
    GLint getAttribLocation(GLuint program, const GLchar* name);
    bool getActiveAttrib(GLuint program, GLuint index, GLsizei bufSize, GLsizei* length, GLint* size, GLenum* type, GLchar* name);
    GLint getUniformLocation(GLuint program, const GLchar* name);
    bool getActiveUniform(GLuint program, GLuint index, GLsizei bufSize, GLsizei* length, GLint* size, GLenum* type, GLchar* name);
    bool getUniformfv(GLuint program, GLint location, GLfloat* params);
    bool getUniformiv(GLuint program, GLint location, GLint* params);
    bool getUniformuiv(GLuint program, GLint location, GLuint* params);
    bool getUniformdv(GLuint program, GLint location, GLdouble* params);
    bool getUniformInt64(GLuint program, GLint location, bool isSigned, void* params);
    bool getnUniformInt64(GLuint program, GLint location, GLsizei bufSize, bool isSigned, void* params);

    enum class UniformElementType { Float, Int, UnsignedInt };
    bool setUniformScalarVector(GLint location, UniformElementType element, GLint vectorSize, GLsizei count, const void* values);
    bool setUniformMatrix(GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLfloat* values);
    bool setUniformDouble(GLint location, GLint vectorSize, GLsizei count, const GLdouble* values);
    bool setUniformDoubleMatrix(GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLdouble* values);
    // GL 4.1 — glProgramUniform* family: explicit program handle variants.
    bool setUniformScalarVectorForProgram(GLuint program, GLint location, UniformElementType element, GLint vectorSize, GLsizei count, const void* values);
    bool setUniformMatrixForProgram(GLuint program, GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLfloat* values);
    bool setUniformDoubleForProgram(GLuint program, GLint location, GLint vectorSize, GLsizei count, const GLdouble* values);
    bool setUniformDoubleMatrixForProgram(GLuint program, GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLdouble* values);
    // GL_ARB_gpu_shader_int64: 64-bit integer scalars and vectors (isSigned picks the lane and the declared type it must match).
    bool setUniformInt64(GLint location, bool isSigned, GLint vectorSize, GLsizei count, const void* values);
    bool setUniformInt64ForProgram(GLuint program, GLint location, bool isSigned, GLint vectorSize, GLsizei count, const void* values);
    bool recordDisplayListUniformInt64(GLint location, bool isSigned, GLint vectorSize, GLsizei count, const void* values);
    bool recordDisplayListProgramUniformInt64(GLuint program, GLint location, bool isSigned, GLint vectorSize, GLsizei count, const void* values);
    bool recordDisplayListUniformScalarVector(GLint location, UniformElementType element, GLint vectorSize, GLsizei count, const void* values);
    bool recordDisplayListUniformMatrix(GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLfloat* values);
    bool recordDisplayListUniformDouble(GLint location, GLint vectorSize, GLsizei count, const GLdouble* values);
    bool recordDisplayListUniformDoubleMatrix(GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLdouble* values);
    bool recordDisplayListProgramUniformScalarVector(GLuint program, GLint location, UniformElementType element, GLint vectorSize, GLsizei count, const void* values);
    bool recordDisplayListProgramUniformMatrix(GLuint program, GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLfloat* values);
    bool recordDisplayListProgramUniformDouble(GLuint program, GLint location, GLint vectorSize, GLsizei count, const GLdouble* values);
    bool recordDisplayListProgramUniformDoubleMatrix(GLuint program, GLint location, GLint rows, GLint cols, GLsizei count, GLboolean transpose, const GLdouble* values);

    // Phase A Group 7 — drawing. See MetalFrameGraph::encodeSolidColorDraw for
    // the minimal pipeline state we currently support. Additional draw variants
    // (instanced, base-vertex, multi-draw) ship in Group 8.
    bool drawArrays(GLenum mode, GLint first, GLsizei count, GLuint drawID = 0);
    bool drawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instancecount, GLuint baseinstance = 0, GLuint drawID = 0);
    bool drawElements(GLenum mode, GLsizei count, GLenum type, const void* indices, GLuint drawID = 0);

    // GL 3.2 — base-vertex indexed drawing (ARB_draw_elements_base_vertex).
    bool drawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint basevertex, GLuint drawID = 0, bool forceDrawPrepReset = false);
    bool drawRangeElementsBaseVertex(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void* indices, GLint basevertex);
    bool drawElementsInstancedBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLint basevertex, GLuint baseinstance = 0, GLuint drawID = 0, bool forceDrawPrepReset = false);
    bool multiDrawArrays(GLenum mode, const GLint* first, const GLsizei* count, GLsizei drawcount);
    bool multiDrawElements(GLenum mode, const GLsizei* count, GLenum type, const void* const* indices, GLsizei drawcount);
    bool multiDrawElementsBaseVertex(GLenum mode, const GLsizei* count, GLenum type, const void* const* indices, GLsizei drawcount, const GLint* basevertex);

    // GL 4.2/4.3 — compute shaders and memory barriers.
    // Stubs: validate parameters and record state. Actual Metal compute encoding
    // will be wired when compute shader programs are created at link time.
    bool memoryBarrier(GLbitfield barriers);
    bool dispatchCompute(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z);
    bool dispatchComputeIndirect(GLintptr indirect);
    // GL_ARB_compute_variable_group_size: DispatchComputeGroupSizeARB.
    bool dispatchComputeGroupSize(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z,
                                  GLuint group_size_x, GLuint group_size_y, GLuint group_size_z);
    // The direct dispatch both commands share: variableGroupSize is null for
    // DispatchCompute and the command's three sizes for
    // DispatchComputeGroupSizeARB.
    bool dispatchComputeWorkGroups(GLuint num_groups_x, GLuint num_groups_y, GLuint num_groups_z,
                                   const GLuint* variableGroupSize);

    // GL 4.2 — image load/store.
    bool bindImageTexture(GLuint unit, GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum access, GLenum format);

    // GL 4.2 — atomic counter buffer queries (stub returning sensible defaults).
    bool getActiveAtomicCounterBufferiv(GLuint program, GLuint bufferIndex, GLenum pname, GLint* params);

    // GL 4.3 — program resource introspection (ARB_program_interface_query).
    bool getProgramInterfaceiv(GLuint program, GLenum programInterface, GLenum pname, GLint* params);
    bool getProgramResourceiv(GLuint program, GLenum programInterface, GLuint index, GLsizei propCount, const GLenum* props, GLsizei count, GLsizei* length, GLint* params);
    bool getProgramResourceName(GLuint program, GLenum programInterface, GLuint index, GLsizei bufSize, GLsizei* length, GLchar* name);
    GLuint getProgramResourceIndex(GLuint program, GLenum programInterface, const GLchar* name);
    GLint getProgramResourceLocation(GLuint program, GLenum programInterface, const GLchar* name);
    GLint getProgramResourceLocationIndex(GLuint program, GLenum programInterface, const GLchar* name);

    // GL 4.3 — SSBO binding remapping.
    bool uniformBlockBinding(GLuint program, GLuint uniformBlockIndex, GLuint uniformBlockBinding);
    bool shaderStorageBlockBinding(GLuint program, GLuint storageBlockIndex, GLuint storageBlockBinding);

    // GL 4.2 — advanced instanced drawing with base instance.
    bool drawArraysInstancedBaseInstance(GLenum mode, GLint first, GLsizei count, GLsizei instancecount, GLuint baseinstance, GLuint drawID = 0);
    bool drawElementsInstancedBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLuint baseinstance, GLuint drawID = 0);
    bool drawElementsInstancedBaseVertexBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instancecount, GLint basevertex, GLuint baseinstance, GLuint drawID = 0, bool forceDrawPrepReset = false);

    // GL 4.0/4.3 — indirect draw helpers.
    // Reads `size` bytes from the bound GL_DRAW_INDIRECT_BUFFER at byte offset
    // `indirect`, or from the client pointer if no buffer is bound.  Returns
    // false and pushes GL_INVALID_OPERATION on out-of-bounds reads.
    bool readIndirectBuffer(GLenum target, const void* indirect, std::size_t size, void* out);

    // Query the currently-bound vertex array object name (for validation).
    GLuint getBoundVertexArray() const;

    // GL 4.3 — multi-draw indirect.
    bool multiDrawArraysIndirect(GLenum mode, const void* indirect, GLsizei drawcount, GLsizei stride);
    bool multiDrawElementsIndirect(GLenum mode, GLenum type, const void* indirect, GLsizei drawcount, GLsizei stride);

    // GL 4.3 — buffer clear.
    bool clearBufferData(GLenum target, GLenum internalformat, GLenum format, GLenum type, const void* data);
    bool clearBufferSubData(GLenum target, GLenum internalformat, GLintptr offset, GLsizeiptr size, GLenum format, GLenum type, const void* data);

    // GL 4.3 — framebuffer parameters.
    bool framebufferParameteri(GLenum target, GLenum pname, GLint param);
    bool getFramebufferParameteriv(GLenum target, GLenum pname, GLint* params);
    // GL_ARB_sample_locations: the programmable sample locations of the
    // framebuffer bound at target, or of framebuffer (zero names the default
    // framebuffer); GetMultisamplefv's PROGRAMMABLE_SAMPLE_LOCATION_ARB of
    // the draw framebuffer; EvaluateDepthValuesARB.
    bool framebufferSampleLocationsfv(GLenum target, GLuint start, GLsizei count, const GLfloat* v);
    bool namedFramebufferSampleLocationsfv(GLuint framebuffer, GLuint start, GLsizei count, const GLfloat* v);
    bool programmableSampleLocation(GLuint index, GLfloat* val);
    bool evaluateDepthValues();

    // GL 4.3 — invalidation hints.
    bool invalidateFramebuffer(GLenum target, GLsizei numAttachments, const GLenum* attachments);
    bool invalidateSubFramebuffer(GLenum target, GLsizei numAttachments, const GLenum* attachments, GLint x, GLint y, GLsizei width, GLsizei height);
    bool invalidateBufferData(GLuint buffer);
    bool invalidateBufferSubData(GLuint buffer, GLintptr offset, GLsizeiptr length);

    // GL 4.3 — texture operations. `requireIdenticalFormats` applies
    // NV_copy_image's rule on top of the core validation: the source and
    // destination internal formats must match exactly (the core command
    // accepts any two formats of the same texel or block size).
    bool copyImageSubData(GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY, GLint srcZ,
                          GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ,
                          GLsizei srcWidth, GLsizei srcHeight, GLsizei srcDepth,
                          bool requireIdenticalFormats = false);
    bool textureView(GLuint texture, GLenum target, GLuint origtexture, GLenum internalformat,
                     GLuint minlevel, GLuint numlevels, GLuint minlayer, GLuint numlayers);
    bool invalidateTexImage(GLuint texture, GLint level);
    bool invalidateTexSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                               GLsizei width, GLsizei height, GLsizei depth);

    // GL 4.0/4.2 — transform feedback draw.
    bool drawTransformFeedback(GLenum mode, GLuint id);
    bool drawTransformFeedbackStream(GLenum mode, GLuint id, GLuint stream);
    bool drawTransformFeedbackInstanced(GLenum mode, GLuint id, GLsizei instancecount);
    bool drawTransformFeedbackStreamInstanced(GLenum mode, GLuint id, GLuint stream, GLsizei instancecount);

    // GL 4.2/4.3 — internal format query.
    bool getInternalformativ(GLenum target, GLenum internalformat, GLenum pname, GLsizei count, GLint* params);
    bool getInternalformati64v(GLenum target, GLenum internalformat, GLenum pname, GLsizei count, GLint64* params);

    // GL 4.4 — immutable buffer storage.
    bool bufferStorage(GLenum target, GLsizeiptr size, const void* data, GLbitfield flags);
    bool bufferPageCommitment(GLenum target, GLintptr offset, GLsizeiptr size, GLboolean commit);
    // GL 4.4 — multi-bind.
    bool bindBuffersBase(GLenum target, GLuint first, GLsizei count, const GLuint* buffers);
    bool bindBuffersRange(GLenum target, GLuint first, GLsizei count, const GLuint* buffers,
                          const GLintptr* offsets, const GLsizeiptr* sizes);
    bool bindVertexBuffers(GLuint first, GLsizei count, const GLuint* buffers,
                           const GLintptr* offsets, const GLsizei* strides);
    bool bindTextures(GLuint first, GLsizei count, const GLuint* textures);
    bool bindSamplers(GLuint first, GLsizei count, const GLuint* samplers);
    bool bindImageTextures(GLuint first, GLsizei count, const GLuint* textures);
    // GL 4.4 — texture clear.
    bool clearTexImage(GLuint texture, GLint level, GLenum format, GLenum type, const void* data);
    bool clearTexSubImage(GLuint texture, GLint level,
                          GLint xoffset, GLint yoffset, GLint zoffset,
                          GLsizei width, GLsizei height, GLsizei depth,
                          GLenum format, GLenum type, const void* data);

    // GL 4.5 — DSA object creation.
    bool createBuffers(GLsizei n, GLuint* buffers);
    bool createTextures(GLenum target, GLsizei n, GLuint* textures);
    bool createSamplers(GLsizei n, GLuint* samplers);
    bool createFramebuffers(GLsizei n, GLuint* framebuffers);
    bool createRenderbuffers(GLsizei n, GLuint* renderbuffers);
    bool createVertexArrays(GLsizei n, GLuint* arrays);
    bool createTransformFeedbacks(GLsizei n, GLuint* ids);
    bool createProgramPipelines(GLsizei n, GLuint* pipelines);
    bool deleteProgramPipelines(GLsizei n, const GLuint* pipelines);
    bool useProgramStages(GLuint pipeline, GLbitfield stages, GLuint program);
    bool createQueries(GLenum target, GLsizei n, GLuint* ids);

    // GL 4.5 — DSA buffer operations.
    bool namedBufferStorage(GLuint buffer, GLsizeiptr size, const void* data, GLbitfield flags);
    bool namedBufferPageCommitment(GLuint buffer, GLintptr offset, GLsizeiptr size, GLboolean commit);
    bool namedBufferData(GLuint buffer, GLsizeiptr size, const void* data, GLenum usage);
    bool namedBufferSubData(GLuint buffer, GLintptr offset, GLsizeiptr size, const void* data);
    bool copyNamedBufferSubData(GLuint readBuffer, GLuint writeBuffer, GLintptr readOffset, GLintptr writeOffset, GLsizeiptr size);
    bool mapNamedBuffer(GLuint buffer, GLenum access, void** result);
    bool mapNamedBufferRange(GLuint buffer, GLintptr offset, GLsizeiptr length, GLbitfield access, void** result);
    bool unmapNamedBuffer(GLuint buffer, GLboolean* result);
    bool flushMappedNamedBufferRange(GLuint buffer, GLintptr offset, GLsizeiptr length);
    // GL_EXT_direct_state_access: an EXT named command on an unused name CREATES the
    // object and then applies the command (which may still fail). Core DSA rejects an
    // unknown name, so this is EXT-only; clearNamedBuffer*Data keep core semantics.
    bool extEnsureBufferObject(GLuint buffer);
    bool clearNamedBufferData(GLuint buffer, GLenum internalformat, GLenum format, GLenum type, const void* data);
    bool clearNamedBufferSubData(GLuint buffer, GLenum internalformat, GLintptr offset, GLsizeiptr size, GLenum format, GLenum type, const void* data);
    bool getNamedBufferParameteriv(GLuint buffer, GLenum pname, GLint* params);
    bool getNamedBufferParameteri64v(GLuint buffer, GLenum pname, GLint64* params);
    bool getNamedBufferPointerv(GLuint buffer, GLenum pname, void** params);
    bool getNamedBufferSubData(GLuint buffer, GLintptr offset, GLsizeiptr size, void* data);

    // GL 4.5 — DSA texture operations.
    bool textureStorage1D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width);
    bool textureStorage2D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height);
    bool textureStorage3D(GLuint texture, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth);
    bool textureStorage2DMultisample(GLuint texture, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLboolean fixedsamplelocations);
    bool textureStorage3DMultisample(GLuint texture, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth, GLboolean fixedsamplelocations);
    bool textureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLsizei width, GLenum format, GLenum type, const void* pixels);
    bool textureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels);
    bool textureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLenum type, const void* pixels);
    bool textureBuffer(GLuint texture, GLenum internalformat, GLuint buffer);
    bool textureBufferRange(GLuint texture, GLenum internalformat, GLuint buffer, GLintptr offset, GLsizeiptr size);
    bool compressedTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLsizei width, GLenum format, GLsizei imageSize, const void* data);
    bool compressedTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void* data);
    bool compressedTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width, GLsizei height, GLsizei depth, GLenum format, GLsizei imageSize, const void* data);
    bool copyTextureSubImage1D(GLuint texture, GLint level, GLint xoffset, GLint x, GLint y, GLsizei width);
    bool copyTextureSubImage2D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint x, GLint y, GLsizei width, GLsizei height);
    bool copyTextureSubImage3D(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height);
    // Bank-Group-F shared helper: blit from current READ_FRAMEBUFFER's
    // attachment named by `srcReadBuffer` into the destination texture.
    // For 3D destinations, `zoffset` selects the destination layer.
    bool blitReadFBOToTextureSubImage(GLuint dstTextureName, GLint level,
                                      GLint xoffset, GLint yoffset, GLint zoffset,
                                      GLint x, GLint y, GLsizei width, GLsizei height,
                                      GLenum srcReadBuffer);
    // Shared GL 4.6 §8.6 validation for the three copyTextureSubImage
    // variants (effective-target check, level ≥ 0, offset/size ≥ 0,
    // bounds). `dim` ∈ {1, 2, 3} selects the per-variant constraints.
    bool validateCopyTextureSubImage(
        GLuint texture, int dim, GLint level,
        GLint xoffset, GLint yoffset, GLint zoffset,
        GLsizei width, GLsizei height,
        GLTextureObject* boundFallback = nullptr);
    bool textureParameterf(GLuint texture, GLenum pname, GLfloat param);
    bool textureParameterfv(GLuint texture, GLenum pname, const GLfloat* param);
    bool textureParameteri(GLuint texture, GLenum pname, GLint param);
    bool textureParameteriv(GLuint texture, GLenum pname, const GLint* param);
    bool textureParameterIiv(GLuint texture, GLenum pname, const GLint* params);
    bool textureParameterIuiv(GLuint texture, GLenum pname, const GLuint* params);
    bool getTextureParameterfv(GLuint texture, GLenum pname, GLfloat* params);
    bool getTextureParameteriv(GLuint texture, GLenum pname, GLint* params);
    bool getTextureParameterIiv(GLuint texture, GLenum pname, GLint* params);
    bool getTextureParameterIuiv(GLuint texture, GLenum pname, GLuint* params);
    bool getTextureLevelParameterfv(GLuint texture, GLint level, GLenum pname, GLfloat* params);
    bool getTextureLevelParameteriv(GLuint texture, GLint level, GLenum pname, GLint* params,
                                    GLenum requestTarget = 0);
    bool getTextureImage(GLuint texture, GLint level, GLenum format,
                         GLenum type, GLsizei bufSize, void* pixels,
                         GLenum requestTarget = 0);
    bool getTextureSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                            GLsizei width, GLsizei height, GLsizei depth,
                            GLenum format, GLenum type, GLsizei bufSize, void* pixels);
    // getTextureImage and getTextureSubImage pack in bottom-to-top order
    // through these, then reverse the rows while PACK_INVERT_MESA is TRUE.
    bool getTextureImageRows(GLuint texture, GLint level, GLenum format,
                             GLenum type, GLsizei bufSize, void* pixels,
                             GLenum requestTarget);
    bool getTextureSubImageRows(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                GLsizei width, GLsizei height, GLsizei depth,
                                GLenum format, GLenum type, GLsizei bufSize, void* pixels);
    // cubeFace: the face a cube-map face target names (GetCompressedTexImage),
    // -1 for every face of a cube map (GetCompressedTextureImage), or -2 for
    // GetCompressedTexImage's TEXTURE_CUBE_MAP target, which names no face.
    bool getCompressedTextureImage(GLuint texture, GLint level, GLsizei bufSize, void* pixels,
                                   GLint cubeFace = -1);
    bool getCompressedTextureSubImage(GLuint texture, GLint level, GLint xoffset, GLint yoffset, GLint zoffset,
                                      GLsizei width, GLsizei height, GLsizei depth,
                                      GLsizei bufSize, void* pixels);
    bool generateTextureMipmap(GLuint texture);
    bool bindTextureUnit(GLuint unit, GLuint texture);

    // GL 4.5 — DSA framebuffer operations.
    bool namedFramebufferRenderbuffer(GLuint framebuffer, GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer);
    bool namedFramebufferTexture(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level);
    bool namedFramebufferTexture1DEXT(GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
    bool namedFramebufferTexture2DEXT(GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
    bool namedFramebufferTexture3DEXT(GLuint framebuffer, GLenum attachment, GLenum textarget, GLuint texture, GLint level, GLint zoffset);
    bool namedFramebufferTextureFaceEXT(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLenum face);
    bool namedFramebufferTextureLayer(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLint layer);
    bool namedFramebufferTextureMultiviewOVR(GLuint framebuffer, GLenum attachment, GLuint texture, GLint level, GLint baseViewIndex, GLsizei numViews);
    bool namedFramebufferDrawBuffer(GLuint framebuffer, GLenum buf);
    bool namedFramebufferDrawBuffers(GLuint framebuffer, GLsizei n, const GLenum* bufs);
    bool namedFramebufferReadBuffer(GLuint framebuffer, GLenum src);
    bool namedFramebufferParameteri(GLuint framebuffer, GLenum pname, GLint param);
    bool getNamedFramebufferParameteriv(GLuint framebuffer, GLenum pname, GLint* param);
    bool getNamedFramebufferAttachmentParameteriv(GLuint framebuffer, GLenum attachment, GLenum pname, GLint* params);
    GLenum checkNamedFramebufferStatus(GLuint framebuffer, GLenum target);
    bool blitNamedFramebuffer(GLuint readFramebuffer, GLuint drawFramebuffer,
                              GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1,
                              GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1,
                              GLbitfield mask, GLenum filter);
    bool clearNamedFramebufferfv(GLuint framebuffer, GLenum buffer, GLint drawbuffer, const GLfloat* value);
    bool clearNamedFramebufferiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer, const GLint* value);
    bool clearNamedFramebufferuiv(GLuint framebuffer, GLenum buffer, GLint drawbuffer, const GLuint* value);
    bool clearNamedFramebufferfi(GLuint framebuffer, GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil);
    bool invalidateNamedFramebufferData(GLuint framebuffer, GLsizei numAttachments, const GLenum* attachments);
    bool invalidateNamedFramebufferSubData(GLuint framebuffer, GLsizei numAttachments, const GLenum* attachments,
                                            GLint x, GLint y, GLsizei width, GLsizei height);
    // GL 4.5 — DSA renderbuffer operations.
    bool namedRenderbufferStorage(GLuint renderbuffer, GLenum internalformat, GLsizei width, GLsizei height);
    bool namedRenderbufferStorageMultisample(GLuint renderbuffer, GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height);
    bool getNamedRenderbufferParameteriv(GLuint renderbuffer, GLenum pname, GLint* params);
    // GL 4.5 — DSA vertex array operations.
    bool vertexArrayAttribFormat(GLuint vaobj, GLuint attribindex, GLint size, GLenum type, GLboolean normalized, GLuint relativeoffset);
    bool vertexArrayAttribIFormat(GLuint vaobj, GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset);
    bool vertexArrayAttribLFormat(GLuint vaobj, GLuint attribindex, GLint size, GLenum type, GLuint relativeoffset);
    bool vertexArrayAttribBinding(GLuint vaobj, GLuint attribindex, GLuint bindingindex);
    bool vertexArrayBindingDivisor(GLuint vaobj, GLuint bindingindex, GLuint divisor);
    bool vertexArrayVertexAttribDivisorEXT(GLuint vaobj, GLuint index, GLuint divisor);
    bool vertexArrayVertexBuffer(GLuint vaobj, GLuint bindingindex, GLuint buffer, GLintptr offset, GLsizei stride);
    bool vertexArrayVertexBuffers(GLuint vaobj, GLuint first, GLsizei count, const GLuint* buffers, const GLintptr* offsets, const GLsizei* strides);
    bool vertexArrayElementBuffer(GLuint vaobj, GLuint buffer);
    bool enableVertexArrayAttrib(GLuint vaobj, GLuint index);
    bool disableVertexArrayAttrib(GLuint vaobj, GLuint index);
    bool getVertexArrayiv(GLuint vaobj, GLenum pname, GLint* param);
    bool getVertexArrayIndexediv(GLuint vaobj, GLuint index, GLenum pname, GLint* param);
    bool getVertexArrayIndexed64iv(GLuint vaobj, GLuint index, GLenum pname, GLint64* param);
    // GL 4.5 — DSA transform feedback operations.
    bool transformFeedbackBufferBase(GLuint xfb, GLuint index, GLuint buffer);
    bool transformFeedbackBufferRange(GLuint xfb, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size);
    bool getTransformFeedbackiv(GLuint xfb, GLenum pname, GLint* param);
    bool getTransformFeedbacki_v(GLuint xfb, GLenum pname, GLuint index, GLint* param);
    bool getTransformFeedbacki64_v(GLuint xfb, GLenum pname, GLuint index, GLint64* param);

    // GL 4.5 — ClipControl, robustness, barriers, query buffer objects.
    bool clipControl(GLenum origin, GLenum depth);
    GLenum getGraphicsResetStatus();
    bool readnPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, GLsizei bufSize, void* data);
    bool getnUniformfv(GLuint program, GLint location, GLsizei bufSize, GLfloat* params);
    bool getnUniformiv(GLuint program, GLint location, GLsizei bufSize, GLint* params);
    bool getnUniformuiv(GLuint program, GLint location, GLsizei bufSize, GLuint* params);
    bool getnUniformdv(GLuint program, GLint location, GLsizei bufSize, GLdouble* params);
    bool getnTexImage(GLenum target, GLint level, GLenum format, GLenum type, GLsizei bufSize, void* pixels);
    bool getnCompressedTexImage(GLenum target, GLint lod, GLsizei bufSize, void* pixels);
    bool memoryBarrierByRegion(GLbitfield barriers);
    bool textureBarrier();
    bool getQueryBufferObjectiv(GLuint id, GLuint buffer, GLenum pname, GLintptr offset);
    bool getQueryBufferObjectuiv(GLuint id, GLuint buffer, GLenum pname, GLintptr offset);
    bool getQueryBufferObjecti64v(GLuint id, GLuint buffer, GLenum pname, GLintptr offset);
    bool getQueryBufferObjectui64v(GLuint id, GLuint buffer, GLenum pname, GLintptr offset);
    // Shared validator for the four glGetQueryBufferObject* entry points —
    // enforces GL 4.5 §4.2 query-buffer-read error ordering (id-valid,
    // not-active, pname in accepted set, offset in-range and aligned).
    bool validateQueryBufferObjectGet(
        GLuint id, GLuint buffer, GLenum pname, GLintptr offset,
        std::size_t resultBytes);
    // Shared writer for the four flavors — resolves the query and buffer
    // after validation, extracts the pname-specific GLuint64 result, and
    // stores it at `offset` as T (GLint/GLuint/GLint64/GLuint64). Defined
    // in GLContext.mm (only instantiated from the four entry points
    // below, which are themselves defined in that TU).
    template <typename T>
    bool writeQueryBufferObject(GLuint id, GLuint buffer, GLenum pname, GLintptr offset);

    // GL 3.0 / GL 4.5 ARB_conditional_render_inverted — begin/end a
    // conditional draw block keyed on an occlusion query result. mode is
    // one of GL_QUERY_{WAIT,NO_WAIT,BY_REGION_WAIT,BY_REGION_NO_WAIT}
    // and the _INVERTED variants. While active, the draw path
    // consults the bound query and skips draws whose predicate matches.
    bool beginConditionalRender(GLuint id, GLenum mode);
    void endConditionalRender();

    // GL 4.6 — Indirect count draws, SPIR-V specialization, polygon offset clamp.
    bool multiDrawArraysIndirectCount(GLenum mode, const void* indirect, GLintptr drawcount, GLsizei maxdrawcount, GLsizei stride);
    bool multiDrawElementsIndirectCount(GLenum mode, GLenum type, const void* indirect, GLintptr drawcount, GLsizei maxdrawcount, GLsizei stride);

    // GL_ARB_bindless_texture (GLContextBindlessTexture.inc.mm): texture and
    // image handles, their residency, and the uniform and vertex-attribute
    // entry points that take a handle. Each returns at once, with no error and
    // no state, while extensions::bindlessTextureRequested() is false. The
    // getters return the handle, or zero when an error was generated.
    GLuint64 getTextureHandle(GLuint texture, GLuint sampler, bool withSampler);
    bool makeTextureHandleResident(GLuint64 handle, bool resident);
    GLboolean isTextureHandleResident(GLuint64 handle);
    GLuint64 getImageHandle(GLuint texture, GLint level, GLboolean layered, GLint layer, GLenum format);
    bool makeImageHandleResident(GLuint64 handle, GLenum access);
    bool makeImageHandleNonResident(GLuint64 handle);
    GLboolean isImageHandleResident(GLuint64 handle);
    bool uniformHandle(GLuint program, bool programGiven, GLint location, GLsizei count, const GLuint64* values);
    bool vertexAttribL1ui64(GLuint index, const GLuint64* value);
    bool getVertexAttribLui64v(GLuint index, GLenum pname, GLuint64* params);
    // Whether a handle refers to the texture, the sampler object, or a
    // texture whose buffer is this buffer object: the state changes the
    // extension refuses while one does.
    bool bindlessHandleReferencesTexture(GLuint texture) const;
    bool bindlessHandleReferencesSampler(GLuint sampler) const;
    bool bindlessHandleReferencesBufferTexture(GLuint buffer) const;
    // Section 8.17 completeness of a texture with the sampler state a handle
    // copies (the handle getters' INVALID_OPERATION).
    bool bindlessTextureComplete(GLuint texture, const GLTextureParameters& state);

    // GL_EXT_mesh_shader drawing commands (EXT_mesh_shader section X.6). Each
    // checks the errors the extension lists, then the draw-time state every
    // draw checks, reads indirect records and the draw count on the CPU, and
    // draws the current program once per record that has work groups
    // (encodeMeshTasksDraw). False when an error was generated.
    struct MeshTasksDrawCall;
    bool drawMeshTasks(GLuint numGroupsX, GLuint numGroupsY, GLuint numGroupsZ);
    bool drawMeshTasksIndirect(GLintptr indirect);
    bool multiDrawMeshTasksIndirect(GLintptr indirect, GLsizei drawcount, GLsizei stride,
                                    const char* command = "glMultiDrawMeshTasksIndirectEXT");
    bool multiDrawMeshTasksIndirectCount(GLintptr indirect, GLintptr drawcount, GLsizei maxdrawcount, GLsizei stride);
    // The current program when it is linked as a mesh pipeline program
    // (GLProgramObject::isMeshPipelineProgram()); nullptr otherwise and
    // whenever the task and mesh stages are unavailable.
    GLProgramObject* currentMeshPipelineProgram();
    // The program whose mesh stage a mesh-tasks draw runs (EXT_mesh_shader
    // X.6; GL 4.6 sections 7.3 and 7.4): the program made current by
    // UseProgram or, when there is none, the program the bound program
    // pipeline holds for the mesh stage, while it holds a linked mesh stage;
    // nullptr otherwise and whenever the stages are unavailable. `pipeline` is
    // set to the bound pipeline in the second case, to nullptr otherwise.
    GLProgramObject* activeMeshStageProgram(GLProgramPipelineObject*& pipeline);
    // After a command's own errors: the draw framebuffer, the sampler types,
    // conditional rendering and the query scope, then one encodeMeshTasksDraw
    // for each record that has work groups.
    bool drawMeshTasksRecords(GLProgramObject& program, const MeshTasksDrawCall* records, std::size_t count);
    // True, with one stderr line, when a classic drawing command finds a mesh
    // pipeline program current, or a bound program pipeline that holds task or
    // mesh programs and no vertex program: neither has a vertex stage, and the
    // command draws nothing (GL 4.6 section 7.3: results undefined, no error).
    bool classicDrawRefusedForMeshPipeline(const char* command);
    // GL_INTEL_conservative_rasterization, section 14.6.4: true when
    // CONSERVATIVE_RASTERIZATION_INTEL is enabled and a drawing command of
    // `mode` must generate INVALID_OPERATION: a mode that is not a triangle
    // mode, or a polygon mode other than FILL for either face.
    bool conservativeRasterizationRefusesDraw(GLenum mode) const;
    // Common validation for the two IndirectCount entries — checks
    // drawcount alignment, PARAMETER_BUFFER binding, and buffer-size
    // bounds. Returns false (with pushError) on any violation.
    bool validateIndirectCount(GLintptr drawcount, GLsizei maxdrawcount);
    bool resolveIndirectDrawCount(
        GLintptr drawcount, GLsizei maxdrawcount, GLsizei& actualDrawcount);
    bool specializeShader(GLuint shader, const GLchar* pEntryPoint, GLuint numSpecializationConstants, const GLuint* pConstantIndex, const GLuint* pConstantValue);
    bool polygonOffsetClamp(GLfloat factor, GLfloat units, GLfloat clamp);

    // Push a GL error onto the context-level error queue (drained by
    // glGetError) and simultaneously mirror the record into the runtime
    // error ring buffer so external diagnostics tooling can see every
    // raised error — not just the ones that route through the runtime's
    // recordValidationError helper. functionName and message are
    // optional; when functionName is empty the ring-buffer record is
    // tagged as `<internal@<file>:<line>>` using std::source_location
    // captured at the call site, so external diagnostics tooling can
    // name the call site even when the deep GLContext.mm code path
    // doesn't supply its own function name (Phase 8X Group 4d follow-up
    // §3a — BAR identified the steady-state untagged GL_INVALID_ENUM
    // entries and asked for a file:line breadcrumb so they can be
    // diagnosed from the BAR side without source greps). Landing C 3g
    // wired the original cross-feed.
    void pushError(GLenum error,
                   std::string_view functionName = std::string_view{},
                   std::string_view message = std::string_view{},
                   std::source_location loc = std::source_location::current());
    GLenum popError();
    GLenum popErrorForGetError();
    // The GL_CONTEXT_FLAGS mask the context was created with.
    GLbitfield contextFlags() const;
    // True in a forward-compatible context for the state GL 4.6 appendix
    // E.2.1 lists as deprecated: a full context still answers for it, a
    // forward-compatible one treats its name as unrecognized.
    bool isRemovedByForwardCompatibility(GLenum pname) const;

    const GLubyte* getString(GLenum name);
    const std::string& rendererString() const;
    void setClaimedVersionString(std::string value);
    bool claimedVersionStringSeeded() const;
    GLCapabilities& capabilities();
    const GLCapabilities& capabilities() const;
    GLObjectStore& objects();
    const GLObjectStore& objects() const;
    GLStateTracker& state();
    const GLStateTracker& state() const;
    void noteQueryBegan(GLenum target);
    void noteQueryEnded(GLenum target);
    // Occlusion queries: hand the GPU visibility slots a scope armed to the
    // query object at EndQuery, resolve them (draining the GPU) the first
    // time a result is read, and release them when the object is deleted
    // or re-begun unread.
    void noteOcclusionQueryEnded(GLQueryObject& query);
    void resolveOcclusionQueryIfPending(GLQueryObject& query);
    void discardOcclusionQuery(GLQueryObject& query);
    // GL_EXT_mesh_shader: counts mesh-tasks draws make on the GPU
    // (EXT_mesh_shader X.7, 13.Y). BeginQuery and EndQuery record where a
    // scope starts and ends among the counting draws; the first read of the
    // result waits for the GPU and adds the scope's counts (called from
    // resolveOcclusionQueryIfPending, which every read calls).
    // meshDrawCountsWanted: a query counted on the GPU is active.
    // prepareMeshDrawCounting: before a draw that counts, the snapshot a
    // scope that began or ended since the last one waits for; false when the
    // totals cannot be kept (the draw is then drawn without counting).
    void noteMeshDrawCountsBegan(GLQueryObject& query);
    void noteMeshDrawCountsEnded(GLQueryObject& query);
    void resolveMeshDrawCountsIfPending(GLQueryObject& query);
    bool meshDrawCountsWanted() const;
    bool prepareMeshDrawCounting();
    // Timer queries (GL 4.6 section 4.3). BeginQuery / EndQuery with
    // TIME_ELAPSED and QueryCounter submit the commands recorded so far and
    // take a mark on the GL clock; the result is computed once the work a
    // mark waits for has completed. resolveTimerQuery returns whether the
    // result is known, and with `wait` makes it known first.
    void markTimerQueryBegin(GLQueryObject& query);
    void markTimerQueryEnd(GLQueryObject& query);
    void markTimestampQuery(GLQueryObject& query);
    bool resolveTimerQuery(GLQueryObject& query, bool wait);
    void takeTimerMark(std::uint64_t& callNs, std::shared_ptr<void>& work);
    // The GL clock in nanoseconds: host time (mach_absolute_time), the clock
    // of the GPU start and end times Metal reports for command buffers.
    std::uint64_t glClockNanoseconds() const;

    // Decision H4 extension facade: ExtensionContext exposes these instead
    // of letting modules reach through GLContext internals directly.
    void* extensionMetalDevice() const;
    void* extensionMetalCommandQueue() const;
    void* extensionMetalCommandSubmission() const;
    GLTextureObject* extensionCurrentTexture(GLenum target);
    bool extensionReplaceMetalTexture(GLTextureObject& texture, GLuint textureName = 0);

    // Per-context fixed-function matrix mirror. Compat-profile entry
    // points (glMatrixMode / glLoadIdentity / glLoadMatrix* / glMult* /
    // glPushMatrix / glPopMatrix / glTranslate* / glRotate* / glScale*
    // / glOrtho / glFrustum) route through this mirror, and the draw
    // path reads from it to push synthesized `appgl_*` matrix uniforms
    // (created by the compat-shader rewriter) into the per-program
    // uniform value buffer at draw time.
    MatrixStateMirror& matrixState();
    const MatrixStateMirror& matrixState() const;
    void applyMatrixCommandCompat(CompatMatrixCommand command,
                                  GLenum matrixMode,
                                  const GLfloat* floatValues,
                                  const GLdouble* doubleValues,
                                  const char* functionName);
    void pushMatrixCompat();
    void popMatrixCompat();

    // Compat-profile immediate-mode geometry capture.
    //
    // Phase 8X Group 4d follow-up¹⁷ — Chobby's Chili UI draws every
    // panel, border and button through OpenGL 1.x immediate mode
    // (`glBegin` / `glVertex*` / `glColor*` / `glTexCoord*` /
    // `glMultiTexCoord*` / `glEnd`), which the core profile stubs as
    // error pushes. The hand-written compat entry points in
    // `AppGLImmediateMode.cpp` route into these five methods. They
    // implement a small capture state machine: `beginImmediate` starts
    // a batch in `GL_TRIANGLES` / `GL_TRIANGLE_STRIP` / `GL_TRIANGLE_FAN`
    // / `GL_QUADS` / `GL_LINES` / `GL_LINE_STRIP` / `GL_LINE_LOOP`;
    // `immediateColor` and `immediateTexCoord` update per-vertex
    // registers without emitting anything; `immediateVertex` pushes one
    // `{pos,color,texcoord}` tuple onto the capture buffer; `endImmediate`
    // expands `GL_QUADS` to triangles CPU-side (core Metal has no quads),
    // uploads the vertex data into the frame-graph's triple-buffered
    // ring, resolves the active texture (if any) on unit 0 for the
    // textured-or-untextured pipeline choice, and dispatches
    // `encodeImmediateModeDraw`. The mode and the captured state are all
    // read from the matrix mirror (MVP = proj · modelview) so no
    // synthesized uniforms are needed.
    void beginImmediate(GLenum mode);
    void immediateVertex(float x, float y, float z, float w);
    void immediateColor(float r, float g, float b, float a);
    // GL 1.0 glEdgeFlag: sets the current boundary-edge bit that the
    // NEXT glVertex* latches. Polygon-mode GL_LINE decomposition reads
    // the latched per-vertex bit to decide which edges become lines.
    void immediateEdgeFlag(bool flag);
    // GL 4.6 compatibility section 10.2.2: FogCoord sets the current fog
    // coordinate the NEXT glVertex* takes, and the fog coordinate every
    // vertex of a fixed-function array draw takes.
    void immediateFogCoord(float coord);
    // GL_NV_primitive_restart's PrimitiveRestartNV: between Begin and End,
    // End followed by Begin with the same mode; INVALID_OPERATION outside
    // them. Placed in a display list under construction.
    void primitiveRestartCompat();
    // The restart index of section 10.3.6, set by PrimitiveRestartIndex
    // and PrimitiveRestartIndexNV (`name`): INVALID_OPERATION between the
    // execution of Begin and End; never placed in a display list.
    void primitiveRestartIndexCompat(GLuint index, const char* name);
    // GL 4.6 compatibility section 10.7.4: ArrayElement(i) transfers
    // element i of every enabled fixed-function array through the
    // immediate commands, the vertex last.
    void arrayElementCompat(GLint i);
    // GL 1.1 glEdgeFlagPointer. Kept off the shared
    // `setLegacyClientArrayPointer` path because glEdgeFlagPointer has no
    // size/type arguments to validate.
    bool setLegacyEdgeFlagPointer(GLsizei stride, const void* pointer);
    void immediateTexCoord(unsigned int unit, float s, float t, float r, float q);
    void endImmediate();
    void rectCompat(GLfloat x1, GLfloat y1, GLfloat x2, GLfloat y2);
    void newListCompat(GLuint list, GLenum mode);
    void endListCompat();
    void callListCompat(GLuint list);
    void callListsCompat(GLsizei n, GLenum type, const void* lists);
    void deleteListsCompat(GLuint list, GLsizei range);
    GLuint genListsCompat(GLsizei range);
    GLboolean isListCompat(GLuint list) const;
    void listBaseCompat(GLuint base);
    bool recordDisplayListClear(GLbitfield mask);
    bool recordDisplayListClearBufferfv(GLenum buffer, GLint drawbuffer, const GLfloat* value);
    bool recordDisplayListClearBufferiv(GLenum buffer, GLint drawbuffer, const GLint* value);
    bool recordDisplayListClearBufferuiv(GLenum buffer, GLint drawbuffer, const GLuint* value);
    bool recordDisplayListClearBufferfi(GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil);
    // `vertexData`: the recording command is one GL 4.6 compatibility
    // section 10.7.5 allows between Begin and End, so the callback runs
    // when the list is called there; every other callback is refused there.
    bool recordDisplayListCallback(std::function<void(GLContext&)> callback,
                                   bool vertexData = false);
    bool displayListCompiling() const;
    // baseVertex: added to each element index read (an element draw of the
    // BaseVertex commands); the primitive restart index is compared first.
    bool recordDisplayListClientArrayDraw(GLenum mode, GLint first, GLsizei count, const void* indices, GLenum indexType, const char* debugLabel, GLint baseVertex = 0);
    bool recordDisplayListUseProgramStages(GLuint pipeline, GLbitfield stages, GLuint program);
    bool recordDisplayListUniformBlockBinding(GLuint program, GLuint uniformBlockIndex, GLuint uniformBlockBinding);
    bool rejectDisplayListCompileIndirectDraw(const char* debugLabel);
    bool rejectDisplayListCompileInstancedDraw(const char* debugLabel);
    bool setLegacyClientArrayPointer(GLenum array, GLint size, GLenum type, GLsizei stride, const void* pointer);
    // GL_EXT_vertex_array: the count an array's pointer command of the
    // extension gave (VERTEX_ARRAY_COUNT_EXT and its five siblings), held
    // with the array's other state; the core pointer commands leave it.
    bool setLegacyClientArrayStaticCount(GLenum array, GLsizei count);
    bool setLegacyClientArrayEnabled(GLenum array, bool enabled);
    bool isLegacyClientArrayEnabled(GLenum array) const;
    bool setLegacyTextureCoordArrayEnabledIndexed(GLuint index, bool enabled);
    bool isLegacyTextureCoordArrayEnabledIndexed(GLuint index) const;
    bool getLegacyTextureCoordArrayPointerIndexed(GLuint index, void** params) const;
    bool encodeLegacyClientArrayDraw(GLenum mode, GLint first, GLsizei count, const void* indices, GLenum indexType, bool indicesAlreadyResolved, const char* debugLabel);
    void setRasterPosition(float x, float y, float z, float w);
    void setWindowRasterPosition(GLfloat x, GLfloat y, GLfloat z = 0.0f);
    void setSecondaryColorCompat(GLfloat r, GLfloat g, GLfloat b);
    void setLogicOp(GLenum opcode);
    // The texture units (bit i for unit i, the first eight) whose
    // COORD_REPLACE is TRUE.
    std::uint8_t pointSpriteCoordReplaceMask() const;
    void setLineStipple(GLint factor, GLushort pattern);
    // Polygon stipple (GL 4.6 compatibility section 14.6.2): the pattern
    // as 32 rows of 32 bits, row 0 first, bit x of a row for column x.
    void polygonStippleCompat(const GLubyte* pattern);
    void setPolygonStippleRowsCompat(const std::array<std::uint32_t, 32>& rows);
    void getPolygonStippleCompat(GLubyte* pattern, GLsizei bufSize, bool robust);
    const std::array<std::uint32_t, 32>& polygonStipplePattern() const;
    void setFogFloat(GLenum pname, GLfloat value);
    void setFogFloatVector(GLenum pname, const GLfloat* params);
    void setLightFloatCompat(GLenum light, GLenum pname, const GLfloat* params);
    void setPointParameterFloatCompat(GLenum pname, const GLfloat* params);
    void setLightModelFloatCompat(GLenum pname, const GLfloat* params);
    void setNormalCompat(GLfloat x, GLfloat y, GLfloat z);
    void setClipPlaneCompat(GLenum plane, const GLdouble* equation);
    void setTexEnvFloatCompat(GLenum target, GLenum pname, const GLfloat* params);
    bool getTexEnvFloatCompat(GLenum target, GLenum pname, GLfloat* params);
    bool getTexEnvIntegerCompat(GLenum target, GLenum pname, GLint* params);
    // ATI_envmap_bumpmap: TexBumpParameter{i,f}vATI (the active unit's
    // BUMP_ROT_MATRIX_ATI, four values) and GetTexBumpParameter{i,f}vATI,
    // which writes the values of `pname` to `params` and returns their
    // number, 0 after an error.
    void setTexBumpParameterCompat(GLenum pname, const GLfloat* params);
    std::size_t getTexBumpParameterCompat(GLenum pname, GLfloat* params);
    void setTexGenFloatCompat(GLenum coord, GLenum pname, const GLfloat* params);
    bool getTexGenFloatCompat(GLenum coord, GLenum pname, GLfloat* params);
    bool getTexGenIntegerCompat(GLenum coord, GLenum pname, GLint* params);
    bool getTexGenDoubleCompat(GLenum coord, GLenum pname, GLdouble* params);
    void setAccumClearCompat(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
    bool accumCompat(GLenum op, GLfloat value);
    bool bitmapCompat(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove, GLfloat ymove, const GLubyte* bitmap);
    bool bitmapMaskCompat(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove, GLfloat ymove, const std::uint8_t* mask);
    bool drawPixelsCompat(GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels);
    // One pixel rectangle drawn on the GPU into the current draw framebuffer
    // (glDrawPixels, glBitmap, glCopyPixels): `kind` is a
    // PixelRectangleDrawInfo::Kind, `groups` width x height groups of that
    // kind, row 0 the bottom row; group (0, 0) at (originX, originY) in
    // window coordinates, each group zoomX x zoomY pixels.
    bool drawPixelRectangleOnGpu(std::uint32_t kind, const float* groups,
                                 GLsizei width, GLsizei height,
                                 GLfloat originX, GLfloat originY,
                                 GLfloat zoomX, GLfloat zoomY);
    void setPixelZoomCompat(GLfloat xfactor, GLfloat yfactor);
    bool pixelTransferCompat(GLenum pname, GLfloat param);
    bool pixelMapCompat(GLenum map, GLsizei mapsize, const GLfloat* values);
    // GL 4.6 compatibility section 8.4.3: PixelMap{ui us f}v with the
    // entries in `type` (FLOAT, UNSIGNED_INT or UNSIGNED_SHORT), and
    // GetPixelMap{ui us f}v / GetnPixelMap{ui us f}v.
    bool pixelMapTypedCompat(GLenum map, GLsizei mapsize, GLenum type,
                             const void* values);
    void getPixelMapCompat(GLenum map, GLenum type, GLsizei bufSize,
                           bool robust, void* values);
    // PIXEL_MAP_x_SIZE: true with the size written when pname names one of
    // the ten maps' sizes.
    bool pixelMapSizeCompat(GLenum pname, GLint* data) const;
    void pushAttribCompat(GLbitfield mask);
    void popAttribCompat();
    // The client attribute stack (glPushClientAttrib / glPopClientAttrib):
    // the client vertex array state and the pixel-store state.
    void pushClientAttribCompat(GLbitfield mask);
    void popClientAttribCompat();
    void setColorMaterialCompat(GLenum face, GLenum mode);
    void setMaterialFloatCompat(GLenum face, GLenum pname, const GLfloat* params);
    void getMaterialFloatCompat(GLenum face, GLenum pname, GLfloat* params) const;
    void getMaterialIntegerCompat(GLenum face, GLenum pname, GLint* params) const;
    void selectBufferCompat(GLsizei size, GLuint* buffer);
    GLint renderModeCompat(GLenum mode);
    void initNamesCompat();
    void pushNameCompat(GLuint name);
    void popNameCompat();
    void loadNameCompat(GLuint name);
    // Feedback mode (GL 4.6 compatibility section 21.3): FeedbackBuffer and
    // PassThrough. A drawing command made in feedback mode updates no
    // framebuffer; it returns its primitives in the feedback array
    // (GLContextFeedback.inc.mm).
    void feedbackBufferCompat(GLsizei size, GLenum type, GLfloat* buffer);
    void passThroughCompat(GLfloat token);
    bool copyPixelsCompat(GLint x, GLint y, GLsizei width, GLsizei height, GLenum type);

    // Benchmark instrumentation — pipeline cache metrics.
    //
    // Phase 8X Group 4d follow-up⁴ — `buildAttempts` and `buildFailures`
    // are surfaced alongside `hits`/`misses` so BAR-side tooling can
    // disambiguate {hits:0,misses:0} between "translated path never
    // reached encodeTranslatedDraw's build branch" (attempts==0) and
    // "build branch ran every time and Metal rejected the result every
    // time" (attempts>0, failures==attempts). Invariant after every draw:
    // buildAttempts == misses + buildFailures.
    struct PipelineCacheMetrics {
        std::uint64_t hits = 0;
        std::uint64_t misses = 0;
        std::uint64_t buildAttempts = 0;
        std::uint64_t buildFailures = 0;
        double cumulativeBuildMillis = 0.0;
    };
    PipelineCacheMetrics pipelineCacheMetrics() const;
    void resetPipelineCacheMetrics();
    std::uint64_t metalAllocatedBytes() const;

    struct MetalResourceInventory {
        struct TextureShadowHotspot {
            GLuint name = 0;
            GLenum target = 0;
            GLuint viewSourceTexture = 0;
            std::uint64_t shadowBytes = 0;
            std::uint64_t rgba8Bytes = 0;
            std::uint64_t nativeBytes = 0;
            std::uint64_t metalBytes = 0;
            std::uint64_t swizzledViewBytes = 0;
            std::uint64_t samplingProxyBytes = 0;
            std::uint64_t imageLevels = 0;
            std::uint64_t shadowImages = 0;
            std::uint64_t definedImages = 0;
            std::uint64_t cubeFaceImages = 0;
            std::uint64_t largestImageBytes = 0;
            GLint minLevel = 0;
            GLint maxLevel = 0;
            GLint largestLevel = 0;
            GLenum internalFormat = 0;
            GLenum sourceFormat = 0;
            GLenum sourceType = 0;
            GLsizei width = 0;
            GLsizei height = 0;
            GLsizei depth = 0;
            GLsizei layers = 0;
            GLsizei samples = 0;
            std::uint64_t producerPendingBits = 0;
            std::uint8_t instantiated = 0;
            std::uint8_t hasMetalTexture = 0;
            std::uint8_t hasSwizzledView = 0;
            std::uint8_t hasSamplingProxy = 0;
            std::uint8_t wasViewportRenderedTo = 0;
            std::uint8_t wasFramebufferRenderedTo = 0;
            std::uint8_t colorShadowAuthoritative = 0;
            std::uint8_t depthStencilShadowAuthoritative = 0;
            std::uint8_t sparseTexture = 0;
        };

        struct MallocZoneSummary {
            std::string name;
            std::uint64_t bytesInUse = 0;
            std::uint64_t blocksInUse = 0;
            std::uint64_t maxBytesInUse = 0;
            std::uint64_t allocatedBytes = 0;
            std::uint64_t isDefaultZone = 0;
        };

        struct RenderPsoProgramHotspot {
            GLuint program = 0;
            std::uint64_t renderPsoLive = 0;
            std::uint64_t renderPsoHighWater = 0;
            std::uint64_t renderPsoHits = 0;
            std::uint64_t renderPsoMisses = 0;
            std::uint64_t renderPsoEvictions = 0;
            std::uint64_t renderPsoGlobalEvictions = 0;
            std::uint64_t renderPsoLastUseMin = 0;
            std::uint64_t renderPsoLastUseMax = 0;
            std::uint64_t renderPsoScalarMirrorPresent = 0;
            std::uint64_t gsPassThroughPsoLive = 0;
            std::uint64_t gsPassThroughPsoHighWater = 0;
            std::uint64_t gsPassThroughPsoHits = 0;
            std::uint64_t gsPassThroughPsoMisses = 0;
            std::uint64_t gsPassThroughPsoEvictions = 0;
            std::uint64_t gsPassThroughPsoGlobalEvictions = 0;
            std::uint64_t gsPassThroughPsoLastUseMin = 0;
            std::uint64_t gsPassThroughPsoLastUseMax = 0;
            std::uint64_t gsPassThroughPsoScalarMirrorPresent = 0;
            std::string vertexSourceHash;
            std::string fragmentSourceHash;
        };

        struct Depth32FReadbackDiagnostics {
            std::uint64_t readbackCalls = 0;
            std::uint64_t readbackDepth32FCalls = 0;
            std::uint64_t readbackDepth32FS8Calls = 0;
            std::uint64_t readbackRawBytes = 0;
            std::uint64_t readbackRawMaxBytes = 0;
            std::uint64_t readbackStagingCalls = 0;
            std::uint64_t readbackStagingBytes = 0;
            std::uint64_t readbackStagingMaxBytes = 0;
            std::uint64_t readbackConsumerSyncCalls = 0;
            std::uint64_t readbackConsumerRgba8SubImageCalls = 0;
            std::uint64_t readbackConsumerAttachmentCalls = 0;
            std::uint64_t readbackConsumerOtherCalls = 0;
            std::uint64_t syncCalls = 0;
            std::uint64_t syncSuccesses = 0;
            std::uint64_t syncFailures = 0;
            std::uint64_t syncNativeBytes = 0;
            std::uint64_t syncNativeMaxBytes = 0;
            std::uint64_t syncDepthValueBytes = 0;
            std::uint64_t syncDepthValueMaxBytes = 0;
            std::uint64_t syncSlices = 0;
            std::uint64_t rgba8SubImageCalls = 0;
            std::uint64_t rgba8SubImageSuccesses = 0;
            std::uint64_t rgba8SubImageFailures = 0;
            std::uint64_t rgba8SubImageOutputBytes = 0;
            std::uint64_t rgba8SubImageDepthValueBytes = 0;
            std::uint64_t rgba8SubImageSlices = 0;
        };

        std::uint64_t deviceAllocatedBytes = 0;
        std::uint64_t bufferCount = 0;
        std::uint64_t bufferBytes = 0;
        std::uint64_t textureCount = 0;
        std::uint64_t textureBytes = 0;
        std::uint64_t genericTextureCount = 0;
        std::uint64_t genericTextureBytes = 0;
        std::uint64_t renderbufferTextureCount = 0;
        std::uint64_t renderbufferTextureBytes = 0;
        std::uint64_t textureViewCount = 0;
        std::uint64_t textureViewBytes = 0;
        std::uint64_t samplerCount = 0;
        std::uint64_t bufferStorageObjects = 0;
        std::uint64_t bufferMetalObjects = 0;
        std::uint64_t bufferReservedOnlyObjects = 0;
        std::uint64_t textureInstantiatedObjects = 0;
        std::uint64_t textureDefinedObjects = 0;
        std::uint64_t textureViewObjects = 0;
        std::uint64_t textureSparseObjects = 0;
        std::uint64_t textureReservedOnlyObjects = 0;
        std::uint64_t renderPipelineCount = 0;
        std::uint64_t computePipelineCount = 0;
        std::uint64_t functionCount = 0;
        std::uint64_t libraryCacheEntries = 0;
        std::uint64_t genericTextureLevelImages = 0;
        std::uint64_t genericTextureLevelBytes = 0;
        std::uint64_t cubeFaceLevelImages = 0;
        std::uint64_t cubeFaceLevelBytes = 0;
        std::uint64_t expandedIndexBuffers = 0;
        std::uint64_t expandedIndexBytes = 0;
        std::uint64_t fp64SidecarBuffers = 0;
        std::uint64_t fp64Sidecars = 0;
        std::uint64_t fp64SidecarCpuBytes = 0;
        std::uint64_t fp64SidecarMetalBuffers = 0;
        std::uint64_t fp64SidecarMetalBufferBytes = 0;
        std::uint64_t fp64SidecarMaxGeneration = 0;
        std::uint64_t textureBufferExpansionMetalBuffers = 0;
        std::uint64_t textureBufferExpansionMetalBufferBytes = 0;
        std::uint64_t imageAtomicSidecars = 0;
        std::uint64_t imageAtomicSidecarBytes = 0;
        std::uint64_t imageAtomicDirtySidecars = 0;
        std::uint64_t imageAtomicSidecarMetalBuffers = 0;
        std::uint64_t imageAtomicSidecarMetalBufferBytes = 0;
        std::uint64_t sparseBufferObjects = 0;
        std::uint64_t sparseBufferPageTableBytes = 0;
        std::uint64_t sparseBufferCommittedPages = 0;
        std::uint64_t sparseBufferCommittedBytes = 0;
        std::uint64_t sparseTextureStates = 0;
        std::uint64_t sparseTextureHeaps = 0;
        std::uint64_t sparseTextureHeapBytes = 0;
        std::uint64_t sparseTextureCommittedRegions = 0;
        std::uint64_t sparseStorageImageSidecars = 0;
        std::uint64_t sparseStorageImageSidecarBytes = 0;
        std::uint64_t multisampleStorageImageSidecars = 0;
        std::uint64_t multisampleStorageImageSidecarBytes = 0;
        std::uint64_t frameGraphBufferCount = 0;
        std::uint64_t frameGraphBufferBytes = 0;
        std::uint64_t frameGraphTextureCount = 0;
        std::uint64_t frameGraphTextureBytes = 0;
        std::uint64_t frameGraphDrawableCount = 0;
        std::uint64_t frameGraphDrawableTextureBytes = 0;
        std::uint64_t frameGraphDrawableAcquireCalls = 0;
        std::uint64_t frameGraphDrawableAcquireHits = 0;
        std::uint64_t frameGraphDrawableAcquireSuccesses = 0;
        std::uint64_t frameGraphDrawableAcquireFailures = 0;
        std::uint64_t frameGraphDrawablePresentCalls = 0;
        std::uint64_t frameGraphPresentCalls = 0;
        std::uint64_t prepMemoHits = 0;
        std::uint64_t prepMemoPlanKeyReuses = 0;
        std::array<std::uint64_t, 6> prepMemoBustsByDomain{};
        // C52 value-gating: raw per-domain state generations (indices match
        // GLStateTracker::StateDomain). Observation-only — lets probes assert
        // that value-identical mutator calls do NOT advance a domain.
        std::array<std::uint64_t, 6> stateDomainGenerations{};
        // C52 flicker fix: count of in-place texture uploads that were
        // hazard-routed as ordered in-CB blits (open command buffer had
        // draws sampling the destination texture).
        std::uint64_t orderedTextureUploads = 0;
        // C52 sampler-resolve cache (APPGL_ENABLE_SAMPLER_RESOLVE_CACHE).
        std::uint64_t samplerResolveCacheHits = 0;
        std::uint64_t samplerResolveCacheMisses = 0;
        std::uint64_t samplerResolveCacheBusts = 0;
        std::uint64_t samplerResolveCacheBypasses = 0;
        std::uint64_t prepMemoMisses = 0;
        std::uint64_t prepMemoBusts = 0;
        std::uint64_t shadowClearsDeferred = 0;
        std::uint64_t shadowClearsCoalesced = 0;
        std::uint64_t shadowClearsMaterialized = 0;
        std::uint64_t shadowClearMaterializeBytes = 0;
        std::uint64_t bufferRenames = 0;
        std::uint64_t bufferRenameBytes = 0;
        std::uint64_t bufferRenameSkips = 0;
        std::uint64_t bufferRenameKeepalives = 0;
        std::uint64_t bufferBoundaryFlushesForced = 0;
        std::uint64_t bufferBoundaryFlushesNarrowed = 0;
        std::uint64_t bufferRespecifyInPlace = 0;
        std::uint64_t bufferRespecifyInPlaceBytes = 0;
        std::uint64_t bufferRespecifyReallocations = 0;
        std::uint64_t bufferRespecifyReallocationBytes = 0;
        std::uint64_t bufferRespecifyFlushes = 0;
        std::uint64_t frameGraphFboClearsDeferred = 0;
        std::uint64_t frameGraphFboClearsFolded = 0;
        std::uint64_t frameGraphFboClearsMaterialized = 0;
        std::uint64_t frameGraphFboClearsCoalesced = 0;
        std::uint64_t frameGraphEncoderOpensFboDraw = 0;
        std::uint64_t frameGraphEncoderOpensDefaultFb = 0;
        std::uint64_t frameGraphEncoderClosesFboTargetChange = 0;
        std::uint64_t frameGraphEncoderClosesShadingRateChange = 0;
        std::uint64_t frameGraphEncoderClosesViewportRequestInvalidate = 0;
        std::uint64_t frameGraphEncoderClosesReadback = 0;
        std::uint64_t frameGraphEncoderClosesCommandBufferCommit = 0;
        std::uint64_t frameGraphEncoderClosesClear = 0;
        std::uint64_t frameGraphEncoderClosesFboDrawTail = 0;
        std::uint64_t frameGraphTranslatedDrawEncodeCalls = 0;
        std::uint64_t frameGraphPassDescriptorBuilds = 0;
        std::uint64_t frameGraphPassDescriptorBuildUsTotal = 0;
        std::uint64_t frameGraphFboPassContinuations = 0;
        std::uint64_t frameGraphFboPassSignatureMisses = 0;
        std::uint64_t frameGraphPresentFromFlushCalls = 0;
        std::uint64_t frameGraphPresentFromSwapBuffersCalls = 0;
        std::uint64_t frameGraphPresentInternalCalls = 0;
        std::uint64_t frameGraphPresentPendingTrueCalls = 0;
        std::uint64_t frameGraphPresentPendingFalseCalls = 0;
        std::uint64_t frameGraphPresentCommandBufferPresentCalls = 0;
        std::uint64_t frameGraphPresentCommandBufferNilCalls = 0;
        std::uint64_t frameGraphCommandBuffersCommitted = 0;
        std::uint64_t frameGraphMsaaDefaultColorResolveCalls = 0;
        std::uint64_t frameGraphMsaaDefaultColorResolveSuccesses = 0;
        std::uint64_t frameGraphMsaaDefaultColorResolveFailures = 0;
        std::uint64_t frameGraphMsaaDefaultColorResolveDirectResolves = 0;
        std::uint64_t frameGraphMsaaDefaultColorResolveCopyResolves = 0;
        std::uint64_t frameGraphPresentNoWorkReturns = 0;
        std::uint64_t frameGraphPresentCommitAttempts = 0;
        std::uint64_t frameGraphPresentCommitSuccesses = 0;
        std::uint64_t frameGraphPresentCommitFailures = 0;
        std::uint64_t frameGraphDrawableNilAfterPresent = 0;
        std::uint64_t frameGraphDrawableResizeCalls = 0;
        std::uint64_t frameGraphDrawableResizeNoops = 0;
        std::uint64_t frameGraphDrawableResizeGrowOnlySkips = 0;
        std::uint64_t frameGraphDrawableResizeDepthTextureReleases = 0;
        std::uint64_t frameGraphDrawableResizeOffscreenTextureReleases = 0;
        std::uint64_t frameGraphDrawableResizeLastRequestedWidth = 0;
        std::uint64_t frameGraphDrawableResizeLastRequestedHeight = 0;
        std::uint64_t frameGraphDrawableResizeLastEffectiveWidth = 0;
        std::uint64_t frameGraphDrawableResizeLastEffectiveHeight = 0;
        std::uint64_t frameGraphDrawableRetainCalls = 0;
        std::uint64_t frameGraphDrawableReleaseCalls = 0;
        std::uint64_t frameGraphDrawableLiveRetains = 0;
        std::uint64_t frameGraphDrawablePeakLiveRetains = 0;
        std::uint64_t frameGraphRenderEncoderOpenCalls = 0;
        std::uint64_t frameGraphRenderEncoderReleaseCalls = 0;
        std::uint64_t frameGraphRenderEncoderLiveRetains = 0;
        std::uint64_t frameGraphRenderEncoderPeakLiveRetains = 0;
        std::uint64_t frameGraphCurrentDrawablePresent = 0;
        std::uint64_t frameGraphCurrentDrawableTextureBytes = 0;
        std::uint64_t frameGraphCurrentDrawableWidth = 0;
        std::uint64_t frameGraphCurrentDrawableHeight = 0;
        std::uint64_t frameGraphCurrentDrawablePixelFormat = 0;
        std::uint64_t frameGraphCurrentDrawableStorageMode = 0;
        std::uint64_t frameGraphCurrentDrawableUsage = 0;
        std::uint64_t frameGraphCurrentDrawableSampleCount = 0;
        std::uint64_t frameGraphObservedDrawableTextures = 0;
        std::uint64_t frameGraphObservedDrawableTexturePeak = 0;
        std::uint64_t frameGraphObservedDrawableTextureBytes = 0;
        std::uint64_t frameGraphObservedDrawableTextureBytesPeak = 0;
        std::uint64_t frameGraphObservedDrawableTextureLimit = 0;
        std::uint64_t frameGraphObservedDrawableTextureTruncated = 0;
        std::uint64_t frameGraphLayerDrawableWidth = 0;
        std::uint64_t frameGraphLayerDrawableHeight = 0;
        std::uint64_t frameGraphLayerPixelFormat = 0;
        std::uint64_t frameGraphLayerFramebufferOnly = 0;
        std::uint64_t frameGraphLayerMaximumDrawableCount = 0;
        std::uint64_t frameGraphLayerMaximumDrawableCountAvailable = 0;
        std::uint64_t frameGraphLayerDisplaySyncEnabled = 0;
        std::uint64_t frameGraphLayerDisplaySyncEnabledAvailable = 0;
        std::uint64_t frameGraphDepthStencilTextureBytes = 0;
        std::uint64_t frameGraphDepthStencilTextureWidth = 0;
        std::uint64_t frameGraphDepthStencilTextureHeight = 0;
        std::uint64_t frameGraphDepthStencilTextureSampleCount = 0;
        std::uint64_t frameGraphDepthStencilTexturePixelFormat = 0;
        std::uint64_t frameGraphDepthStencilRebuilds = 0;
        std::uint64_t frameGraphDepthStencilReleases = 0;
        std::uint64_t frameGraphDepthStencilAllocatedBytes = 0;
        std::uint64_t frameGraphDepthStencilRebuildsFromEnsure = 0;
        std::uint64_t frameGraphDepthStencilRebuildsFromColorSizeMismatch = 0;
        std::uint64_t frameGraphDepthStencilRebuildsFromSampleMismatch = 0;
        std::uint64_t frameGraphOffscreenColorTextureBytes = 0;
        std::uint64_t frameGraphOffscreenColorTextureWidth = 0;
        std::uint64_t frameGraphOffscreenColorTextureHeight = 0;
        std::uint64_t frameGraphOffscreenColorTextureSampleCount = 0;
        std::uint64_t frameGraphOffscreenColorTexturePixelFormat = 0;
        std::uint64_t frameGraphOffscreenColorRebuilds = 0;
        std::uint64_t frameGraphOffscreenColorReleases = 0;
        std::uint64_t frameGraphOffscreenColorAllocatedBytes = 0;
        std::uint64_t frameGraphDefaultMsaaColorTextureBytes = 0;
        std::uint64_t frameGraphDefaultMsaaColorTextureWidth = 0;
        std::uint64_t frameGraphDefaultMsaaColorTextureHeight = 0;
        std::uint64_t frameGraphDefaultMsaaColorTextureSampleCount = 0;
        std::uint64_t frameGraphDefaultMsaaColorTexturePixelFormat = 0;
        std::uint64_t frameGraphDefaultMsaaColorRebuilds = 0;
        std::uint64_t frameGraphDefaultMsaaColorReleases = 0;
        std::uint64_t frameGraphDefaultMsaaColorAllocatedBytes = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilTextureBytes = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilTextureWidth = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilTextureHeight = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilTextureSampleCount = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilTexturePixelFormat = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilRebuilds = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilReleases = 0;
        std::uint64_t frameGraphDefaultMsaaDepthStencilAllocatedBytes = 0;
        std::uint64_t frameGraphDefaultMsaaColorResolveDirty = 0;
        std::uint64_t frameGraphDummyColorTextureAllocations = 0;
        std::uint64_t frameGraphDummyColorTextureAllocatedBytes = 0;
        std::uint64_t frameGraphDummyColorTextureCacheHits = 0;
        std::uint64_t frameGraphDummyColorTextureCacheTextures = 0;
        std::uint64_t frameGraphDummyColorTextureCacheBytes = 0;
        std::uint64_t frameGraphSamplerCount = 0;
        std::uint64_t frameGraphRenderPipelineCount = 0;
        std::uint64_t frameGraphComputePipelineCount = 0;
        std::uint64_t frameGraphFunctionCount = 0;
        std::uint64_t frameGraphLibraryCount = 0;
        std::uint64_t frameGraphDepthStencilStateCount = 0;
        std::uint64_t frameGraphBinaryArchiveCount = 0;
        std::uint64_t frameGraphRingBufferCount = 0;
        std::uint64_t frameGraphRingBufferBytes = 0;
        std::uint64_t frameGraphRingFallbackAllocations = 0;
        std::uint64_t frameGraphRingFallbackBytes = 0;
        std::uint64_t frameGraphRingFallbackMaxBytes = 0;
        std::uint64_t cacheLimitMslLibraryEntries = 0;
        std::uint64_t cacheLimitTranslatedDrawPlans = 0;
        std::uint64_t cacheLimitTranslatedDrawMSLSlots = 0;
        std::uint64_t cacheLimitTranslatedSampleMaskSlots = 0;
        std::uint64_t cacheLimitRenderPsoTotal = 0;
        std::uint64_t cacheLimitRenderPsoPerProgram = 0;
        std::uint64_t cacheLimitGsPassThroughPsoPerProgram = 0;
        std::uint64_t cacheLimitTessVertexComputePsoPerProgram = 0;
        std::uint64_t cacheLimitVsTfComputePsoPerProgram = 0;
        std::uint64_t cacheLimitGsVsComputePsoPerProgram = 0;
        std::uint64_t cacheEvictionsMslLibraries = 0;
        std::uint64_t cacheEvictionsTranslatedDrawMSLSlots = 0;
        std::uint64_t cacheEvictionsTranslatedSampleMaskSlots = 0;
        std::uint64_t cacheEvictionsRenderPsoGlobal = 0;
        std::uint64_t cacheEvictionsRenderPso = 0;
        std::uint64_t cacheEvictionsGsPassThroughPso = 0;
        std::uint64_t cacheEvictionsTessVertexComputePso = 0;
        std::uint64_t cacheEvictionsVsTfComputePso = 0;
        std::uint64_t cacheEvictionsGsVsComputePso = 0;
        std::uint64_t mslLibraryCacheSourceBytes = 0;
        std::uint64_t mslLibraryCacheSourceKeyBytes = 0;
        std::uint64_t mslLibraryCompileTransientSourceBytes = 0;
        std::uint64_t mslLibraryCacheHits = 0;
        std::uint64_t mslLibraryCacheMisses = 0;
        std::uint64_t mslLibrarySourceNSStringCreations = 0;
        std::uint64_t cacheLiveMslLibraries = 0;
        std::uint64_t cacheLiveTranslatedDrawMSLSlots = 0;
        std::uint64_t cacheLiveTranslatedSampleMaskSlots = 0;
        std::uint64_t cacheLiveTranslatedDrawPlans = 0;
        std::uint64_t cacheLiveTranslatedDrawPlanBuckets = 0;
        std::uint64_t cacheLiveTranslatedDrawPlanApproxBytes = 0;
        std::uint64_t cacheLiveRenderPsoTotal = 0;
        std::uint64_t cacheHighWaterRenderPsoTotal = 0;
        std::uint64_t cacheLiveRenderPso = 0;
        std::uint64_t cacheLiveGsPassThroughPso = 0;
        std::uint64_t cacheLiveTessVertexComputePso = 0;
        std::uint64_t cacheLiveVsTfComputePso = 0;
        std::uint64_t cacheLiveGsVsComputePso = 0;
        std::uint64_t renderPsoProgramHotspotLimit = 0;
        std::uint64_t renderPsoProgramHotspotRows = 0;
        std::uint64_t renderPsoProgramHotspotsTruncated = 0;
        MetalMemoryPressureInputs pressure;
        AppGLCommandSubmissionDebugCounters commandBuffers;
        // S25 Rung-1 pacing instruments (probe-facing subset; the full
        // per-ms histogram and per-reason boundary maps ride only the
        // periodic diagnostics JSONL).
        std::uint64_t pacingFrames = 0;
        double pacingFrameTimeUsTotal = 0.0;
        double pacingFrameTimeUsSquaredTotal = 0.0;
        double pacingFrameTimeUsMax = 0.0;
        double pacingInterPresentGapUsStdDev = 0.0;
        double pacingInterPresentGapUsCoV = 0.0;
        std::uint64_t pacingHitch25 = 0;
        std::uint64_t pacingHitch50 = 0;
        std::uint64_t pacingHitch100 = 0;
        double pacingDrawableWaitUs = 0.0;
        std::uint64_t pacingDrawableWaitCount = 0;
        std::uint64_t parallelTranslatedDraws = 0;
        std::uint64_t parallelCandidateDraws = 0;
        std::uint64_t parallelEncodedDraws = 0;
        std::uint64_t parallelDescriptorEncodedDraws = 0;
        std::uint64_t parallelFboBoundaryDraws = 0;
        std::uint64_t parallelBatchCount = 0;
        std::uint64_t parallelMaxBatchSize = 0;
        // S25 commit B: copy-headroom shadow probe subset.
        bool copyHeadroomEnabled = false;
        std::uint64_t copyHeadroomFb0Draws = 0;
        std::uint64_t copyHeadroomFb0FillSuccesses = 0;
        double copyHeadroomFb0FillUsTotal = 0.0;
        std::uint64_t copyHeadroomFb0Retains = 0;
        std::uint64_t copyHeadroomFboDraws = 0;
        std::uint64_t copyHeadroomFboUniformBytes = 0;
        std::uint64_t copyHeadroomArenaDrains = 0;
        std::uint64_t copyHeadroomArenaLive = 0;
        // S25 W2: record-plan memo subset.
        std::uint64_t w2PlanMemoHits = 0;
        std::uint64_t w2PlanMemoMisses = 0;
        std::uint64_t w2PlanMemoBuildFails = 0;
        std::uint64_t w2PlanMemoEvictions = 0;
        std::uint64_t w2PlanMemoSize = 0;
        std::uint64_t w2PlanMemoPeak = 0;
        std::uint64_t w2PlanVerifyMismatches = 0;
        // S25 Lever-G: bounded default-uniform generation bind cache.
        std::uint64_t defaultUniformGenerationBindCacheLookups = 0;
        std::uint64_t defaultUniformGenerationBindCacheHits = 0;
        std::uint64_t defaultUniformGenerationBindCacheActiveHits = 0;
        std::uint64_t defaultUniformGenerationBindCacheRebinds = 0;
        std::uint64_t defaultUniformGenerationBindCacheMisses = 0;
        std::uint64_t defaultUniformGenerationBindCacheStores = 0;
        std::uint64_t defaultUniformGenerationBindCacheEvictions = 0;
        std::uint64_t defaultUniformGenerationBindCacheLiveEntries = 0;
        std::uint64_t defaultUniformGenerationBindCachePeakEntries = 0;
        std::uint64_t defaultUniformGenerationBindCacheCapacity = 0;
        std::uint64_t defaultUniformGenerationBindCacheActiveInvalidations = 0;
        std::uint64_t defaultUniformGenerationBindCacheResetInvalidations = 0;
        std::uint64_t defaultUniformGenerationBindCacheResetInvalidatedEntries = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsDraws = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsBindSkipHits = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsGenerationHits = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsHashFreeRebindHits = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsMisses = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsHashesSkippedOnMiss = 0;
        std::uint64_t defaultUniformGenerationBindCacheObsHashesRun = 0;
        MetalResourceResidencySummary residency;
        MetalHostCacheSummary hostCaches;
        Depth32FReadbackDiagnostics depth32fReadback;
        MetalR5ResidencyDryRunSummary r5DryRun;
        MetalR5ResidencyTouchSummary r5Touches;
        MetalR5ResidencyOrderingSummary r5Ordering;
        MetalR5EvictionSummary r5Eviction;
        MetalR8HeapSegmentationSummary r8HeapSegmentation;
        std::vector<ResourceResidencyRecord> residencyRows;
        std::vector<ResourceResidencyRecord> r5OrderingCandidates;
        std::vector<MetalR8HeapBucketSummary> r8HeapBuckets;
        std::uint64_t textureShadowHotspotLimit = 0;
        std::uint64_t textureShadowHotspotRows = 0;
        std::uint64_t textureShadowHotspotsTruncated = 0;
        std::vector<TextureShadowHotspot> topTextureShadows;
        std::uint64_t mallocZoneLimit = 0;
        std::uint64_t mallocZoneRows = 0;
        std::uint64_t mallocZonesTruncated = 0;
        std::vector<MallocZoneSummary> topMallocZones;
        std::vector<RenderPsoProgramHotspot> topRenderPsoPrograms;
    };
    MetalResourceInventory metalResourceInventory() const;
    // C52 opt-pass instrument: JSON snapshot of the per-draw profilers
    // ({"gl":...} for APPGL_GL_DRAW_PROFILE, {"submit":...} for
    // APPGL_DRAW_PROFILE); "" when neither is enabled or no draws ran.
    // Their stderr dumps are teardown-gated and real apps may never tear
    // down — the diagnostics JSONL emits this instead.
    std::string drawProfileDiagnosticsJson() const;
    // S25 Rung-1 instruments: always-on frame-pacing + parallel-encode
    // share JSON for the periodic diagnostics JSONL ("" only when no
    // frame graph exists). Probe-facing typed subset rides
    // MetalResourceInventory.pacing*/parallel* instead.
    std::string framePacingDiagnosticsJson() const;
    std::uint64_t evictR5DerivedCachesForTesting(std::uint64_t budget);

    // Transform feedback active state tracking (for CTS api_errors_test).
    bool isTransformFeedbackActive() const;
    void setTransformFeedbackActive(bool active);
    bool isTransformFeedbackPaused() const;
    void setTransformFeedbackPaused(bool paused);
    GLenum transformFeedbackPrimitiveMode() const;
    void setTransformFeedbackPrimitiveMode(GLenum mode);
    GLuint boundTransformFeedback() const;
    void setBoundTransformFeedback(GLuint id);

    // Currently bound draw framebuffer (0 = default). Exposed so
    // legacy non-DSA entry points (e.g. glClearBufferfv) can route
    // to the DSA equivalents (e.g. clearNamedFramebufferfv) by
    // passing this as the named-framebuffer argument.
    GLuint boundDrawFramebuffer() const;

    // GL_EXT_mesh_shader: the stages of a mesh-tasks draw from the bound
    // program pipeline, when no program is made current by UseProgram (GL 4.6
    // section 7.4). The draw's program (encodeMeshTasksDraw) holds the mesh
    // stage; the task and fragment stages run from the programs the pipeline
    // holds for them, each with its own program's uniforms and resource
    // bindings, and the pipeline's composition holds the functions the stages
    // draw with.
    struct MeshTasksPipelineStages {
        GLProgramObject* task = nullptr;      // null: no task stage is active
        GLProgramObject* fragment = nullptr;  // null: no fragment stage is active
        GLuint meshProgramName = 0;
        GLProgramPipelineMeshComposition* composition = nullptr;
    };

    // GL_EXT_mesh_shader: one draw of a program linked from a mesh shader, an
    // optional task shader and an optional fragment shader
    // (GLProgramObject::isMeshPipelineProgram()), for one record of a
    // mesh-tasks draw command. The draw commands validate their arguments and
    // the program, read indirect records on the CPU and call this once for
    // each record that draws something.
    struct MeshTasksDrawCall {
        // Work groups of the program's first stage: of the task stage when it
        // has one, of the mesh stage otherwise. Each count is at least one (a
        // record with a zero count draws nothing and is not passed here) and
        // within MAX_{TASK,MESH}_WORK_GROUP_COUNT_EXT.
        GLuint groupsX = 1;
        GLuint groupsY = 1;
        GLuint groupsZ = 1;
        // gl_WorkGroupID of the call's first work group: zero for every call
        // of the draw commands. A non-zero base belongs to the splitting of a
        // large mesh-only draw into several calls, which is not done yet; a
        // call with one is refused.
        GLuint firstGroupX = 0;
        GLuint firstGroupY = 0;
        GLuint firstGroupZ = 0;
        // gl_DrawID of the record: its index in a multi-draw command, zero
        // otherwise.
        GLuint drawIndex = 0;
        // The command's name, for the refusal line.
        const char* command = "glDrawMeshTasksEXT";
        // The stages of a draw from a program pipeline
        // (MeshTasksPipelineStages); null for the program made current by
        // UseProgram, every stage of which the draw runs.
        const MeshTasksPipelineStages* pipelineStages = nullptr;
    };
    // True when the record was encoded. False when it was refused: one
    // "[APPGL mesh-draw-refused]" line names the reason on stderr and nothing
    // of the record is drawn. A refusal is not a GL error: no error is pushed,
    // and the caller goes on with its next record and prints no line of its
    // own for this one.
    bool encodeMeshTasksDraw(GLProgramObject& program, const MeshTasksDrawCall& call);

    // GL_ARB_vertex_program and GL_ARB_fragment_program: the program
    // objects, their strings and parameters and the queries
    // (GLContextAssemblyPrograms.inc.mm). Each command first checks its
    // target against the advertised extensions (INVALID_ENUM otherwise).
    bool assemblyProgramTargetSupported(GLenum target) const;
    bool assemblyProgramMatricesSupported() const;
    void programStringARB(GLenum target, GLenum format, GLsizei len, const void* string);
    void bindProgramARB(GLenum target, GLuint program);
    void deleteProgramsARB(GLsizei n, const GLuint* programs);
    void genProgramsARB(GLsizei n, GLuint* programs);
    GLboolean isProgramARB(GLuint program);
    void programEnvParameterARB(GLenum target, GLuint index, const GLfloat* values);
    void programLocalParameterARB(GLenum target, GLuint index, const GLfloat* values);
    bool getProgramEnvParameterARB(GLenum target, GLuint index, GLfloat* values);
    bool getProgramLocalParameterARB(GLenum target, GLuint index, GLfloat* values);
    void getProgramivARB(GLenum target, GLenum pname, GLint* params);
    void getProgramStringARB(GLenum target, GLenum pname, void* string);
    // GL_EXT_direct_state_access: the same commands on the program object the
    // first parameter names (GLContextAssemblyPrograms.inc.mm).
    void namedProgramStringEXT(GLuint program, GLenum target, GLenum format, GLsizei len, const void* string);
    void namedProgramLocalParameterEXT(GLuint program, GLenum target, GLuint index, const GLfloat* values);
    bool getNamedProgramLocalParameterEXT(GLuint program, GLenum target, GLuint index, GLfloat* values);
    void getNamedProgramivEXT(GLuint program, GLenum target, GLenum pname, GLint* params);
    void getNamedProgramStringEXT(GLuint program, GLenum target, GLenum pname, void* string);
    // The enables, PROGRAM_ERROR_POSITION_ARB, the program matrix limits and
    // the current matrix, for the Get commands: false for any other pname and
    // while neither extension is available. `values` holds sixteen.
    bool queryAssemblyProgramState(GLenum pname, GLdouble* values, int& count);
    // PROGRAM_ERROR_STRING_ARB for GetString; null while neither extension is
    // available.
    const GLubyte* assemblyProgramErrorString() const;

    // GL_ATI_fragment_shader: the fragment shader objects, their definition
    // and constants (GLContextFragmentShaderAti.inc.mm), reached while the
    // extension is available. fragmentOperationAti is ColorFragmentOp[1..3]ATI
    // (alpha false) and AlphaFragmentOp[1..3]ATI: `count` arguments, each the
    // three values source, replication and modifiers, in `arguments`.
    GLuint genFragmentShadersAti(GLuint range);
    void bindFragmentShaderAti(GLuint id);
    void deleteFragmentShaderAti(GLuint id);
    void beginFragmentShaderAti();
    void endFragmentShaderAti();
    void passTexCoordAti(GLuint dst, GLuint coord, GLenum swizzle);
    void sampleMapAti(GLuint dst, GLuint interp, GLenum swizzle);
    void fragmentOperationAti(bool alpha, int count, GLenum op, GLuint dst, GLuint dstMask, GLuint dstMod,
                              const GLuint* arguments);
    void setFragmentShaderConstantAti(GLuint dst, const GLfloat* value);

private:
    // FRAGMENT_SHADER_ATI and the extension's fixed state values for the Get
    // commands (queryAssemblyProgramState asks it first): false for any other
    // pname and while the extension is not available.
    bool queryAtiFragmentShaderState(GLenum pname, GLdouble* values, int& count);
    // True when the bound ATI_fragment_shader shader draws: the mode is
    // enabled, no GLSL program, program pipeline or fragment program mode
    // takes the fragment stage (fp is the enabled fragment program, else
    // null), and the shader is valid; `draw` then holds it and the state its
    // text reads (GLContextFragmentShaderAti.inc.mm).
    bool atiFragmentShaderDraw(const AssemblyProgramObject* fp, atifs::FragmentDraw& draw);
    // The shader's eight constants as it reads them, into the vec4 array at
    // `location` of `count` elements.
    void loadAtiFragmentShaderConstants(GLuint program, GLint location, GLint count,
                                        const atifs::Shader& shader);
    GLProgramObject* validateProgramUniformTarget(GLuint program);
    AssemblyProgramTarget* assemblyTarget(GLenum target);
    AssemblyProgramObject* assemblyBoundObject(GLenum target);
    AssemblyProgramObject* assemblyNamedObject(GLuint program, GLenum target, const char* command);
    void loadAssemblyProgramString(AssemblyProgramObject& object, GLenum target, GLsizei len,
                                   const void* string, const char* command);
    void assemblyProgramiv(GLenum target, const AssemblyProgramObject* object, GLenum pname, GLint* params,
                           const char* command);
    bool assemblyCommandOutsideBeginEnd(const char* command);
    // The draw route of the program modes (GLContextAssemblyDraw.inc.mm). A
    // drawing command opens a scope first: with a program mode enabled, no
    // GLSL program in use and no pipeline bound, the scope generates
    // INVALID_OPERATION for a mode whose bound program is not valid, or makes
    // the GLSL program of the bound programs current until the command
    // returns. proceed() false: the command draws nothing.
    class AssemblyDrawScope {
    public:
        AssemblyDrawScope(GLContext& context, const char* command);
        ~AssemblyDrawScope();
        AssemblyDrawScope(const AssemblyDrawScope&) = delete;
        AssemblyDrawScope& operator=(const AssemblyDrawScope&) = delete;
        bool proceed() const { return proceed_; }

    private:
        GLContext& context_;
        bool proceed_ = true;
        bool swapped_ = false;
        bool outermost_ = false;
    };
    bool beginAssemblyDrawScope(const char* command, bool& swapped, bool& outermost);
    void endAssemblyDrawScope(bool swapped, bool outermost);
    bool assemblyRasterPosAllowed();
    bool rasterPosThroughVertexStage(float x, float y, float z, float w);
    bool checkAssemblyProgramModes(const char* command, const AssemblyProgramObject*& vp,
                                   const AssemblyProgramObject*& fp, bool& assemblyDraws);
    // `ati`: the ATI_fragment_shader shader that draws in place of the
    // fixed-function fragment stage (fp then null).
    AssemblyDrawPair* assemblyDrawPair(const AssemblyProgramObject* vp, const AssemblyProgramObject* fp,
                                       const atifs::FragmentDraw* ati = nullptr);
    void releaseAssemblyDrawPair(AssemblyDrawPair& pair);
    GLuint allocateAssemblyInternalName();
    void loadAssemblyParameters(GLuint program, GLint location, GLint count,
                                const AssemblyProgramObject& object);
    std::array<float, 4> evaluateAssemblyState(const assembly::StateBinding& binding);
    // The fixed-function vertex stage for a fragment stage that reads the
    // attributes `attributesRead` (bits of assembly::kFragmentTexCoordBase
    // and the other fragment attribute slots).
    std::string assemblyFixedFunctionVertexText(std::uint64_t attributesRead, std::string& key);
    std::string assemblyFixedFunctionFragmentText(std::string& key);
    // The link itself. linkProgram takes the inputs the link reads before
    // it runs and keeps them with a successful executable (section 7.5).
    bool linkProgramExecutable(GLuint program);
    // Links `program` from the inputs a program binary holds; null inputs
    // make the load fail with `failure` as the reason (section 7.5).
    bool linkProgramFromBinaryInputs(GLuint program, const GLProgramBinaryLinkInputs* inputs, const std::string& failure);
    void flushSelectHitCompat();
    void recordSelectHitCompat(GLuint minDepth, GLuint maxDepth);
    // OES_texture_compression_astc (GLContextTextureCore.inc.mm): images of
    // three-dimensional ASTC blocks, decoded on the GPU when specified.
    void astcVolumeImage(GLTextureObject& object, GLenum effectiveTarget, GLint level,
                         GLenum internalformat, GLsizei width, GLsizei height, GLsizei depth,
                         GLsizei imageSize, const void* data);
    // A compressed sub-image of the faces of a cube map (CompressedTexSubImage2D
    // of a face target, CompressedTextureSubImage3D of a cube map): the blocks
    // of each face are written into that face's record.
    bool compressedCubeFacesSubImage(GLTextureObject& object, GLint level,
                                     GLint xoffset, GLint yoffset, GLint zoffset,
                                     GLsizei width, GLsizei height, GLsizei depth,
                                     GLenum format, GLsizei imageSize, const void* data);
    void astcVolumeSubImage(GLTextureObject& object, GLint level, GLint xoffset, GLint yoffset,
                            GLint zoffset, GLsizei width, GLsizei height, GLsizei depth,
                            GLenum format, GLsizei imageSize, const void* data);
    bool astcVolumeStorage(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width,
                           GLsizei height, GLsizei depth);
    bool astcVolumeStore(GLTextureObject& object, GLint level);
    void astcVolumeDecode(GLTextureObject& object, GLint level, GLint x, GLint y, GLint z,
                          GLsizei width, GLsizei height, GLsizei depth,
                          const std::uint8_t* blocks, std::size_t blockBytes);
    // 3DFX_texture_compression_FXT1 (GLContextTextureFxt1.inc.mm): images
    // compressed to FXT1 blocks or given as blocks, the blocks kept with
    // each level and decoded on the GPU into the texels the level holds.
    void fxt1PrepareImage(GLTextureImageLevel& image, bool hasPixels);
    void fxt1SubImageUpload(GLTextureImageLevel& image, GLint xoffset, GLint yoffset,
                            GLint zoffset, GLsizei width, GLsizei height, GLsizei depth,
                            std::vector<std::uint8_t>& upload);
    void fxt1CompressedImage(GLenum target, GLint level, GLenum internalformat,
                             GLsizei width, GLsizei height, GLsizei depth,
                             GLsizei imageSize, const void* data);
    bool fxt1CompressedSubImage(GLTextureObject& object, GLuint texture, GLint level,
                                GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width,
                                GLsizei height, GLsizei depth, GLenum format,
                                GLsizei imageSize, const void* data, int dimensions);
    bool fxt1CompressedBlocks(const GLTextureObject& object, GLint level, GLint cubeFace,
                              GLint xoffset, GLint yoffset, GLint zoffset, GLsizei width,
                              GLsizei height, GLsizei depth, std::vector<std::uint8_t>& blocks,
                              GLsizei& regionWidth, GLsizei& regionHeight,
                              std::size_t& rowBytes, std::size_t& rows, std::size_t& images);
    // Feedback mode: the block of a bitmap or a pixel rectangle, `token` and
    // the current raster position (GLContextFeedback.inc.mm).
    void feedbackRasterPositionCompat(GLenum token);
    // Feedback mode: one value written to the feedback array; the primitives
    // of a drawing command (first and count, or count indices of indexType
    // with baseVertex added, instanceCount times) and of the primitive
    // between Begin and End, in place of their draw; a draw of a command
    // whose vertices feedback does not return (`command` names it).
    void writeFeedbackValue(GLfloat value);
    bool feedbackDrawCompat(GLenum mode, GLint first, GLsizei count, const void* indices,
                            GLenum indexType, GLint baseVertex, GLsizei instanceCount,
                            const char* command);
    void feedbackImmediateCompat();
    bool feedbackRefusedDrawCompat(const char* command);
    // Whether a stage of the application's processes the vertices of a draw
    // (and whether a tessellation evaluation stage is active), and the
    // errors of a draw made in feedback mode that the drawing commands check
    // after the point where feedback mode takes it.
    bool feedbackVertexStageIsApplications(bool& evaluationStageActive);
    bool feedbackDrawErrorsCompat(GLenum mode, const char* command);
    // The fixed-function vertex processing of feedback mode: one vertex as
    // specified, and the primitives of `count` vertices of one Begin and End
    // (GLContextFeedback.inc.mm).
    struct FeedbackSourceVertex;
    void feedbackPrimitivesCompat(GLenum mode, const FeedbackSourceVertex* vertices,
                                  std::size_t count);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace appgl
